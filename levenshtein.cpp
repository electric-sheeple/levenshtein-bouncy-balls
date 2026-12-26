/**
 * Exact all-pairs byte Levenshtein, using alpaka (electric-sheeple/alpaka 516a0d29b).
 * With alpaka installed, build the distances() library in a fresh directory:
 *   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release   # append one set of options below
 *   cmake --build build
 * CPU: -DCMAKE_CXX_FLAGS=-march=native (OpenMP; add -Dalpaka_DEP_OMP=OFF for serial)
 * GPU: -Dalpaka_DEP_CUDA=ON -Dalpaka_DEP_OMP=OFF -Dalpaka_HOST_Cpu=OFF
 *      -Dalpaka_DEP_HWLOC=OFF -DCMAKE_CUDA_ARCHITECTURES=native
 *
 * Split the pair triangle at 64 bytes. A CPU tile takes a row
 * of partners where a warp takes one pair. Short patterns instead share
 * a scan over earlier texts. Longer patterns use cooperating stages.
 * A position may be a value within a SIMD pack or a thread within a warp.
 * The same map gives each stage its pattern rows, text clock and predecessor.
 * Binding places a fragment on that map for both the sweep and its score.
 * A worker and a team run the same tiles.
 * The bit selection follows can1357, the warp wavefront follows SandSnip3r.
 * See https://github.com/electric-sheeple/levenshtein-bouncy-balls for the races.
 */
#include <alpaka/alpaka.hpp>
#include <alpaka/intrinsic.hpp>
#include <alpaka/onAcc/warp.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <ranges>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
using namespace alpaka;
using onAcc::concepts::Acc;
using Byte = unsigned char;
using Index = std::uint32_t;
using Size = std::size_t;

constexpr auto backend = std::get<0>(onHost::allBackends(onHost::enabledDeviceSpecs, exec::enabledExecutors));
constexpr auto executor = getExecutor(backend);
constexpr bool host = getApi(backend) == api::host;
using Length = std::conditional_t<host, Size, Index>;
ALPAKA_FN_HOST_ACC constexpr Size pairs(Size count) { return count * (count - 1) / 2; }

/// Retain capacity across calls, not results. Each allocation lambda names a distinct
/// buffer per host thread. Alpaka reports extents for both vectors and device buffers.
auto& persistent(Size size, auto allocate) {
    static thread_local auto buffer = allocate(size);
    if (onHost::getExtents(buffer).x() < size) buffer = allocate(size);
    return buffer;
}

// Cut either axis of a rectangle. Keep the remaining extent, not just
// the clipped size: it also tells us whether an edge has a successor.
struct Cut {
    Length first, remaining;

    ALPAKA_FN_HOST_ACC constexpr Length take(Length limit) const { return std::min(remaining, limit); }
    ALPAKA_FN_HOST_ACC static constexpr Cut at(Length extent, Length first) {
        first = std::min(first, extent); // Even an empty cut points within or just past the word.
        return {first, extent - first};
    }
};

// Sweep along one axis. On the other, the live interval can retire a
// prefix and expose a suffix. The previous end bounds the incoming edge.
struct Frontier {
    Length first, end;

    ALPAKA_FN_HOST_ACC constexpr Length size() const { return end - first; }

    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE static void walk(Length extent, Length step, Length limit,
                                                        auto project, auto visit) {
        Frontier live{};
        for (Length i = 0; i < extent; i += step) {
            const Cut cut{i, extent - i};
            const Length n = cut.take(step), previous = live.end;
            const auto next = project(i, n, live);
            live = {next.first, std::clamp(next.end, previous, limit)};
            visit(cut, n, live, previous);
        }
    }
};

// At (x,y) the gain is x+y-distance(x,y). For lengths a,b a completion
// costs at least max(b-a+2x, a-b+2y) - gain. Invert both inequalities
// for a cost at most cap. Use the outer bounds if several words share y.
struct Corridor {
    Length along, shortest, longest;
    Length cap = std::max(along, longest);

    // Follow the main diagonal, offset to align the remaining suffixes
    // when the cross axis is longer. Only probe complete blocks shared
    // by all owners. A byte seam has unit blocks.
    ALPAKA_FN_HOST_ACC Length probe(Length x, Length block = 1) const {
        const Size target = Size{x} + (std::max(along, shortest) - along);
        return std::min<Size>(shortest, target + block / 2) / block;
    }

    // Completing a path through (x,y) costs at most its prefix distance
    // plus the longer remaining suffix. Use the least gain across owners.
    ALPAKA_FN_HOST_ACC void tighten(Length x, Length y, Size gain) {
        cap = std::min<Size>(cap, std::max(Size{longest} + x, Size{along} + y) - gain);
    }

    ALPAKA_FN_HOST_ACC Length last_x(Length gain = 0) const {
        return (Size{along} + cap - shortest + gain) / 2;
    }
    ALPAKA_FN_HOST_ACC Length last_y(Length gain = 0) const {
        return (Size{longest} + cap - along + gain) / 2;
    }
};

// Mask construction and score extraction must see the same nonempty bit range.
struct Segment {
    Index slot, offset;

    template<class Block>
    ALPAKA_FN_HOST_ACC constexpr Block mask(unsigned rows) const {
        return (~Block{} >> (std::numeric_limits<Block>::digits - rows)) << offset;
    }
};

/// Original indices survive sorting. On a device, data points into the uploaded list.
struct Word {
    const Byte* data; // Even an empty word points at a zero byte on both targets.
    Length length;
    // Triangle count fits int, so a word index fits in 16 bits.
    std::uint16_t index;
    bool uniform : 1;
    Byte offset : 7 = 0; // For short patterns: first bit within a slot.
    Byte slot = 0; // Logical lane of a short-pattern segment.

    ALPAKA_FN_HOST_ACC std::span<const Byte> bytes() const { return {data, length}; }
    ALPAKA_FN_HOST_ACC Segment segment(Index i, bool packed) const {
        return packed ? Segment{slot, offset} : Segment{i, 0};
    }
};
using Words = std::span<const Word>;
using Wide = std::uint64_t; // A short pattern fits in one block.
constexpr Size bits = std::numeric_limits<Wide>::digits;
constexpr unsigned cpu_width = getArchSimdWidth<Wide>(api::host, deviceKind::cpu);

// Always sort the long prefix. On mixed lists, strips preserves the short
// suffix when it is large enough for row-bounded jobs.
enum class Sort { mixed, all, prefix, strips };

// Independent compile-time choices: the useful traversal depends on whether
// lanes advance together. A standalone build without CMake uses the E9 plan.
struct WarpPlan {
    enum Order { length, short_only, reverse } order;
    enum Pairing { off, mixed_only, equal_stride } pairing;
    unsigned short_unroll, wave_unroll, tail_unroll;
    Index delay;
    enum Padding { full, active, wide } padding;
};
#ifdef LEV_GPU_ORDER
constexpr WarpPlan gpu{WarpPlan::LEV_GPU_ORDER, WarpPlan::LEV_GPU_PAIRING,
                       LEV_GPU_SHORT_UNROLL, LEV_GPU_WAVE_UNROLL, LEV_GPU_TAIL_UNROLL,
                       LEV_GPU_DELAY, WarpPlan::LEV_GPU_PADDING};
#else
constexpr WarpPlan gpu{WarpPlan::reverse, WarpPlan::off, 4, 32, 4, 1, WarpPlan::full};
#endif
static_assert(gpu.delay >= 1 && gpu.delay <= 4);

struct Triangle {
    Index count;
    long* distances;

    ALPAKA_FN_HOST_ACC void put(const Word& a, const Word& b, long distance) const {
        const auto [i, j] = std::minmax(a.index, b.index);
        distances[i * (2 * count - 1 - i) / 2 + j - i - 1] = distance;
    }

    /// A run keeps at most its length in matching occurrences.
    /// Disjoint alphabets are the same bound with no matches at all.
    ALPAKA_FN_HOST_ACC void retain(const Word& pattern, const Word& text, Length hits = 0) const {
        put(pattern, text, std::max(pattern.length, text.length) - std::min(pattern.length, hits));
    }
};

