/**
 * Exact all-pairs byte Levenshtein, using alpaka (electric-sheeple/alpaka 516a0d29b).
 * Link this file to alpaka::alpaka and call alpaka_finalize on its target.
 * The build selects a single backend: serial CPU, OpenMP team or CUDA device.
 *
 * Split the sorted pair triangle at 64 bytes. Short rows share one scan
 * across SIMD packs and warp lanes. Longer patterns use cooperating stages.
 * A position may be a value within a SIMD pack or a thread within a warp.
 * The same map gives each stage its pattern rows, text clock and predecessor.
 * Placement assigns the positions; Schedule sets the pace of Stripe::sweep.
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
};
using Words = std::span<const Word>;
using Wide = std::uint64_t; // A short pattern fits in one block.
constexpr Size bits = std::numeric_limits<Wide>::digits;
constexpr unsigned cpu_width = getArchSimdWidth<Wide>(api::host, deviceKind::cpu);

struct Triangle {
    Index count;
    long* distances;

    ALPAKA_FN_HOST_ACC void put(const Word& a, const Word& b, long distance) const {
        const auto [i, j] = std::minmax(a.index, b.index);
        distances[i * (2 * count - 1 - i) / 2 + j - i - 1] = distance;
    }

    /// The run can keep at most its length in matching occurrences.
    ALPAKA_FN_HOST_ACC void run(const Word& repeated, const Word& other, Length hits) const {
        put(repeated, other, std::max(repeated.length, other.length) - std::min(repeated.length, hits));
    }
};

/// alpaka::Simd has no operator ~. Complement the set of rows in each lane.
template<alpaka::concepts::Simd V>
ALPAKA_FN_HOST_ACC constexpr auto operator~(const V& v) { return v ^ std::numeric_limits<GetValueType_t<V>>::max(); }

template<class Block>
ALPAKA_FN_HOST_ACC constexpr Block low_bits(unsigned rows) {
    return ~Block{} >> (std::numeric_limits<Block>::digits - rows);
}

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

/// A partial block is zero-padded. Zero cannot match a byte of a nonempty C string.
template<unsigned Width>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE auto load(const Byte* data, Size count = Width) {
    Simd<Byte, Width> bytes;
    if (count >= Width) bytes.copyFrom(data, AutoAligned{});
    else {
        std::array<Byte, Width> tail{};
        std::copy_n(data, count, tail.begin());
        bytes.copyFrom(tail.data(), AutoAligned{});
    }
    return bytes;
}

// Restrict mask construction to the byte range used by a tile.
struct Alphabet {
    unsigned lo = 0, hi = 255;
    bool operator()(Byte c) const { return c >= lo && c <= hi; }
};

/// One bit per pattern row. A byte selects a contiguous row of blocks.
/// With little scratch per lane, factor that row into two half-byte lookups.
template<class Block, bool split = false>
struct MatchRows {
    Block* base;
    // A block × owner rectangle per byte. One block holds independent short
    // patterns; a split warp lays its blocks down a single column.
    std::conditional_t<split, Index, Size> blocks, width = 1;

    ALPAKA_FN_HOST_ACC auto pitch() const { return blocks * width; }
    ALPAKA_FN_HOST_ACC Block* at(Length block, Index slot) const { return base + block * width + slot; }
    MatchRows shifted(Size offset) const { return {base + offset, blocks, width}; }

    ALPAKA_FN_HOST_ACC void add(const Byte* pattern, Length n, Index slot, unsigned offset = 0) const {
        constexpr unsigned bits = std::numeric_limits<Block>::digits;
        for (Length i = 0; i < n; ++i) {
            Block* row = at(i / bits, slot);
            const Block bit = Block{1} << ((i + offset) % bits);
            const Byte c = pattern[i];
            if constexpr (split) {
                row[(c % 16) * pitch()] |= bit;
                row[(16 + c / 16) * pitch()] |= bit;
            } else row[c * pitch()] |= bit;
        }
    }

    // Clear by bank, then distribute patterns. With split masks each lane
    // owns one bank throughout. A short row instead shares a single table.
    // Vector comparisons can overwrite whole masks without a clearing pass.
    ALPAKA_FN_ACC ALPAKA_FN_INLINE void build(Acc auto const& acc, Index count, auto pattern, Alphabet used = {}) const {
        constexpr Index step = lanes_of<ALPAKA_TYPEOF(acc)>;
        const Index lane = warp::getLaneIdx(acc);
        const auto [lo, hi] = split ? Alphabet{0, 31} : used;
        const bool flat = !split && blocks == 1;
        const bool compare = !split && step == 1 && cpu_width >= 8 && blocks > 1 && hi - lo < 64;
        // NUL cannot occur in a word. Row zero stores live bits: all ones
        // for one unguarded pattern, or the union of occupied segments.
        const bool guarded = flat && step == 1;
        if (!compare)
            for (auto i = lo * pitch() + lane; i < (hi + 1) * pitch(); i += step)
                base[i] = flat && step > 1 && !i ? ~Block{} : Block{};
        if (guarded) std::fill_n(base, pitch(), Block{});
        if constexpr (!split && step > 1) onAcc::syncBlockThreads(acc);
        for (auto index : distribute(acc, count)) {
            const Index i = index.x();
            const Word& p = pattern(i);
            const Index slot = guarded ? p.slot : i;
            const unsigned offset = guarded ? p.offset : 0;
            if (guarded) base[slot] |= low_bits<Block>(p.length) << offset;
            if (!compare) add(p.data, p.length, slot, offset);
            else for (Size h = 0; h < blocks; ++h) {
                constexpr unsigned bits = std::numeric_limits<Block>::digits;
                const Size pos = std::min<Size>(p.length, h * bits);
                const auto bytes = load<bits>(p.data + pos, p.length - pos);
                for (unsigned c = lo; c <= hi; ++c)
                    at(h, slot)[c * pitch()] = (bytes == static_cast<Byte>(c)).toBits();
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

/// Sum one value per lane. Only lane zero uses the result.
template<class T>
ALPAKA_FN_ACC ALPAKA_FN_INLINE T warp_sum(Acc auto const& acc, T value) {
    for (Index step = lanes_of<ALPAKA_TYPEOF(acc)> / 2; step; step /= 2)
        value += warp::shflDown(acc, whole, value, step);
    return value;
}

/// Split a linear position into a group and an item within it. Nest these
/// on either side of the worker/value boundary; no physical registers are named.
template<Index N>
struct Group {
    static_assert(N > 0);
    ALPAKA_FN_HOST_ACC static constexpr auto item(auto i) { return i % N; }
    ALPAKA_FN_HOST_ACC static constexpr auto group(auto i) { return i / N; }
    ALPAKA_FN_HOST_ACC static constexpr auto at(auto g, auto i) { return g * N + i; }

    // A worker owns V::width() positions: a pack on CPU, one value per warp thread.
    template<class V>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE static V map(Index first, auto f) {
        return V([&](Index i) ALPAKA_LAMBDA_INLINE { return f(group(first + i), item(first + i)); });
    }
};

// Read the same logical pattern order when building masks and storing
// scores. A linear row starts at zero; a circular row wraps at most once.
struct Window {
    Words group;
    Size first = 0;

    ALPAKA_FN_HOST_ACC const Word& operator()(Size offset) const {
        const Size i = first + offset;
        return group[i < group.size() ? i : i - group.size()];
    }

    // Long groups are sorted. A wrapped interval contains both extremes.
    Words bounds(Size count) const {
        return first + count > group.size() ? group : group.subspan(first, count);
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
};

// An optional link between panels. Its presence selects the cyclic shuffle.
struct Seam {
    const Byte* input;
    Byte* output;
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
    // The logical axes must exactly cover the positions held by one worker.
    static_assert(shape.streams * shape.local_stages * owners == V::width() * (packed ? blocks : 1));
    static_assert(shape.streams == 1 || (shape.streams == 2 && stages == 1));
    static_assert(!packed || (shape.blocks == 1 && stages == 1 && owners % V::width() == 0));
    static_assert(stages == 1 ? pace.delay == 0 : pace.delay > 0 && blocks > 0 && pace.bytes == 1);
    static_assert(pace.bytes && pace.unroll);
    static_assert(local || (V::width() == 1 && owners == 1 && pace.delay == 1)); // One padded text per warp.

    std::conditional_t<blocks == 0, std::span<Column<V>>, std::array<Column<V>, blocks>> state;
    std::array<Carry<V>, pace.delay> tail{};

    ALPAKA_FN_HOST_ACC static constexpr Index lag(Index lane) { return Slots::group(lane) * pace.delay; }
    ALPAKA_FN_HOST_ACC static constexpr Index first(Index lane) { return Slots::group(lane) * height; }
    ALPAKA_FN_HOST_ACC static constexpr Length active(Index lane, Length rows) {
        return first(lane) < rows ? std::min(rows - first(lane), Length{height}) : Length{};
    }

    // A second text shifts the circular window by one, but shares guarded slots.
    ALPAKA_FN_HOST_ACC static constexpr Index pattern(Index stream, Index i) { return packed ? i : stream + i; }

    // Connect each owner to its preceding stage. Divide its logical position
    // into the worker supplying the edge and the SIMD element within it.
    // For a SIMD pack the shuffle distance is zero; for a warp the element is zero.
    // Wrap sends the last stage back to lane zero for the next panel.
    template<bool Wrap>
    ALPAKA_FN_ACC ALPAKA_FN_INLINE static Carry<V> forward(Acc auto const& acc, Index lane, Carry<V> across) {
        return across.map([&](V v) ALPAKA_LAMBDA_INLINE {
            return Slots::template map<V>(lane, [&](Index stage, Index owner) ALPAKA_LAMBDA_INLINE {
                // A local pipeline always starts at the top row (+1).
                // All lanes of a warp must participate, even the first.
                if (local && !stage) return Bits{};
                const Index src = Slots::at((stage + stages - 1) % stages, owner);
                const Bits value = v[Local::item(src)];
                if constexpr (Wrap) return warp::shfl(acc, whole, value, Local::group(src));
                return warp::shflUp(acc, whole, value, Local::group(owners));
            });
        }).last();
    }

    // Finish a partial tick with a one-byte sweep over the same state.
    // Only the last block crosses lanes.
    template<class Worker = std::nullptr_t, class Link = std::nullptr_t>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void sweep(Length length, auto table, std::array<const Byte*, 2> text,
                                                  const Worker& acc = {}, Index last = stages - 1, Link seam = {}) {
        constexpr unsigned factor = pace.unroll;
        constexpr bool wrap = !std::is_null_pointer_v<Link>;
        static_assert(!wrap || !local);
        if constexpr (!local) static_assert(shape.workers == lanes_of<Worker>);
        Index lane = 0;
        if constexpr (pace.delay) lane = Local::at(warp::getLaneIdx(acc), 0);
        const Length drain = last * pace.delay;
        const Length skew = local ? drain : lag(lane);
        if constexpr (pace.delay)
            tail.fill({V([&](Index i) ALPAKA_LAMBDA_INLINE { return Bits(lane + i >= owners); }), V{}});
        auto tick = [&](Length t, bool commit) ALPAKA_LAMBDA_INLINE {
            std::array<Carry<V>, pace.bytes> carry{};
            // The queue holds incoming edges. Only a warp can start
            // below the top row; lane zero then reads the previous panel.
            if constexpr (pace.delay) {
                Bits edge = 0;
                if constexpr (wrap)
                    if (!lane && seam.input && t < length) edge = seam.input[t];
                // Select each bit separately: branching on the whole carry
                // slows the unrolled CUDA loop on GB10.
                auto inject = [&](V v, Bits top) ALPAKA_LAMBDA_INLINE {
                    return !local && !lane ? V::fill(top) : v;
                };
                carry[0] = {inject(tail.front().nonpositive, edge & 1), inject(tail.front().negative, edge >> 1)};
            }
            auto block = [&](Size i) ALPAKA_LAMBDA_INLINE {
                // For a horizontal row, load live and match bits from the same
                // slots. A vertical stack instead advances the block address.
                const Index base = packed ? Local::at(i, 0) : lane;
                V live = ~V{};
                if constexpr (packed) live.copyFrom(table.at(0, Slots::item(base)), AutoAligned{});
                for (Size k = 0; k < pace.bytes; ++k) {
                    const V match = Slots::template map<V>(base, [&](Index g, Index owner) ALPAKA_LAMBDA_INLINE {
                        // Staged stripes have one stream. Keep its index constant to avoid a CUDA spill.
                        const Index stage = stages == 1 ? 0 : g, stream = shape.streams == 1 ? 0 : g;
                        const auto j = static_cast<std::ptrdiff_t>(t + k) - stage * pace.delay;
                        if (pace.delay && local && static_cast<Length>(j) >= length) return Bits{}; // Warp input is padded.
                        return table.get(text[stream][j], packed ? 0 : stage * blocks + i, pattern(stream, owner));
                    });
                    const auto across = state[i].edge(match, carry[k], live);
                    if constexpr (pace.delay) {
                        if (i + 1 == blocks) {
                            for (Size j = 1; j < pace.delay; ++j) tail[j - 1] = tail[j];
                            tail.back() = forward<wrap>(acc, lane, across);
                            // The last stage wraps to the first. Only the first worker
                            // touches the seam, always reading ahead of its writes.
                            if constexpr (wrap)
                                if (!lane && seam.output && t >= drain) {
                                    const auto out = tail.back();
                                    seam.output[t - drain] = Byte(out.nonpositive[0] | (out.negative[0] << 1));
                                }
                        }
                    }
                    if (commit) state[i].advance(match, carry[k], across);
                    if constexpr (!packed) carry[k] = across.last();
                }
            };
            if constexpr (blocks)
                alpaka::apply([&](auto... h) ALPAKA_LAMBDA_INLINE { (block(h), ...); }, iotaCVec<Size, blocks>());
            else
                for (Size h = 0; h < state.size(); ++h) block(h);
        };
        // Full groups need no per-lane commit test. Frozen lanes still shuffle through the drain.
        Length t = 0;
        if constexpr (!local && factor > 1) {
            for (; t + factor <= length; t += factor) {
                #pragma unroll
                for (unsigned i = 0; i < factor; ++i) tick(t + i, true);
            }
        }
        #pragma unroll factor
        for (; t < length + drain; t += pace.bytes) tick(t, t < length + skew);
    }

    // A slot names a logical lane or the owner's first stage.
    // Only short patterns can have a bit offset. A warp thread reduces just
    // its local slice, which may be empty; the warp combines the results.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE long score(Index slot, Length rows, unsigned offset = 0) const {
        long sum = 0;
        for (Index stage = 0; stage < shape.local_stages; ++stage) {
            const Index lane = Slots::at(stage, slot);
            const Index i = Local::item(lane);
            const auto* column = state.data() + (packed ? Local::group(slot) : 0);
            Length n = pace.delay ? active(lane, rows) : rows;
            // Keep single-block scores at a constant address (no CUDA stack slot).
            if constexpr (blocks != 1 && !packed)
                for (; n > width; n -= width) sum += (column++)->sum(i, ~Bits{});
            if (n) sum += column->sum(i, low_bits<Bits>(n) << offset);
            // Undo padding using the edges queued at the receiving stage.
            if (stage + 1 < shape.local_stages)
                for (auto y : tail) sum += y.nonpositive[i + owners] + y.negative[i + owners];
        }
        return sum;
    }

    // Invert the mask lookup for every complete result held by this worker.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void finish(Triangle result, Words batch, Window patterns,
                                                   Size count, Index step = 1) const {
        static_assert(local);
        for (Index t = 0; t < shape.streams; ++t) {
            const Word& text = batch[t * step];
            for (Index i = 0; i < count; ++i) {
                const Word& p = patterns(pattern(t, i));
                if (packed && &p <= &text) continue;
                // Keep a singleton slot constant: dynamic addressing spills on CUDA.
                const Index owner = packed ? p.slot : i;
                const Index slot = Slots::at(t, owners == 1 ? 0 : owner);
                result.put(text, p, text.length + score(slot, p.length, packed ? p.offset : 0));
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

// Scheduling and execution agree on which equal-length texts share masks.
ALPAKA_FN_HOST_ACC Size streams(Words words, Size slots, Size lanes, Size stride = 1) {
    return slots <= 2 * lanes && words.size() > stride && words[0].length == words[stride].length ? 2 : 1;
}

// A row reuses the same masks for every earlier text. SIMD slots may
// contain several patterns behind guard rows. A warp broadcasts one
// pattern and distributes the texts across its lanes instead.
template<class V, Size Slots>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void short_row(Triangle result, Words texts, Words patterns, auto table,
                                                  Index lane = 0, Index stride = 1) {
    for (Index i = lane; i < texts.size();) {
        const Size n = streams(texts.subspan(i), Slots, V::width(), stride);
        specialize<1, 2>(n, [&]<Size N>() ALPAKA_LAMBDA_INLINE {
            Stripe<V, Placement{.slots = Slots, .streams = N}, Schedule{.unroll = 2}> stripe;
            const Byte* other = N == 2 ? texts[i + stride].data : nullptr;
            stripe.sweep(texts[i].length, table, {texts[i].data, other});
            stripe.finish(result, texts.subspan(i), {patterns}, patterns.size(), stride);
        });
        i += n * stride;
    }
}

// Count one byte across the threads of a warp and the elements of a pack.
ALPAKA_FN_ACC ALPAKA_FN_INLINE Length occurrences(Acc auto const& acc, Word text, Byte c) {
    constexpr unsigned width = lanes_of<ALPAKA_TYPEOF(acc)> == 1 ? 64 : 1;
    Length hits = 0;
    const auto chunks = text.length / width;
    for (auto i : distribute(acc, chunks)) {
        const auto bytes = load<width>(text.data + i.x() * width);
        hits += alpaka::popcount((bytes == c).toBits());
    }
    if constexpr (width > 1)
        hits += std::count(text.data + chunks * width, text.data + text.length, c);
    return warp_sum(acc, hits);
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
            if (!warp::getLaneIdx(acc)) result.run(run, text, n);
        }
    }
}

namespace packs {
using Bits = Wide;
// Width and tile budgets are heuristics measured on Ryzen 9950X3D, i9-10980XE
// and DGX Spark. Register pressure and microarchitecture matter as well as width.
// On a two-lane CPU, advance two independent registers per pack.
constexpr unsigned lanes = cpu_width == 2 ? 4 : cpu_width;
constexpr unsigned flat_packs = cpu_width == 2 ? 4 : 8;
static_assert(flat_packs * lanes - 1 <= std::numeric_limits<Byte>::max());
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
    Size slots, height; // A slot holds one long pattern or several guarded shorts.

    static Alphabet alphabet(Window words, Size count) {
        Byte lo = 255, hi = 0;
        for (Size i = 0; i < count; ++i)
            for (Byte c : words(i).bytes()) {
                lo = std::min(lo, c);
                hi = std::max(hi, c);
            }
        return {lo, hi};
    }

    Masks masks(Acc auto const& acc, Size rows, Size width, Words* cache = nullptr) const {
        // For adjacent circular tiles, remember which group occupies this
        // worker's scratch. A shorter prefix can reuse the same row stride.
        const Words group = patterns.group;
        const bool keep = cpu_width == 2 && cache && staged(height)
                          && blocks(group.front().length) == rows && group.size() >= lanes && group.size() <= 4 * lanes;
        const bool hit = keep && cache->data() == group.data() && cache->size() >= group.size();
        if (cache && !hit) *cache = keep ? group : Words{};
        if (keep) width = cache->size() + lanes - 1; // Repeat the first lanes after the wrap.
        auto& table = persistent(256 * rows * width, [](Size n) { return std::vector<Bits>(n); });
        const Masks layout{table.data(), rows, width};
        const Masks window = layout.shifted(keep ? patterns.first : 0);
        if (hit) return window;

        // A retained group must cover every possible text byte, not just this tile.
        const Alphabet used = keep ? Alphabet{1, 255} : alphabet({texts}, texts.size());
        const Size count = keep ? width : height == 1 ? group.size() : slots;
        layout.build(acc, count, keep ? Window{group} : patterns, used);
        return window;
    }

    void scan(Acc auto const& acc, Triangle result, Words* cache) const {
        if (!height) return count_runs(acc, result, patterns.group, texts);
        if (height == 1)
            return specialize<1, flat_packs>(divCeil(slots, Size{lanes}), [&]<Size N> {
                short_row<Pack, N * lanes>(result, texts, patterns.group, masks(acc, 1, N * lanes, cache));
            });
        if constexpr (cpu_width >= 4 && lanes % 2 == 0)
            if (staged(height) && slots <= lanes / 2) {
                // Two equal-length texts share all but one mask column.
                const Word& text = texts.front();
                if (texts.size() == 2) {
                    const Tile both{texts, patterns, slots + 1, height};
                    return columns<1, true>(text, both.masks(acc, height, lanes / 2 + 1), result);
                }
                // Neighboring heights share one two-stage stripe, rounded up.
                // Grouping at most four heights ensures the first stage is full.
                return specialize<half(first_tall), half(max_height)>(half(height), [&]<Size Rows> {
                    Stripe<Pack, Placement{.blocks = Rows, .local_stages = 2}, Schedule{.delay = 2}> wave;
                    wave.sweep(text.length, masks(acc, wave.stages * wave.blocks, wave.owners), {text.data}, acc);
                    wave.finish(result, texts, patterns, slots);
                });
            }
        const Masks table = masks(acc, height, lanes, cache);
        // For disjoint alphabets substitution plus length change is optimal.
        const bool test = cpu_width == 2 && staged(height) && texts.size() > 1;
        const Alphabet used = test ? alphabet(patterns, slots) : Alphabet{};
        for (const Word& text : texts)
            if (test && std::ranges::none_of(text.bytes(), used)) {
                for (Index i = 0; i < slots; ++i) {
                    const Word& p = patterns(i);
                    result.put(text, p, std::max(p.length, text.length));
                }
            } else if (cpu_width <= 2 && height >= first_triple && height < first_tall)
                columns<3>(text, table, result);
            else columns<(cpu_width > 2 ? 1 : 2)>(text, table, result);
    }

    // A fixed section owns its columns for the duration of the sweep.
    // The fallback walks an arbitrary number of borrowed columns in place.
    template<Size Rows, Size Steps, bool Dual>
    static void section(std::span<State> out, Masks table, Size n, const Byte* text, const Byte* other) {
        Columns<Rows, Dual, Steps> stripe;
        if constexpr (Rows) std::copy_n(out.data(), Rows, stripe.state.begin());
        else stripe.state = out;
        stripe.sweep(n, table, {text, other});
        if constexpr (Rows) std::copy_n(stripe.state.begin(), Rows, out.data());
    }

    template<Size Steps, bool Dual = false>
    void columns(const Word& text, Masks table, Triangle result) const {
        static thread_local std::vector<State> state;
        state.assign(height, State{});
        // Narrow workers overlap two bytes, or three on unpruned four- and five-block tiles.
        // Entry zero borrows the full column for a one-byte sweep. Do not
        // instantiate three-byte kernels for shorter, unreachable heights.
        static constexpr auto by_height = []<Size... I>(CVec<Size, I...>) {
            return std::array{&section<Steps == 3 && I < first_triple ? 0 : I, Steps, Dual>...};
        }(iotaCVec<Size, Steps == 3 ? first_tall : max_height + 1>());
        const bool prune = Dual || (cpu_width <= 2 && staged(height));
        const Size n = text.length;
        const Words bounds = patterns.bounds(slots);
        const Size shortest = bounds.back().length, longest = bounds.front().length;
        // A pattern of length m starts with a cost cap of max(m,n). Lower
        // every lane's cap by the same amount, preserving the initial spread.
        const Size base = std::max(n, shortest);
        const Size spread = std::max(n, longest) - base;
        std::array<Size, lanes> saved{};
        Size begin = 0, end = prune ? 0 : height, cap = base;
        const Size interval = prune ? (Dual ? 48 : 20) : n;
        for (Size j = 0; j < n;) {
            const bool tail = height > max_height || n - j < Steps;
            const Size length = tail ? n - j : std::min(n - j, interval) / Steps * Steps;
            if (tail) begin = end = 0; // Entry zero borrows the entire column, including retired rows.
            else if (prune) {
                auto edge = saved;
                // S(i,j) = i+j-distance(i,j). Completing through row i costs at
                // most max(m+j, n+i) - S. Only narrow scans pay for a diagonal probe.
                const Size probe = Dual ? 0 : std::min(shortest / bits, (base - n + j + bits / 2) / bits);
                for (Size h = begin; h < end; ++h) {
                    for (Size i = 0; i < lanes; ++i)
                        edge[i] += bits - state[h].sum(i, ~Bits{});
                    if (h + 1 == probe)
                        cap = std::min(cap, std::max(base + j, n + probe * bits) - std::ranges::min(edge));
                    // A completion costs at least max(m-n+2j, n-m+2i) - S.
                    if (h == begin && h + 1 < height && 2 * j > n + cap - shortest + std::ranges::max(edge)) {
                        saved = edge;
                        ++begin;
                    } else if (end == height && h + 1 >= probe) break;
                }
                // During the next interval S can increase by at most two per byte.
                const Size bottom = longest + spread + cap - n + std::ranges::max(edge);
                end = std::clamp(blocks(length + bottom / 2), end, height);
            }
            by_height[end - begin](std::span{state}.subspan(begin), table.shifted(begin * table.width),
                                   length, text.data + j, Dual ? texts[1].data + j : nullptr);
            j += length;
        }
        Columns<0, Dual>{state}.finish(result, Dual ? texts : Words{&text, 1}, patterns, slots);
    }
};

struct Jobs {
    std::span<const Tile> tiles;
    Size* next;

    void operator()(Acc auto const& acc, Triangle result) const {
        Words cache;
        const bool reuse = cpu_width == 2 && acc[layer::block].count().x() <= 2;
        for (Size i = acc[layer::block].idx().x(); i < tiles.size(); i = onAcc::atomicAdd(acc, next, Size{1}))
            tiles[i].scan(acc, result, reuse ? &cache : nullptr);
    }
};

void schedule(Words words, Words texts, std::span<Word> shorts, Size concurrency, auto launch) {
    // With one worker there is no reason to split a pack's texts across tiles.
    // With many workers, cap the bytes per tile to keep the longest jobs short.
    // With more than ten workers the Spark also uses the slower Cortex-A725s.
    const bool mixed = cpu_width == 2 && concurrency > 10;
    const Size rectangle_budget = concurrency == 1 ? ~Size{} : concurrency <= 8 ? 640 : mixed ? 256 : 384;

    std::vector<Tile> tiles;
    tiles.reserve(2 * words.size());
    // Split one axis of a tile. For runs, give wide workers separate result
    // rows; otherwise reuse one histogram per text. All other tiles have a
    // byte budget, with zero meaning one text for a partial rectangle.
    auto enqueue = [&](Tile tile, Size budget = 0) {
        const bool by_run = !tile.height && cpu_width >= 8 && concurrency > 1;
        Words& axis = by_run ? tile.patterns.group : tile.texts;
        for (Words batch = axis; !batch.empty();) {
            Size n = 1, bytes = batch.front().length;
            if (!tile.height) n = std::min<Size>(batch.size(), by_run ? 3 : 4);
            else while (n < batch.size() && bytes + batch[n].length <= budget) bytes += batch[n++].length;
            if (tile.height == 1 && n == 1) n = streams(batch, tile.slots, lanes);
            axis = batch.first(n);
            tiles.push_back(tile);
            batch = batch.subspan(n);
        }
    };

    // Cap each diagonal group at 2*lanes+1: at most one circular pack
    // per text. Keep earlier height groups separate so one outlier
    // cannot set the mask height for a pack of short patterns.
    std::vector<Words> groups;
    for (Words remaining = texts.first(texts.size() - shorts.size()); !remaining.empty();) {
        const Size height = blocks(remaining.front().length);
        const Size lower = height < first_tall ? 2 : std::max(first_tall, height - 3);
        Size n = 1;
        while (n < remaining.size() && n < 2 * lanes + 1 && blocks(remaining[n].length) >= lower) ++n;
        const Words group = remaining.first(n);
        remaining = remaining.subspan(n);
        // Fill complete packs with longer patterns. Turn the ragged
        // strip around so the shorter group supplies patterns instead.
        for (Words longer : groups) {
            const Size full = longer.size() / lanes * lanes;
            for (Size k = 0; k < full; k += lanes)
                enqueue({group, {longer.first(full), k}, lanes, blocks(longer[k].length)}, rectangle_budget);
            for (Size k = 0; k < n; k += lanes) {
                const Size count = std::min<Size>(lanes, n - k);
                enqueue({longer.subspan(full), {group, k}, count, blocks(group[k].length)},
                        count == lanes ? rectangle_budget : 0);
            }
        }
        groups.push_back(group);
        // For an odd group each owner has the same number of pairs. Two adjacent
        // half packs can advance together if all columns have the same height and length.
        const bool pair = cpu_width >= 8 && n % 2 != 0 && n <= lanes + 1 && staged(height)
                          && group.front().length == group.back().length;
        const Size step = pair ? 2 : 1;
        // In even groups only the first half owns the opposite partner.
        for (Size rank = 0; rank < n; rank += step) {
            const Size count = (n - (rank >= n / 2)) / 2;
            const Size first = rank + 1 == n ? 0 : rank + 1;
            if (!count) continue;
            const Window patterns{group, first};
            const Size rows = blocks(patterns.bounds(count).front().length);
            tiles.push_back({group.subspan(rank, std::min(step, n - rank)), patterns, count, rows});
        }
    }

    // Place each short pattern in the first slot with enough free rows, longest first.
    // Two guard bits stop addition carries and reset both horizontal differences.
    while (!shorts.empty()) {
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
        const Words patterns{shorts.data(), split};
        shorts = shorts.subspan(patterns.size());
        // More independent columns per text mean fewer bytes per tile.
        const Size limit = cpu_width == 2 ? (mixed ? 160 : 384) : used > 2 * lanes ? 640 : 1024;
        enqueue({Words{texts.data(), split - 1}, {patterns}, used, 1}, concurrency == 1 ? ~Size{} : limit);
    }
    const Words runs = words.first(words.size() - texts.size());
    if (!runs.empty()) enqueue({words, {runs}, 0, 0});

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
    Index longest, prefix;

    ALPAKA_FN_ACC void operator()(Acc auto const& acc, Triangle result) const {
        const Index rank = acc[layer::block].idx().x();
        constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>, panel = lanes * width;
        const Index lane = warp::getLaneIdx(acc);
        Index a, b;
        const Index cut = pairs(prefix);
        if (rank < cut) {
            // The triangle column b starts at pairs(b). The float estimate
            // is b or b+1 for b <= 65535, so one integer check suffices.
            b = static_cast<Index>(alpaka::math::sqrt(2.0f * rank)) + 1;
            if (pairs(b) > rank) --b;
            a = rank - pairs(b);
        } else {
            // Each short pattern gets one warp per long word, then one
            // more warp for all earlier short words. No pair table to upload.
            const Index r = rank - cut;
            a = r % (prefix + 1);
            b = prefix + r / (prefix + 1);
            if (a == prefix) {
                auto masks = onAcc::declareSharedMdArray<Wide, uniqueId()>(acc, CVec<Index, 256>{});
                const MatchRows<Wide> table{&masks[0], 1};
                table.build(acc, 1, [&](Index) { return words[b]; });
                return short_row<Simd<Wide, 1>, 1>(result, {words + prefix, b - prefix}, {words + b, 1}, table,
                                                   lane, lanes);
            }
        }
        const bool keep = words[a].length <= panel;
        const Word pattern = words[keep ? a : b], text = words[keep ? b : a];
        if (pattern.uniform || text.uniform)
            return count_runs(acc, result, std::array{text.uniform ? text : pattern},
                              std::array{text.uniform ? pattern : text});

        // Each lane reads and writes its own bank. Only lane zero accesses
        // the carry buffer, so panel changes need no shared-memory handoff.
        auto masks = onAcc::declareSharedMdArray<Bits, uniqueId()>(acc, CVec<Index, lanes * 32>{});
        const MatchRows<Bits, true> table{&masks[0], lanes};
        long score = text.length;
        for (Index start = 0; start < pattern.length; start += panel) {
            Stripe<Simd<Bits, 1>, Placement{.workers = lanes}, Schedule{.delay = 1, .unroll = 32}> wave;
            const Index rows = pattern.length - start;
            table.build(acc, lanes, [&](Index i) {
                const Index first = start + std::min(wave.first(i), rows);
                return Word{pattern.data + first, wave.active(i, rows), 0, false};
            });
            const Index last = std::min((rows - 1) / wave.height, Index{lanes - 1});
            // Keep the common single-panel loop free of boundary loads and stores.
            if (pattern.length <= panel) wave.sweep(text.length, table, {text.data}, acc, last);
            else {
                Byte* buffer = boundaries + Size{rank} * longest;
                wave.sweep(text.length, table, {text.data}, acc, last,
                           Seam{.input = start ? buffer : nullptr, .output = rows > panel ? buffer : nullptr});
            }
            score += warp_sum(acc, static_cast<int>(wave.score(lane, rows)));
        }
        if (!lane) result.put(pattern, text, score);
    }
};

void schedule(auto& queue, std::span<Word> words, Index shorts, Index lanes, long* output, auto launch) {
    static_assert(sizeof(Word) == 16 || host);
    const Size table = words.size_bytes(), count = pairs(words.size());
    Size bytes = table + lanes, tall = 0;
    for (const Word& word : words) {
        bytes += Size{lanes} + word.length;
        tall += word.length > lanes * width;
    }
    // Tall pairs still occupy the first pairs(tall) ranks.
    const Index longest = words.front().length;
    const Index prefix = words.size() - shorts;
    const Index blocks = pairs(prefix) + shorts * (prefix + 1);
    // Append panel scratch on the device. Only the input prefix is transferred.
    const Size storage = bytes + pairs(tall) * longest;
    auto& packed = persistent(bytes, [&](Size n) { return onHost::allocMapped<Byte>(queue, n); });
    auto& copy = persistent(storage, [&](Size n) { return onHost::alloc<Byte>(queue.getDevice(), n); });
    auto& scores = persistent(count, [&](Size n) { return onHost::allocMapped<long>(queue, n); });

    // Rebase the disposable sorted records in place. Neighboring texts share a warp of padding.
    Byte* pos = std::fill_n(packed.data() + table, lanes, Byte{});
    for (Word& word : words) {
        Byte* end = std::copy_n(word.data, word.length, pos);
        word.data = copy.data() + (pos - packed.data());
        pos = std::fill_n(end, lanes, Byte{});
    }
    std::memcpy(packed.data(), words.data(), table);
    onHost::memcpy(queue, copy, packed, bytes);
    const Jobs jobs{reinterpret_cast<const Word*>(copy.data()), copy.data() + bytes, longest, prefix};
    launch(blocks, jobs, scores.data());
    onHost::wait(queue);
    std::copy_n(scores.data(), count, output);
}
} // namespace warps

template<bool cpu = host>
bool solve(char** input, Triangle result) {
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue(std::conditional_t<cpu, queueKind::Blocking, queueKind::NonBlocking>{});
    static const Index lanes = device.getDeviceProperties().warpSize;
    std::vector<Word> words;
    words.reserve(result.count);
    for (Index i = 0; i < result.count; ++i) {
        const auto* p = reinterpret_cast<const Byte*>(input[i]);
        const Size n = std::strlen(input[i]);
        // A device index must also hold the final panel and the drain ticks.
        if constexpr (!cpu)
            if (n > std::numeric_limits<Index>::max() - lanes * warps::width) return false;
        const bool uniform = n < 2 || std::memcmp(p, p + 1, n - 1) == 0;
        words.push_back({p, static_cast<Length>(n), static_cast<std::uint16_t>(i), uniform});
    }
    // CPU tiles settle the runs separately. On the GPU, keep the longest
    // pairs first and let short rows handle even runs and empty patterns.
    // Split T(n) into T(long), long × short and T(short).
    std::span<Word> ranked{words};
    if constexpr (cpu) ranked = std::ranges::partition(ranked, [](const Word& w) { return w.uniform; });
    std::ranges::sort(ranked, std::greater{}, &Word::length);
    const auto first = std::ranges::partition_point(ranked, [](const Word& w) { return w.length > bits; });
    std::span<Word> shorts{first, ranked.end()};
    // A block is exactly one warp (one thread on the CPU).
    auto launch = [&](auto blocks, auto jobs, long* mapped = nullptr) {
        const Triangle target{result.count, mapped ? mapped : result.distances};
        queue.enqueue(onHost::ThreadSpec{Vec{blocks}, Vec{static_cast<decltype(blocks)>(lanes)}, executor},
                      KernelBundle{jobs, target});
    };
    if constexpr (cpu) packs::schedule(words, ranked, shorts, device.getConcurrency(executor), launch);
    else warps::schedule(queue, words, shorts.size(), lanes, result.distances, launch);
    return true;
}
} // namespace

// The caller frees the distance array first, then the result.
struct distances_result_t {
    long* distances;
    int count;
};

extern "C" distances_result_t* distances(char** words, int count) noexcept {
    const Size total = pairs(count);
    if (count < 0 || total > std::numeric_limits<int>::max()) return nullptr;
    auto* out = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    if (!out) return nullptr;
    *out = {static_cast<long*>(std::malloc(sizeof(long) * total)), static_cast<int>(total)};
    if (total && (!out->distances || !solve(words, {static_cast<Index>(count), out->distances}))) {
        std::free(out->distances);
        std::free(out);
        return nullptr;
    }
    return out;
}