/// alpaka::Simd has no operator ~. Complement the set of rows in each lane.
template<alpaka::concepts::Simd V>
ALPAKA_FN_HOST_ACC constexpr auto operator~(const V& v) { return v ^ std::numeric_limits<GetValueType_t<V>>::max(); }

namespace warp = alpaka::onAcc::warp;
constexpr auto whole = warp::participation::wholeWarp;
template<Acc T_Acc>
constexpr Index lanes_of = T_Acc::getWarpSize();

// A warp distributes one range across threads. Its single-thread CPU
// counterpart owns every index. In a split mask each lane owns one bank.
ALPAKA_FN_ACC ALPAKA_FN_INLINE auto distribute(Acc auto const& acc, auto count) {
    return onAcc::makeIdxMap(acc, onAcc::worker::threadsInBlock, IdxRange{count},
                             onAcc::traverse::Tiled{}, onAcc::layout::Strided{});
}

template<unsigned Width>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE auto load(const Byte* data) {
    Simd<Byte, Width> bytes;
    bytes.copyFrom(data, AutoAligned{});
    return bytes;
}

// Restrict mask construction to the byte range used by a tile.
struct Alphabet {
    unsigned lo = 0, hi = 255;
    bool operator()(Byte c) const { return c >= lo && c <= hi; }
};

/// Split a linear position into a group and an item within it. Nest these
/// on either side of the worker/value boundary; no physical registers are named.
template<Index N>
struct Group {
    static_assert(N > 0);
    ALPAKA_FN_HOST_ACC static constexpr auto item(auto i) { return i % N; }
    ALPAKA_FN_HOST_ACC static constexpr auto group(auto i) { return i / N; }
    ALPAKA_FN_HOST_ACC static constexpr auto at(auto g, auto i) { return g * N + i; }
};

/// One bit per pattern row. A byte selects a contiguous row of blocks.
/// With little scratch per lane, factor that row into two half-byte lookups.
template<class Block, bool split = false>
struct MatchRows {
    Block* base;
    // A block × owner rectangle per byte. One block holds independent short
    // patterns; a split warp lays its blocks down a single column.
    std::conditional_t<split, Index, Size> blocks, width = 1;
    static constexpr unsigned symbols = split ? 32 : 256;

    // Keep a single buffer per host thread, independent of the extent type.
    static Block* storage(Size count) {
        return persistent(count, [](Size n) { return std::vector<Block>(n); }).data();
    }

    // A thread block owns a rectangle of (pattern blocks, owners) per symbol.
    // Short rows and staged stripes have static extents; CPU columns can vary.
    template<class Extent>
    ALPAKA_FN_ACC ALPAKA_FN_INLINE static MatchRows scratch(Acc auto const& acc, Extent extent) {
        constexpr bool local = lanes_of<ALPAKA_TYPEOF(acc)> == 1;
        static_assert(local || alpaka::concepts::CVector<Extent>);
        Block* data;
        if constexpr (local) data = storage(symbols * extent.product());
        else data = onAcc::declareSharedVar<Block[symbols * Extent{}.product()], uniqueId()>(acc);
        return {data, extent.y(), extent.x()};
    }

    ALPAKA_FN_HOST_ACC auto pitch() const { return blocks * width; }
    ALPAKA_FN_HOST_ACC Block* at(Length block, Index slot) const { return base + block * width + slot; }
    MatchRows shifted(Size offset) const { return {base + offset, blocks, width}; }

    // Fill a fresh row or panel after erasing its static extent. This lets
    // CPU stripes share the builder instead of inlining it at every height.
    // Runtime columns call build directly on a cache miss.
    ALPAKA_FN_ACC MatchRows filled(Acc auto const& acc, Index count, auto patterns, Alphabet used,
                                   Length start = 0) const {
        build(acc, count, patterns, used, start);
        return *this;
    }

    // Clear by bank, then distribute (pattern, block) pairs. A worker
    // scans its own blocks in order; one warp can split a column by block.
    ALPAKA_FN_ACC ALPAKA_FN_INLINE void build(Acc auto const& acc, Index count, auto patterns,
                                              Alphabet used, Length start = 0) const {
        constexpr unsigned bits = std::numeric_limits<Block>::digits;
        constexpr Index step = lanes_of<ALPAKA_TYPEOF(acc)>;
        const Index lane = warp::getLaneIdx(acc);
        const auto stride = pitch(); // Keep the pitch invariant across writes to the table.
        const auto [lo, hi] = split ? Alphabet{0, symbols - 1} : used;
        const bool flat = !split && blocks == 1;
        const bool compare = !split && step == 1 && cpu_width >= 8 && blocks > 1 && hi - lo < 64;
        // NUL cannot occur in a word: use row zero for the live segments.
        for (auto i = lo * stride + lane; i < (hi + 1) * stride; i += step)
            base[i] = Block{};
        if (flat && !lane) std::fill_n(base, stride, Block{});
        if constexpr (!split && step > 1) onAcc::syncBlockThreads(acc);
        // A split column assigns each lane the same bank it just cleared.
        // Otherwise one worker builds every block of its pattern.
        constexpr Index shards = split ? step : 1;
        using Work = Group<shards>;
        for (auto index : distribute(acc, count * shards)) {
            const Index i = Work::group(index.x());
            const Word& p = patterns[i];
            const Segment segment = p.segment(i, flat);
            if (flat && p.length) base[segment.slot] |= segment.mask<Block>(p.length);
            for (Length h = Work::item(index.x()); h < blocks; h += shards) {
                Block* row = at(h, segment.slot);
                const Cut rows = Cut::at(p.length - start, h * bits);
                const Length n = rows.take(bits);
                const Byte* data = p.data + (start + rows.first);
                // Complete blocks can use vector compares. A partial block
                // only inserts its own bytes, just like a warp lane.
                if (compare && n == bits) {
                    const auto bytes = load<bits>(data);
                    for (unsigned c = lo; c <= hi; ++c)
                        row[c * stride] = (bytes == static_cast<Byte>(c)).toBits();
                } else for (unsigned j = 0; j < n; ++j) {
                    const Block bit = Block{1} << (j + segment.offset);
                    const Byte c = data[j];
                    if constexpr (split) {
                        row[(c % 16) * stride] |= bit;
                        row[(16 + c / 16) * stride] |= bit;
                    } else row[c * stride] |= bit;
                }
            }
        }
        if constexpr (!split && step > 1) onAcc::syncBlockThreads(acc);
    }

    ALPAKA_FN_HOST_ACC Block get(Byte c, Length block, Index slot) const {
        const Block* p = at(block, slot);
        if constexpr (split) return p[(c % 16) * pitch()] & p[(16 + c / 16) * pitch()];
        else return p[c * pitch()];
    }
};

// Horizontal differences, following can1357: all zero bits mean +1 (the top row).
template<class V>
struct Carry {
    using Block = GetValueType_t<V>;
    V nonpositive, negative;

    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE Carry map(auto f) const { return {f(nonpositive), f(negative)}; }

    ALPAKA_FN_HOST_ACC Carry last() const {
        constexpr Block row = std::numeric_limits<Block>::digits - 1;
        return map([](V v) ALPAKA_LAMBDA_INLINE { return v >> row; });
    }
};

template<class V>
struct Column {
    using Block = GetValueType_t<V>;
    V up = ~V{}, down{}; // Vertical differences: the first column is 0, 1, 2, ...

    // The addition propagates a match down a run of +1 differences.
    // Blank guard rows stop it between independent patterns.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE Carry<V> edge(V match, const Carry<V>& in, V live) const {
        const V active = up & live;
        const V sum = ((match & up) + active) + in.negative;
        return {(active | match | sum) & ~down, active & (match | ~sum)};
    }

    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void advance(V match, const Carry<V>& in, const Carry<V>& across) {
        const V free = match | down;
        const V above = (across.nonpositive << Block{1}) | in.nonpositive;
        up = (((across.negative << Block{1}) | in.negative) & free) | (above & ~free);
        down = free & ~above;
    }

    ALPAKA_FN_HOST_ACC int sum(Size lane, Block live) const {
        return alpaka::popcount(up[lane] & live) - alpaka::popcount(down[lane] & live);
    }
};

/// Each stage needs the same score to choose the next panel's interval.
template<class T>
ALPAKA_FN_ACC ALPAKA_FN_INLINE T warp_sum(Acc auto const& acc, T value) {
    for (Index step = lanes_of<ALPAKA_TYPEOF(acc)> / 2; step; step /= 2)
        value += warp::shflXor(acc, whole, value, step);
    return value;
}

// Count set bits across a distributed range of masks or encoded differences.
ALPAKA_FN_ACC ALPAKA_FN_INLINE Length tally(Acc auto const& acc, Length n, auto bits_at) {
    Length hits = 0;
    for (auto i : distribute(acc, n)) hits += alpaka::popcount(bits_at(i.x()));
    return warp_sum(acc, hits);
}

// Read the same logical pattern order when building masks and storing
// scores. A linear row starts at zero; a circular row wraps at most once.
struct Window {
    Words group;
    Size first = 0;

    ALPAKA_FN_HOST_ACC static auto wrap(auto i, auto n) { return i < n ? i : i - n; }
    ALPAKA_FN_HOST_ACC const Word& operator[](Size offset) const {
        return group[wrap(first + offset, group.size())];
    }

    // Long groups are sorted. A wrapped interval contains both extremes.
    Words bounds(Size count) const {
        return first + count > group.size() ? group : group.subspan(first, count);
    }
};

// A rank selects a pair and the rest of its row. A warp takes just
// the selected pair. A CPU tile can take the row in a single pack.
struct PairRow {
    Index owner, first, count;

    ALPAKA_FN_HOST_ACC static PairRow rectangle(Index width, Index rank, Index row = 0, Index column = 0) {
        const Index offset = rank % width;
        return {row + rank / width, column + offset, width - offset};
    }

    // Give each word its next floor(n/2) partners around a circle.
    // In even groups only the first half owns diametrically opposite
    // partners. This makes two rectangles, the first a square.
    ALPAKA_FN_HOST_ACC static PairRow diagonal(Index n, Index rank) {
        const Index half = n / 2;
        const Index square = half * half;
        PairRow arc = rank < square ? rectangle(half, rank) : rectangle((n - 1) / 2, rank - square, half);
        arc.first = Window::wrap(arc.owner + 1 + arc.first, n);
        return arc;
    }
};

// Own pairs by their later endpoint in ranked order, not by which word
// becomes the pattern. [a,b) means T(b) minus T(a), where T is a triangle.
struct Band {
    Index first, end;

    ALPAKA_FN_HOST_ACC constexpr Index width() const { return end - first; }
    ALPAKA_FN_HOST_ACC constexpr Index count() const { return pairs(end) - pairs(first); }
    auto slice(std::span<Word> words) const { return words.subspan(first, width()); }

    // T(A+B) minus T(A) = T(B) plus A × B. A CPU group takes whole
    // rows of a local triangle (first == 0); a warp takes just one pair.
    ALPAKA_FN_HOST_ACC PairRow at(Index rank) const {
        const Index triangle = pairs(width());
        if (rank >= triangle) return PairRow::rectangle(width(), rank - triangle, 0, first);
        auto arc = PairRow::diagonal(width(), rank);
        arc.owner += first;
        arc.first += first;
        return arc;
    }
};

struct PairDomain {
    Band columns, strips;

    // A cut separates cooperative columns from short rows. Another
    // executor may take a band across that cut, leaving two outer bands.
    static constexpr PairDomain split(Band rows, Index cut) {
        return {{rows.first, cut}, {cut, rows.end}};
    }
    constexpr PairDomain without(Band middle) const {
        return {{columns.first, middle.first}, {middle.end, strips.end}};
    }
};

// A strip owns the earlier texts of one or more adjacent short patterns.
// The last pattern sets the extent; finish clips each column at its diagonal.
struct Strip {
    Words texts, patterns;

    ALPAKA_FN_HOST_ACC static Strip before(const Word* start, Words columns) {
        return {{start, &columns.back()}, columns};
    }
};

/// Where the work lives. Each (stream, stage) has one position per owner:
/// a pattern column or a slot of short patterns. Workers add stages in series.
/// A short row instead spreads independent slots across one or more vectors.
struct Placement {
    Size blocks = 1; // Per stage. Zero borrows a runtime column.
    Index slots = 0; // Nonzero lays the blocks side by side instead of stacking them.
    Index streams = 1;
    Index local_stages = 1;
    Index workers = 1;
};

/// How the work advances. Overlapping bytes in a tick is distinct from
/// unrolling the loop over ticks. Each stage trails its predecessor by delay ticks.
struct Schedule {
    Size bytes = 1;
    Index delay = 0;
    unsigned unroll = 1;
    unsigned tail = unroll;
};

// Lag of the last occupied stage in a nonempty panel. This also bounds
// how far a warp can read beyond its text while draining.
ALPAKA_FN_HOST_ACC constexpr Index drain(Length rows, Index height, Index stages, Index delay) {
    return std::min<Length>((rows - 1) / height, stages - 1) * delay;
}

// Position of a fragment in a staged sweep. Unstaged work starts
// at the origin and needs no drain.
struct Binding {
    Length first; // First pattern row of the panel.
    Index lane;   // First logical position held by this worker.
    Index drain;  // Lag of the last occupied stage across all workers.
};

// The same stream selects the input bytes and the destination word.
// Adjacent texts on a CPU; a warp advances by one whole row of lanes.
struct Texts {
    Words words;
    Index stride = 1;

    ALPAKA_FN_HOST_ACC static Texts one(const Word& text) { return {{&text, 1}}; }
    ALPAKA_FN_HOST_ACC const Word& operator[](Index stream) const { return words[stream * stride]; }

    // Scheduling and execution agree on which equal-length texts share masks.
    ALPAKA_FN_HOST_ACC Size streams(Size slots, Size lanes) const {
        return slots <= 2 * lanes && words.size() > stride && (*this)[0].length == (*this)[1].length ? 2 : 1;
    }
};

// A rectangle is a slice of the pattern masks crossed with one or two
// text intervals. Moving right shifts the text; moving down shifts the masks.
template<class Masks>
struct Fragment {
    Masks table;
    Length length;
    std::array<const Byte*, 2> text;
    Binding binding{};

    ALPAKA_FN_HOST_ACC Fragment section(Length j, Length n) const {
        return {table, n, {text[0] + j, text[1] ? text[1] + j : nullptr}, binding};
    }
};

// An optional link between panels. Its presence selects the cyclic shuffle.
struct Seam {
    Byte* data;
    Length incoming;
    bool outgoing;

    // The change in gain is 1 - horizontal difference: popcount(0, 1, 3).
    // The clipped tail contributes zero. Lane zero writes this edge; all
    // lanes read it before the next panel can reuse the same storage.
    ALPAKA_FN_ACC static Length gain(Acc auto const& acc, const Byte* edge, Length first, Length end) {
        onAcc::syncBlockThreads(acc);
        const Length sum = tally(acc, end - first, [&](Length j) { return Index{edge[first + j]}; });
        onAcc::syncBlockThreads(acc);
        return sum;
    }
};

template<class V, Placement shape, Schedule pace>
struct Stripe {
    static_assert(shape.streams && shape.local_stages && shape.workers);
    static constexpr bool packed = shape.slots != 0, local = shape.workers == 1;
    static constexpr Index stages = shape.workers * shape.local_stages;
    static constexpr Index owners = packed ? shape.slots : V::width() / (shape.streams * shape.local_stages);
    static constexpr Size blocks = packed ? shape.streams * owners / V::width() : shape.blocks;

    // Factor positions as (stream, stage, owner), with owner varying fastest.
    using Slots = Group<owners>;
    using Local = Group<V::width()>;
    using Bits = GetValueType_t<V>;
    static constexpr Index width = std::numeric_limits<Bits>::digits;
    static constexpr Index height = (packed ? 1 : blocks) * width;
    static constexpr Index capacity = stages * height;
    // The logical axes must exactly cover the positions held by one worker.
    static_assert(shape.streams * shape.local_stages * owners == V::width() * (packed ? blocks : 1));
    static_assert(shape.streams == 1 || (shape.streams == 2 && stages == 1));
    static_assert(!packed || (shape.blocks == 1 && stages == 1 && owners % V::width() == 0));
    static_assert(stages == 1 ? pace.delay == 0 : pace.delay > 0 && blocks > 0 && pace.bytes == 1);
    static_assert(pace.bytes && pace.unroll && pace.tail);
    static_assert(local || (V::width() == 1 && owners == 1)); // One padded text per warp.

    std::conditional_t<blocks == 0, std::span<Column<V>>, std::array<Column<V>, blocks>> state;
    std::array<Carry<V>, pace.delay> tail{};

    ALPAKA_FN_HOST_ACC static constexpr Index lag(Index stage) { return stage * pace.delay; }

    // Bind before choosing the straight or cyclic sweep, not inside either loop.
    ALPAKA_FN_HOST_ACC static constexpr Binding place(Cut rows, Index worker) {
        static_assert(stages > 1);
        return {rows.first, Local::at(worker, 0), drain(rows.remaining, height, stages, pace.delay)};
    }

    // A second stream shifts a circular pattern window, but shares guarded slots.
    ALPAKA_FN_HOST_ACC static constexpr Index pattern(Index stream, Index i) { return packed ? i : stream + i; }

    // Decode positions for mask lookup and encode them for scoring and routing.
    // Owners vary fastest. Only one of stream and stage can vary.
    struct Position {
        Index stream, stage, owner;

        ALPAKA_FN_HOST_ACC static constexpr Position decode(Index lane) {
            const Index group = Slots::group(lane);
            return {shape.streams == 1 ? 0u : group, stages == 1 ? 0u : group, Slots::item(lane)};
        }

        // Keep singleton owners constant: dynamic addressing can spill on CUDA.
        ALPAKA_FN_HOST_ACC constexpr Index lane() const {
            return Slots::at(stages == 1 ? stream : stage, owners == 1 ? 0u : owner);
        }
        ALPAKA_FN_HOST_ACC constexpr Index slot() const { return pattern(stream, owner); }
        ALPAKA_FN_HOST_ACC constexpr Size block(Size i) const { return packed ? 0 : stage * blocks + i; }
        ALPAKA_FN_HOST_ACC constexpr Length rows(Length remaining) const {
            if constexpr (stages == 1) return remaining; // Includes runtime columns.
            return Cut::at(remaining, stage * height).take(height);
        }
        ALPAKA_FN_HOST_ACC constexpr Position adjacent(int step) const {
            return {stream, (stage + stages + step) % stages, owner};
        }
    };

    // A worker owns V::width() positions: a pack on CPU, one value per warp thread.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE static V map(Index first, auto f) {
        return V([&](Index i) ALPAKA_LAMBDA_INLINE { return f(Position::decode(first + i)); });
    }

    // Connect each owner to its preceding stage. Divide its logical position
    // into the worker supplying the edge and the SIMD element within it.
    // For a SIMD pack the shuffle distance is zero; for a warp the element is zero.
    // Wrap sends the last stage back to lane zero for the next panel.
    template<bool Wrap>
    ALPAKA_FN_ACC ALPAKA_FN_INLINE static Carry<V> forward(Acc auto const& acc, Index lane, Carry<V> across) {
        return across.map([&](V v) ALPAKA_LAMBDA_INLINE {
            return map(lane, [&](Position pos) ALPAKA_LAMBDA_INLINE {
                // A local pipeline always starts at the top row (+1).
                // All lanes of a warp must participate, even the first.
                if (local && !pos.stage) return Bits{};
                const Index src = pos.adjacent(-1).lane();
                const Bits value = v[Local::item(src)];
                if constexpr (Wrap) return warp::shfl(acc, whole, value, Local::group(src));
                return warp::shflUp(acc, whole, value, Local::group(owners));
            });
        }).last();
    }

    // Horizontal differences enter at the top. With no preceding panel
    // the top edge is +1 (zero bits); later stages consume delayed carries.
    template<class Link>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE Carry<V> top(Binding binding, Length t, Link seam) const {
        const Index lane = binding.lane;
        Bits edge = 0;
        if constexpr (!std::is_null_pointer_v<Link>)
            if (!lane && t < seam.incoming) edge = seam.data[t];
        // Selecting each bit separately matters in the unrolled CUDA loop.
        auto inject = [&](V v, Bits bit) ALPAKA_LAMBDA_INLINE { return !local && !lane ? V::fill(bit) : v; };
        return {inject(tail.front().nonpositive, edge & 1), inject(tail.front().negative, edge >> 1)};
    }

    // Only the last block crosses lanes. A cyclic shuffle also brings the
    // bottom edge to lane zero, which reads the seam ahead of its writes.
    template<class Link>
    ALPAKA_FN_ACC ALPAKA_FN_INLINE void bottom(Acc auto const& acc, Binding binding, Length t,
                                              Carry<V> across, Link seam) {
        constexpr bool wrap = !std::is_null_pointer_v<Link>;
        static_assert(!wrap || !local);
        for (Size j = 1; j < pace.delay; ++j) tail[j - 1] = tail[j];
        tail.back() = forward<wrap>(acc, binding.lane, across);
        if constexpr (wrap)
            if (!binding.lane && seam.outgoing && t >= binding.drain) {
                const auto out = tail.back();
                seam.data[t - binding.drain] = Byte(out.nonpositive[0] | (out.negative[0] << 1));
            }
    }

    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE static void clock(Binding binding, Length length, auto tick) {
        constexpr unsigned factor = pace.unroll;
        // The worker commits through its last stage. A SIMD pack advances
        // all its stages together; a warp thread has just its own stage.
        const Length skew = lag(Position::decode(binding.lane).stage + shape.local_stages - 1);
        // Full groups need no per-lane commit test. Frozen lanes still shuffle through the drain.
        Length t = 0;
        if constexpr (!local && factor > 1) {
            for (; t + factor <= length; t += factor) {
                #pragma unroll
                for (unsigned i = 0; i < factor; ++i) tick(t + i, true);
            }
        }
        // Full groups and the predicated wave drain can use different clocks.
        constexpr unsigned remainder = pace.tail;
        #pragma unroll remainder
        for (; t < length + binding.drain; t += pace.bytes) tick(t, t < length + skew);
    }

    // One staged text or up to two equal-length texts sharing the masks.
    ALPAKA_FN_HOST_ACC static auto bind(auto table, Texts texts, Binding binding = {}) {
        const Byte* other = shape.streams == 2 ? texts[1].data : nullptr;
        return Fragment{table, texts[0].length, {texts[0].data, other}, binding};
    }

    // Advance a rectangle: state is its left edge on entry and right edge
    // on return. A section keeps that edge for its successor; a panel can
    // also pass its bottom edge to the next panel through a seam.
    template<class Masks, class Worker = std::nullptr_t, class Link = std::nullptr_t>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void sweep(Fragment<Masks> part, const Worker& acc = {}, Link seam = {}) {
        if constexpr (!local) static_assert(shape.workers == lanes_of<Worker>);
        const auto& [table, length, text, placement] = part;
        // A single stage always starts at zero. Keep that a compile-time
        // fact even when the caller materializes the fragment out of line.
        const Binding binding = stages == 1 ? Binding{} : placement;
        const Index lane = binding.lane;
        if constexpr (pace.delay)
            tail.fill({map(lane, [](Position pos) ALPAKA_LAMBDA_INLINE { return Bits(pos.stage != 0); }), V{}});
        clock(binding, length, [&](Length t, bool commit) ALPAKA_LAMBDA_INLINE {
            std::array<Carry<V>, pace.bytes> carry{};
            if constexpr (pace.delay) carry[0] = top(binding, t, seam);
            auto block = [&](Size i) ALPAKA_LAMBDA_INLINE {
                // For a horizontal row, load live and match bits from the same
                // slots. A vertical stack instead advances the block address.
                const Index base = packed ? Local::at(i, 0) : lane;
                V live = ~V{};
                if constexpr (packed) live.copyFrom(table.at(0, Position::decode(base).slot()), AutoAligned{});
                for (Size k = 0; k < pace.bytes; ++k) {
                    const V match = map(base, [&](Position pos) ALPAKA_LAMBDA_INLINE {
                        const auto j = static_cast<std::ptrdiff_t>(t + k) - lag(pos.stage);
                        if (pace.delay && local && static_cast<Length>(j) >= length) return Bits{}; // Warp input is padded.
                        // A clipped panel can start inside the text, past the zero padding.
                        if constexpr (!std::is_null_pointer_v<Link>)
                            if (j < 0) return Bits{};
                        return table.get(text[pos.stream][j], pos.block(i), pos.slot());
                    });
                    const auto across = state[i].edge(match, carry[k], live);
                    if constexpr (pace.delay)
                        if (i + 1 == blocks) bottom(acc, binding, t, across, seam);
                    if (commit) state[i].advance(match, carry[k], across);
                    if constexpr (!packed) carry[k] = across.last();
                }
            };
            if constexpr (blocks)
                alpaka::apply([&](auto... h) ALPAKA_LAMBDA_INLINE { (block(h), ...); }, iotaCVec<Size, blocks>());
            else
                for (Size h = 0; h < state.size(); ++h) block(h);
        });
    }

    // Invert the mask lookup: a pattern segment names its owner and bit
    // range. Each worker scores only the stages it holds.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE long score(const Word& p, Index ordinal, Index stream,
                                                  Binding binding = {}) const {
        const Segment segment = p.segment(ordinal, packed);
        Position pos{stream, Position::decode(binding.lane).stage, segment.slot};
        long sum = 0;
        for (Index stage = 0; stage < shape.local_stages; ++stage, ++pos.stage) {
            const Index lane = pos.lane();
            const Index i = Local::item(lane);
            const auto* column = state.data() + (packed ? Local::group(lane) : 0);
            Length n = pos.rows(p.length - binding.first);
            // Keep single-block scores at a constant address (no CUDA stack slot).
            if constexpr (blocks != 1 && !packed)
                for (; n > width; n -= width) sum += (column++)->sum(i, ~Bits{});
            if (n) sum += column->sum(i, segment.mask<Bits>(n));
            // Undo padding using the edges queued at the receiving stage.
            if (stage + 1 < shape.local_stages) {
                const Index next = Local::item(pos.adjacent(1).lane());
                for (auto y : tail) sum += y.nonpositive[next] + y.negative[next];
            }
        }
        return sum;
    }

    // Rebuild masks at the start of each panel. A SIMD pack takes one panel
    // and scores each owner at its own length. A warp can accumulate several
    // panels for one owner. Specialize on the presence of a seam so the
    // compiler need not carry panel bookkeeping through a one-panel sweep.
    template<class Buffer = std::nullptr_t>
    ALPAKA_FN_ACC ALPAKA_FN_INLINE static void staged(Acc auto const& acc, Triangle result, Word text,
                                                      auto patterns, Index count, Alphabet used, Buffer buffer = nullptr) {
        constexpr bool linked = !std::is_null_pointer_v<Buffer>;
        static_assert(stages > 1 && (local || owners == 1) && !(local && linked));
        const Index lane = warp::getLaneIdx(acc);
        // A pack drains its whole physical panel, even for shorter owners.
        // A single distributed owner can stop at its last occupied stage.
        const Length extent = local ? capacity : patterns[0].length;
        // A linked panel always contains the main diagonal. Substituting
        // down it, then inserting to the text end, costs at most text.length.
        Length prefix = text.length;
        Corridor path{extent, text.length, text.length};
        auto project = [&](Length x, Length n, Frontier) ALPAKA_LAMBDA_INLINE -> Frontier {
            if constexpr (!linked) return {0, text.length};
            // Inside the panel use gain <= 2 min(x,y) to bound the text span.
            const Length end = x + n;
            return {x - std::min(x, path.last_x()), end + std::min(text.length - end, path.last_y())};
        };
        Frontier::walk(extent, linked ? capacity : extent, text.length, project,
                       [&](Cut rows, Length, Frontier live, Length previous) ALPAKA_LAMBDA_INLINE {
            Stripe wave;
            const auto panel = MatchRows<Bits, !local>::scratch(acc, CVec<Index, blocks * stages, owners>{});
            const auto table = panel.filled(acc, count, patterns, used, rows.first);
            const auto part = bind(table, Texts::one(text), place(rows, lane));
            const bool more = linked && rows.remaining > capacity;
            if constexpr (!linked) wave.sweep(part, acc);
            else {
                // Extend a truncated incoming edge by +1. The left edge is
                // already +1; the total below extends the right edge to text.length.
                const Seam seam{buffer + live.first, previous - live.first, more};
                wave.sweep(part.section(live.first, live.size()), acc, seam);
            }
            for (Index i = 0; i < count; ++i) {
                const Word& p = patterns[i];
                const long delta = wave.score(p, i, 0, part.binding);
                const int total = warp_sum(acc, static_cast<int>(delta));
                if (more) {
                    prefix += total;
                    // Recover the gain at the probe by backing up from the
                    // right edge. The seam already holds the differences.
                    const Length x = rows.first + capacity, y = path.probe(x);
                    const Size gain = Size{x} + text.length - prefix;
                    path.tighten(x, y, gain - Seam::gain(acc, buffer, y, live.end));
                } else if (!lane) result.put(text, p, prefix + total);
            }
        });
    }

    // Invert the mask lookup for every complete result held by this worker.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void finish(Triangle result, Texts batch, Window patterns, Size count) const {
        static_assert(local);
        for (Index t = 0; t < shape.streams; ++t) {
            const Word& text = batch[t];
            for (Index i = 0; i < count; ++i) {
                const Word& p = patterns[pattern(t, i)];
                if (packed && &p <= &text) continue;
                result.put(text, p, text.length + score(p, i, t));
            }
        }
    }
};

// Specialize just the stream count, packs or blocks per stage, not the tile.
template<Size First, Size Last>
ALPAKA_FN_HOST_ACC void specialize(Size size, auto run) {
    if constexpr (First < Last)
        if (size > First) return specialize<First + 1, Last>(size, run);
    run.template operator()<First>();
}

// A row reuses the same masks for every earlier text. SIMD slots may
// contain several patterns behind guard rows. A warp broadcasts one
// pattern and distributes the texts across its lanes instead.
template<class V, Size Slots>
ALPAKA_FN_ACC ALPAKA_FN_INLINE void short_row(Acc auto const& acc, Triangle result, Strip strip,
                                             Alphabet used = {}, bool pair = true) {
    constexpr Index stride = lanes_of<ALPAKA_TYPEOF(acc)>;
    constexpr unsigned unroll = stride == 1 ? 2 : gpu.short_unroll;
    const Index lane = warp::getLaneIdx(acc);
    const auto [texts, patterns] = strip;
    const auto row = MatchRows<Wide>::scratch(acc, CVec<Index, 1, Slots>{});
    const auto table = row.filled(acc, patterns.size(), Window{patterns}, used);
    for (Index i = lane; i < texts.size();) {
        // Pairing reuses masks but can pull warp lanes out of step on stores.
        const Texts batch{texts.subspan(i), stride};
        const Size n = pair ? batch.streams(Slots, V::width()) : 1;
        specialize<1, 2>(n, [&]<Size N>() ALPAKA_LAMBDA_INLINE {
            Stripe<V, Placement{.slots = Slots, .streams = N}, Schedule{.unroll = unroll}> stripe;
            stripe.sweep(stripe.bind(table, batch));
            stripe.finish(result, batch, {patterns}, patterns.size());
        });
        i += n * stride;
    }
}

// Count one byte across the threads of a warp and the elements of a pack.
ALPAKA_FN_ACC ALPAKA_FN_INLINE Length occurrences(Acc auto const& acc, Word text, Byte c) {
    constexpr unsigned width = lanes_of<ALPAKA_TYPEOF(acc)> == 1 ? 64 : 1;
    const auto chunks = text.length / width;
    Length hits = tally(acc, chunks, [&](Length i) { return (load<width>(text.data + i * width) == c).toBits(); });
    if constexpr (width > 1)
        hits += std::count(text.data + chunks * width, text.data + text.length, c);
    return hits;
}

// One text row, from a singleton run on a warp to a batch on the CPU.
// For many runs it is cheaper to count the entire alphabet just once.
// CPU spans share the original order; on device pass singleton arrays by
// value so the compiler can keep the selected words in registers.
ALPAKA_FN_ACC ALPAKA_FN_INLINE void count_runs(Acc auto const& acc, Triangle result, auto runs, auto texts) {
    const bool batch = host && runs.size() > 3;
    for (const Word& text : texts) {
        std::array<Length, 256> hits;
        if (batch && !text.uniform) {
            hits.fill(0);
            for (Byte c : text.bytes()) ++hits[c];
        }
        for (const Word& run : runs) {
            if (host && &run >= &text) break;
            const Byte c = run.data[0];
            const Length n = text.uniform ? (text.data[0] == c ? text.length : 0)
                             : batch ? hits[c] : occurrences(acc, text, c);
            if (!warp::getLaneIdx(acc)) result.retain(run, text, n);
        }
    }
}

namespace packs {
using Bits = Wide;
// Tile capacity and job size are independent. Zero packs selects the native
// heuristic; a negative text cap selects adaptive jobs, zero the byte budget.
struct Plan {
    unsigned packs;
    int texts;
    Sort sort;
    bool trim;
};
#ifdef LEV_CPU_PACKS
constexpr Plan plan{LEV_CPU_PACKS, LEV_CPU_TEXTS, Sort{LEV_CPU_SORT_SHORT}, LEV_CPU_TRIM};
#else
constexpr Plan plan{0, -1, Sort::mixed, true};
#endif

// Width and tile budgets are heuristics measured on Ryzen 9950X3D, i9-10980XE
// and DGX Spark. Register pressure and microarchitecture matter as well as width.
// On a two-lane CPU, advance two independent registers per pack.
constexpr unsigned lanes = cpu_width == 2 ? 4 : cpu_width;
constexpr unsigned flat_packs = plan.packs ? plan.packs : cpu_width == 2 ? 4 : 8;
static_assert(flat_packs * lanes - 1 <= std::numeric_limits<Byte>::max());
constexpr Size min_split = 32;
constexpr Size first_triple = 4, first_tall = 6, max_height = 16;
constexpr Size half(Size n) { return divCeil(n, Size{2}); }
constexpr bool staged(Size h) { return h >= first_tall && h <= max_height; }
constexpr Size blocks(Size length) { return divCeil(length, bits); }
using Pack = Simd<Bits, lanes>;
using State = Column<Pack>;
using Masks = MatchRows<Bits>;
template<Size Rows, bool Dual, Size Steps = 1>
using Columns = Stripe<Pack, Placement{.blocks = Rows, .streams = Dual ? 2u : 1u},
                       Schedule{.bytes = Rows ? Steps : 1, .unroll = 2}>;

/// Patterns in a tile are a circular range of a group. A row holds the masks for one byte,
/// in block order, with the same block of all the patterns contiguous.
struct Tile {
    Words texts;
    Window patterns;
    // Default to the next linear pack. A circle supplies its own arc length;
    // a guarded row supplies its occupied slots, and runs use zero slots.
    Size slots = std::min<Size>(lanes, patterns.group.size() - patterns.first);
    Size height = slots ? blocks(patterns.bounds(slots).front().length) : 0;

    static Alphabet alphabet(Window words, Size count) {
        Byte lo = 255, hi = 0;
        for (Size i = 0; i < count; ++i)
            for (Byte c : words[i].bytes()) {
                lo = std::min(lo, c);
                hi = std::max(hi, c);
            }
        return {lo, hi};
    }

    void scan(Acc auto const& acc, Triangle result, Words* cache) const {
        const Words group = patterns.group;
        if (!height) return count_runs(acc, result, group, texts);

        // A half pack uses the spare lanes for a second stage or text.
        constexpr bool can_split = cpu_width >= 4 && lanes % 2 == 0;
        const bool half_pack = can_split && staged(height) && slots <= lanes / 2;
        // A whole group covers every window and text alphabet. Invalidate
        // its key before any other use of this worker's scratch.
        const bool keep = cache && !half_pack && staged(height) && group.size() >= lanes;
        const bool hit = keep && cache->data() == group.data() && cache->size() == group.size();
        if (cache) *cache = keep ? group : Words{};
        const Alphabet used = keep ? Alphabet{1, 255} : alphabet({texts}, texts.size());

        if (height == 1)
            return specialize<1, flat_packs>(divCeil(slots, Size{lanes}), [&]<Size N> {
                short_row<Pack, N * lanes>(acc, result, {texts, group}, used);
            });
        if constexpr (can_split)
            if (half_pack && texts.size() == 1)
                return specialize<half(first_tall), half(max_height)>(half(height), [&]<Size Rows> {
                    using Wave = Stripe<Pack, Placement{.blocks = Rows, .local_stages = 2}, Schedule{.delay = 2}>;
                    Wave::staged(acc, result, texts.front(), patterns, slots, used);
                });

        // A retained group repeats its first few columns to cover the wrap.
        // Two adjacent texts need only one extra column.
        const Size width = keep ? group.size() + lanes - 1 : half_pack ? lanes / 2 + 1 : lanes;
        const Masks layout = Masks::scratch(acc, Vec{keep ? blocks(group.front().length) : height, width});
        if (!hit) layout.build(acc, keep ? width : slots + half_pack, keep ? Window{group} : patterns, used);
        const Masks table = layout.shifted(keep ? patterns.first : 0);
        if constexpr (can_split)
            if (half_pack) return columns<1, true>({texts}, table, result);

        // For disjoint alphabets substitution plus length change is optimal.
        const bool test = cpu_width == 2 && staged(height) && texts.size() > 1;
        const Alphabet present = test ? alphabet(patterns, slots) : Alphabet{};
        for (const Word& text : texts)
            if (test && std::ranges::none_of(text.bytes(), present)) {
                for (Index i = 0; i < slots; ++i) result.retain(patterns[i], text);
            } else if (cpu_width <= 2 && height >= first_triple && height < first_tall)
                columns<3>(Texts::one(text), table, result);
            else columns<(cpu_width > 2 ? 1 : 2)>(Texts::one(text), table, result);
    }

    template<Size Steps, bool Dual = false>
    void columns(Texts batch, Masks table, Triangle result) const {
        static thread_local std::vector<State> state;
        state.assign(height, State{});
        const bool prune = Dual || (cpu_width <= 2 && staged(height));
        Columns<0, Dual> whole{state};
        const auto input = whole.bind(table, batch);
        const Size n = input.length;
        const Words bounds = patterns.bounds(slots);
        const Size shortest = bounds.back().length, longest = bounds.front().length;
        // A common cost bound covers every pattern in the pack.
        Corridor path{n, shortest, longest};
        // Fixed sections take whole ticks. The pruning intervals are
        // multiples of the active tick width (48 × 1 or 10 × 2 bytes).
        const Size stop = height > max_height ? 0 : n - n % Steps;
        const Size interval = prune ? (Dual ? 48 : 20) : stop;
        auto project = [&](Size j, Size length, Frontier live) -> Frontier {
            if (!prune) return {0, height};
            auto [begin, end] = live;
            // Retired blocks stay frozen: their vertical sums still give
            // the prefix at the top of the live band.
            std::array<Index, lanes> edge{};
            const Size probe = path.probe(j, bits);
            for (Size h = 1; h <= end; ++h) {
                for (Size i = 0; i < lanes; ++i)
                    edge[i] += bits - state[h - 1].sum(i, ~Bits{});
                if (h == probe) path.tighten(j, h * bits, std::ranges::min(edge));
                if (h < height && j > path.last_x(std::ranges::max(edge))) begin = h;
                // At full height there is no need to scan beyond the
                // probe and the first boundary that cannot be retired.
                else if (end == height && h >= probe) break;
            }
            // During the next interval the gain can increase by at most two per byte.
            return {begin, blocks(length + path.last_y(std::ranges::max(edge)))};
        };
        Frontier::walk(stop, interval, height, project, [&](Cut bytes, Length length, Frontier live, Length) {
            const Size begin = live.first;
            // Three-byte ticks only run on unpruned four- and five-block tiles.
            // Keep each fixed sweep out of the pruning loop: inlining all
            // heights slowed the narrow SIMD path on the Spark.
            constexpr Size low = Steps == 3 ? first_triple : 1, high = Steps == 3 ? first_tall - 1 : max_height;
            specialize<low, high>(live.size(), [&]<Size Rows>() __attribute__((noinline)) {
                Columns<Rows, Dual, Steps> part;
                std::copy_n(state.data() + begin, Rows, part.state.begin());
                auto section = input.section(bytes.first, length);
                section.table = table.shifted(begin * table.width);
                part.sweep(section);
                std::copy_n(part.state.begin(), Rows, state.data() + begin);
            });
        });
        // The same one-byte sweep handles leftover bytes and arbitrary heights.
        if (stop < n) whole.sweep(input.section(stop, n - stop));
        whole.finish(result, batch, patterns, slots);
    }
};

struct Jobs {
    std::span<Tile> tiles;
    Size* next;

    void operator()(Acc auto const& acc, Triangle result) const {
        run(acc, result, acc[layer::block].idx().x());
    }

    void run(Acc auto const& acc, Triangle result, Size first) const {
        Words cache; // Content is valid only for this invocation, not the next list.
        const bool reuse = cpu_width == 2 && acc[layer::block].count().x() <= 2;
        for (Size i = first; i < tiles.size(); i = onAcc::atomicAdd(acc, next, Size{1}))
            tiles[i].scan(acc, result, reuse ? &cache : nullptr);
    }
};

void schedule(Words words, std::span<Word> texts, PairDomain work, Size concurrency, auto launch) {
    // With one worker there is no reason to split a pack's texts across tiles.
    // With many workers, cap the bytes per tile to keep the longest jobs short.
    // With more than ten workers the Spark also uses the slower Cortex-A725s.
    const bool mixed = cpu_width == 2 && concurrency > 10;

    // A full short triangle can fill a single SIMD strip. Split its texts
    // independently of the slots. Aim for 16–32 texts per job to amortize
    // rebuilding the masks. In mixed and hybrid bands keep the byte budget;
    // bounded (-2) also caps the short strips by rows, whichever comes first.
    const bool bounded = plan.texts == -2 && work.strips.first;
    Size rows = 0;
    if ((!work.strips.first || bounded) && concurrency > 1) {
        if constexpr (plan.texts >= 0) rows = static_cast<Size>(plan.texts);
        else if ((bounded ? work.strips.width() : texts.size()) >= min_split) rows = std::clamp(texts.size() / concurrency, Size{16}, Size{32});
    }
    std::vector<Tile> tiles;
    tiles.reserve(2 * words.size());
    // Split one axis of a tile. For runs, give wide workers separate result
    // rows; otherwise reuse one histogram per text. A zero byte budget means
    // one text for a partial rectangle.
    auto enqueue = [&](Tile tile, Size budget = 0) {
        if (tile.height > 1 && tile.slots == lanes)
            budget = concurrency == 1 ? ~Size{} : concurrency <= 8 ? 640 : mixed ? 256 : 384;
        const bool by_run = !tile.height && cpu_width >= 8 && concurrency > 1;
        Words& axis = by_run ? tile.patterns.group : tile.texts;
        for (Words batch = axis; !batch.empty();) {
            Size n = 1, bytes = batch.front().length;
            if (!tile.height) n = std::min<Size>(batch.size(), by_run ? 3 : 4);
            else if (tile.height == 1 && rows && !bounded) n = std::min(batch.size(), rows);
            else {
                const Size end = bounded && tile.height == 1 && rows ? std::min(batch.size(), rows) : batch.size();
                while (n < end && bytes + batch[n].length <= budget) bytes += batch[n++].length;
            }
            if (tile.height == 1 && n == 1) n = Texts{batch}.streams(tile.slots, lanes);
            axis = batch.first(n);
            tiles.push_back(tile);
            // The last pattern follows the last text. Only the last batch.size()
            // patterns can still be above the diagonal. Keep their slot numbers.
            if (plan.trim && tile.height == 1) {
                auto& group = tiles.back().patterns.group;
                group = group.last(std::min(group.size(), batch.size()));
            }
            batch = batch.subspan(n);
        }
    };

    // Take a bounded prefix spanning at most four heights. In a staged
    // pack even the shortest pattern must fill the entire first stage.
    auto take = [](Words& rest, Size cap) {
        const Size height = blocks(rest.front().length);
        const Size lower = height < first_tall ? 2 : std::max(first_tall, height - 3);
        Size n = 1;
        while (n < rest.size() && n < cap && blocks(rest[n].length) >= lower) ++n;
        return std::exchange(rest, rest.subspan(n)).first(n);
    };
    for (Words remaining = work.columns.slice(texts); !remaining.empty();) {
        // At most one circular pack of partners per text.
        const Words group = take(remaining, 2 * lanes + 1);
        const Size n = group.size(), height = blocks(group.front().length);
        // For an odd group each owner has the same number of pairs. Two adjacent
        // half packs can advance together if all columns have the same height and length.
        const bool pair = cpu_width >= 8 && n % 2 != 0 && n <= lanes + 1 && staged(height)
                          && group.front().length == group.back().length;
        const Size step = pair ? 2 : 1;
        const Band circle{0, static_cast<Index>(n)};
        for (Index rank = 0; rank < circle.count();) {
            const auto [owner, first, count] = circle.at(rank);
            tiles.push_back({group.subspan(owner, std::min(step, n - owner)), {group, first}, count});
            rank += step * count;
        }
        // Settle all later pairs now. Full packs are patterns against the
        // whole suffix; the leftover texts face height-bounded suffix packs.
        const Size full = n / lanes * lanes;
        for (Size k = 0; k < full; k += lanes) enqueue({remaining, {group, k}});
        for (Words suffix = remaining; full < n && !suffix.empty();)
            enqueue({group.subspan(full), {take(suffix, lanes)}});
    }

    // Place each short pattern in the first slot with enough free rows.
    // Two guard bits stop addition carries and reset both horizontal differences.
    // A partner's rows remain texts for later strips.
    for (auto shorts = work.strips.slice(texts); !shorts.empty();) {
        std::array<Byte, flat_packs * lanes> next{};
        // A shorter pattern may still fit after a spill. Move each fit to
        // the front without disturbing the order of the skipped patterns.
        // Each non-run needs at least two bytes plus the two guard rows.
        constexpr Size lookahead = flat_packs * lanes * ((bits + 2) / 4);
        Word* split = shorts.data();
        for (Word& p : shorts.first(std::min(lookahead, shorts.size()))) {
            const auto slot = std::ranges::find_if(next, [&](Byte b) { return b + p.length <= bits; });
            if (slot == next.end()) continue;
            p.slot = slot - next.begin();
            p.offset = std::exchange(*slot, *slot + p.length + 2);
            std::rotate(split, &p, &p + 1);
            ++split;
        }
        const Size used = std::ranges::find(next, Byte{}) - next.begin();
        const Strip strip = Strip::before(texts.data(), {shorts.data(), split});
        shorts = shorts.subspan(strip.patterns.size());
        // More independent columns per text mean fewer bytes per tile.
        const Size limit = cpu_width == 2 ? (mixed ? 160 : 384) : used > 2 * lanes ? 640 : 1024;
        enqueue({strip.texts, {strip.patterns}, used, 1}, concurrency == 1 ? ~Size{} : limit);
    }
    // Runs precede the ranked words, even if this team owns just a prefix.
    const Words runs{words.data(), texts.data()};
    if (!runs.empty()) enqueue({words, {runs}, 0});

    const Size workers = std::min<Size>(tiles.size(), concurrency);
    // A group of similar tiles can straddle two waves. Reverse alternate waves
    // to separate such tiles in the queue, without estimating or sorting their costs.
    if constexpr (cpu_width >= 4)
        for (Size i = workers; i < tiles.size(); i += 2 * workers)
            std::reverse(tiles.begin() + i, tiles.begin() + std::min(i + workers, tiles.size()));
    alignas(getCachelineSize(api::host, deviceKind::cpu)) Size next = workers;
    launch(workers, Jobs{tiles, &next});
}
} // namespace packs

namespace warps {
using Bits = std::uint32_t;
constexpr Index width = std::numeric_limits<Bits>::digits; // Pattern bytes per lane.

/// A warp takes one pair in the prefix triangle and cross rectangle, or
/// a column of the short triangle, one independent text per lane.
struct Jobs {
    const Word* words;
    Byte* boundaries;
    Index longest;
    Band strips;

    ALPAKA_FN_ACC void operator()(Acc auto const& acc, Triangle result, Index covered = 0) const {
        const Index rank = acc[layer::block].idx().x();
        constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>;
        using Wave = Stripe<Simd<Bits, 1>, Placement{.workers = lanes},
                            Schedule{.delay = gpu.delay, .unroll = gpu.wave_unroll, .tail = gpu.tail_unroll}>;
        const Band columns{covered, strips.first};
        PairRow arc;
        if (rank < columns.count()) arc = columns.at(rank);
        else {
            // Prepend one row of short strips to the long × short rectangle.
            // Skip its first cell: the first short word has no earlier short text.
            arc = PairRow::rectangle(strips.width(), rank - columns.count() + 1, 0, strips.first);
            if (!arc.owner) {
                const Strip strip = Strip::before(words + strips.first, {words + arc.first, 1});
                const bool pair = gpu.pairing == WarpPlan::equal_stride ||
                                  (gpu.pairing == WarpPlan::mixed_only && strips.first != 0);
                return short_row<Simd<Wide, 1>, 1>(acc, result, strip, {}, pair);
            }
            --arc.owner;
        }
        const Index a = std::min(arc.owner, arc.first), b = std::max(arc.owner, arc.first);
        const bool keep = words[a].length <= Wave::capacity;
        const Word pattern = words[keep ? a : b], text = words[keep ? b : a];
        if (pattern.uniform || text.uniform)
            return count_runs(acc, result, std::array{text.uniform ? text : pattern},
                              std::array{text.uniform ? pattern : text});

        // Circular ranks scatter tall pairs. Their ordinary triangle
        // indices still fit exactly in the allocated seam storage.
        if (pattern.length > Wave::capacity)
            Wave::staged(acc, result, text, std::array{pattern}, 1, {}, boundaries + (pairs(b) + a) * longest);
        else Wave::staged(acc, result, text, std::array{pattern}, 1, {});
    }
};

void schedule(auto& queue, std::span<Word> words, PairDomain work, Index lanes, Triangle result, auto launch) {
    static_assert(sizeof(Word) == 16 || host);
    const Size table = words.size_bytes(), count = pairs(result.count);
    // Even inactive lanes can read before the first byte. Keep the full
    // leading guard. Between words only active stages need zeroes; the
    // same gap covers the drain. Short-only lists need just a terminator.
    const Index longest = words.front().length;
    // Keep word addresses fixed when comparing one and two ticks, never under-pad a longer delay.
    constexpr Index budget = gpu.padding == WarpPlan::wide ? std::max(Index{2}, gpu.delay) : gpu.delay;
    const Index guard = lanes * budget;
    Index gap = guard;
    if constexpr (gpu.padding == WarpPlan::active)
        gap = work.strips.first ? drain(longest, width, lanes, gpu.delay) : 1;
    Size bytes = table + guard, tall = 0;
    for (const Word& word : words) {
        bytes += Size{gap} + word.length;
        tall += word.length > lanes * width;
    }
    const Index shorts = work.strips.width();
    const Index blocks = work.columns.count() + (work.strips.first + 1) * shorts - (shorts != 0);
    // Keep the original seam indices unless the partner owns every multi-panel pair.
    const Size storage = bytes + (work.columns.first < tall ? pairs(tall) * longest : 0);
    auto& packed = persistent(bytes, [&](Size n) { return onHost::allocMapped<Byte>(queue, n); });
    auto& copy = persistent(storage, [&](Size n) { return onHost::alloc<Byte>(queue.getDevice(), n); });
    auto& scores = persistent(count, [&](Size n) { return onHost::allocMapped<long>(queue, n); });

    // Reverse the short triangle, not the caller's indices. For input-ordered
    // strips the pattern now fixes the output row; text lanes walk along it.
    if (gpu.order == WarpPlan::reverse || (gpu.order == WarpPlan::short_only && !work.strips.first))
        std::ranges::reverse(work.strips.slice(words));
    // Rebase the disposable records in place.
    Byte* pos = std::fill_n(packed.data() + table, guard, Byte{});
    for (Word& word : words) {
        Byte* end = std::copy_n(word.data, word.length, pos);
        word.data = copy.data() + (pos - packed.data());
        pos = std::fill_n(end, gap, Byte{});
    }
    std::memcpy(packed.data(), words.data(), table);
    onHost::memcpy(queue, copy, packed, bytes);
    const Jobs jobs{reinterpret_cast<const Word*>(copy.data()), copy.data() + bytes, longest, work.strips};
    launch(blocks, jobs, scores.data());
    onHost::wait(queue);
    std::copy_n(scores.data(), count, result.distances);
}
} // namespace warps

template<bool cpu = host>
bool solve(char** input, Triangle result, auto schedule) {
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue(std::conditional_t<cpu, queueKind::Blocking, queueKind::NonBlocking>{});
    static const Index lanes = device.getDeviceProperties().warpSize;
    std::vector<Word> words;
    words.reserve(result.count);
    Size short_count = 0;
    for (Index i = 0; i < result.count; ++i) {
        const auto* p = reinterpret_cast<const Byte*>(input[i]);
        const Size n = std::strlen(input[i]);
        // A device index must also hold the final panel and the drain ticks.
        if constexpr (!cpu)
            if (n > std::numeric_limits<Index>::max() - lanes * warps::width) return false;
        const bool uniform = n < 2 || std::memcmp(p, p + 1, n - 1) == 0;
        if constexpr (cpu && packs::plan.sort == Sort::strips)
            short_count += !uniform && n <= bits;
        words.push_back({p, static_cast<Length>(n), static_cast<std::uint16_t>(i), uniform});
    }
    // CPU tiles settle runs separately. On the GPU, include runs in the
    // same split so all multi-panel words stay in one contiguous prefix.
    std::span<Word> ranked{words};
    if constexpr (cpu) ranked = std::ranges::partition(ranked, [](const Word& w) { return w.uniform; });
    const auto tall = [](const Word& w) { return w.length > bits; };
    // Ordering short words also changes the locality of their output stores.
    // Preserve their order here, not necessarily through run peeling or packing.
    constexpr Sort sort = cpu ? packs::plan.sort : gpu.order == WarpPlan::length ? Sort::all
                           : gpu.order == WarpPlan::reverse ? Sort::prefix : Sort::mixed;
    if (sort == Sort::all || std::ranges::any_of(ranked, tall)) {
        auto by_length = ranked;
        if (sort == Sort::prefix || (sort == Sort::strips && short_count >= packs::min_split))
            by_length = {ranked.begin(), std::ranges::stable_partition(ranked, tall).begin()};
        std::ranges::sort(by_length, std::greater{}, &Word::length);
    }
    const auto first = std::ranges::partition_point(ranked, tall);
    const auto work = PairDomain::split({0, static_cast<Index>(ranked.size())}, first - ranked.begin());
    // A block is exactly one warp (one thread on the CPU).
    auto launch = [&](auto blocks, auto jobs, long* mapped = nullptr) {
        const Triangle target{result.count, mapped ? mapped : result.distances};
        queue.enqueue(onHost::ThreadSpec{Vec{blocks}, Vec{static_cast<decltype(blocks)>(lanes)}, executor},
                      KernelBundle{jobs, target});
    };
    if constexpr (cpu) schedule(words, ranked, work, device.getConcurrency(executor), launch, result);
    else warps::schedule(queue, words, work, lanes, result, launch);
    return true;
}
} // namespace

// The caller frees the distance array first, then the result.
struct distances_result_t {
    long* distances;
    int count;
};

static distances_result_t* calculate(char** words, int count, auto schedule) noexcept {
    const Size total = pairs(count);
    if (count < 0 || total > std::numeric_limits<int>::max()) return nullptr;
    auto* out = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    if (!out) return nullptr;
    *out = {static_cast<long*>(std::malloc(sizeof(long) * total)), static_cast<int>(total)};
    const Triangle result{static_cast<Index>(count), out->distances};
    if (total && (!out->distances || !solve(words, result, schedule))) {
        std::free(out->distances);
        std::free(out);
        return nullptr;
    }
    return out;
}

extern "C" distances_result_t* distances(char** words, int count) noexcept {
    return calculate(words, count, [](Words all, std::span<Word> texts, PairDomain work, Size workers, auto launch, Triangle) {
        packs::schedule(all, texts, work, workers, launch);
    });
}
