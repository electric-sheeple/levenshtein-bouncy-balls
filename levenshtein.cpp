/**
 * Exact all-pairs byte Levenshtein, using alpaka (electric-sheeple/alpaka 516a0d29b).
 * Link this file to alpaka::alpaka and call alpaka_finalize on its target.
 * The build selects a single backend: serial CPU, OpenMP team or CUDA device.
 *
 * Split a group into independent owners and cooperating stages.
 * A position may be a value within a SIMD pack or a thread within a warp.
 * The same map gives each stage its pattern rows, text clock and predecessor.
 * Stripe::sweep advances the local blocks. A worker and a team run the same tiles.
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
constexpr Size pairs(Size count) { return count * (count - 1) / 2; }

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
    Byte slot = 0; // Flattened (pack, lane) for a short-pattern segment.

    std::span<const Byte> bytes() const { return {data, length}; }
};
using Words = std::span<const Word>;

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

/// One bit per pattern row. A byte selects a contiguous row of blocks.
/// With little scratch per lane, factor that row into two half-byte lookups.
template<class Block, bool split = false>
struct MatchRows {
    Block* base;
    // Strides between bytes and between blocks. Adjacent owners are contiguous.
    std::conditional_t<split, Index, Size> pitch, width = 1;

    ALPAKA_FN_HOST_ACC Block* at(Length block, Index slot) const { return base + block * width + slot; }
    MatchRows shifted(Size offset) const { return {base + offset, pitch, width}; }

    ALPAKA_FN_HOST_ACC void add(const Byte* pattern, Length n, Index slot, unsigned offset = 0) const {
        constexpr unsigned bits = std::numeric_limits<Block>::digits;
        for (Length i = 0; i < n; ++i) {
            Block* row = at(i / bits, slot);
            const Block bit = Block{1} << ((i + offset) % bits);
            const Byte c = pattern[i];
            if constexpr (split) {
                row[(c % 16) * pitch] |= bit;
                row[(16 + c / 16) * pitch] |= bit;
            } else row[c * pitch] |= bit;
        }
    }

    ALPAKA_FN_HOST_ACC Block get(Byte c, Length block, Index slot) const {
        const Block* p = at(block, slot);
        if constexpr (split) return p[(c % 16) * pitch] & p[(16 + c / 16) * pitch];
        else return p[c * pitch];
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

/// Reduce the last column owned by one lane. Its local interval may be a
/// sub-block, several blocks, or empty (a lane past the end of a panel).
/// Only patterns contained in a single block can have a nonzero offset.
template<class V>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE long delta(const Column<V>* state, Length rows, Size lane = 0,
                                                unsigned offset = 0) {
    using Block = GetValueType_t<V>;
    constexpr unsigned width = std::numeric_limits<Block>::digits;
    if (!rows) return 0;
    long sum = 0;
    for (; rows > width; rows -= width)
        sum += (state++)->sum(lane, ~Block{});
    return sum + state->sum(lane, low_bits<Block>(rows) << offset);
}

namespace warp = alpaka::onAcc::warp;
constexpr auto whole = warp::participation::wholeWarp;
template<Acc T_Acc>
constexpr Index lanes_of = T_Acc::getWarpSize();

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

/// A rectangular stripe of Rows local blocks. Each stage of an owner
/// sees the same text byte Delay ticks later. A single stage needs no history.
template<class V, Size Rows, Index Owners = V::width(), Index Stages = 1, Index Delay = 0>
struct Stripe {
    using Lanes = Group<Owners>;
    using Bits = GetValueType_t<V>;
    static constexpr Index stride = Owners; // Distance to the same owner in the next stage.
    static constexpr bool local = V::width() >= Owners * Stages; // All stages fit in one worker.
    static constexpr Index height = Rows * std::numeric_limits<Bits>::digits;
    static_assert(Stages > 0 && (Stages == 1 ? Delay == 0 : Delay > 0 && Rows > 0));
    static_assert(!local || V::width() == Owners * Stages || (!Delay && V::width() == 2 * Owners));
    static_assert(local || (V::width() == 1 && Owners == 1 && Delay == 1)); // One padded text per warp.

    // Rows == 0 borrows a runtime view for tall patterns and incomplete final steps.
    std::conditional_t<Rows == 0, std::span<Column<V>>, std::array<Column<V>, Rows>> state;
    std::array<Carry<V>, Delay> tail{};

    ALPAKA_FN_HOST_ACC static constexpr Index lag(Index lane) { return Lanes::group(lane) * Delay; }
    ALPAKA_FN_HOST_ACC static constexpr Index first(Index lane) { return Lanes::group(lane) * height; }
    ALPAKA_FN_HOST_ACC static constexpr Length active(Index lane, Length rows) {
        return first(lane) < rows ? std::min(rows - first(lane), Length{height}) : Length{};
    }

    // A second text either overlaps the first window by all but one
    // pattern (dual scan), or reuses the same guarded packs (short scan).
    struct Source {
        const Byte* text;
        const Byte* other = nullptr;
        const V* live = nullptr;

        // A group either advances the pattern by one stage, or shifts the
        // window by one owner for the second text. Short packs use h for both
        // text and block. The mask address is always (byte, block, owner).
        template<Size Packs>
        ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE V read(auto table, Index lane, Length t, Length length, Size h) const {
            return Lanes::template map<V>(lane, [&](Index g, Index i) ALPAKA_LAMBDA_INLINE {
                const Index stage = Delay ? g : 0, shift = Delay ? 0 : g;
                const auto j = static_cast<std::ptrdiff_t>(t) - stage * Delay;
                if (Delay && local && static_cast<Length>(j) >= length) return Bits{}; // Warp input is padded.
                Size stream = shift, block = stage * Rows + h;
                if constexpr (Packs) {
                    stream = Group<Packs>::group(h);
                    block = Group<Packs>::item(h);
                }
                return table.get((stream ? other : text)[j], block, i + shift);
            });
        }
    };

    // A tick advances Steps adjacent bytes. Finish a partial step with a
    // one-byte sweep over the same state. Only the last block crosses lanes.
    template<Size Steps = 1, unsigned Unroll = 1, Size Packs = 0,
             class Receive = std::nullptr_t, class Send = std::nullptr_t>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void sweep(Length length, auto table, Source source, Index lane = 0,
                                                  Index last = Stages - 1, Receive receive = {}, Send send = {}) {
        static_assert(Steps && Unroll && (!Delay || Steps == 1));
        const Length drain = last * Delay;
        const Length skew = local ? drain : lag(lane);
        if constexpr (Delay) tail.fill(Carry<V>{~V{}, V{}}.last());
        auto tick = [&](Length t, bool commit) ALPAKA_LAMBDA_INLINE {
            std::array<Carry<V>, Steps> carry{};
            if constexpr (!local) carry[0] = receive(t, tail.front());
            else if constexpr (Delay) {
                carry[0] = tail.front().map([](V v) ALPAKA_LAMBDA_INLINE {
                    return V([&](Index i) ALPAKA_LAMBDA_INLINE { return i < stride ? Bits{} : Bits(v[i - stride]); });
                });
            }
            auto block = [&](Size i) ALPAKA_LAMBDA_INLINE {
                for (Size k = 0; k < Steps; ++k) {
                    const V match = source.template read<Packs>(table, lane, t + k, length, i);
                    V live = ~V{};
                    if constexpr (Packs) {
                        live = source.live[i % Packs];
                        carry[k] = {}; // Independent pack: no carry from the previous block.
                    }
                    const auto across = state[i].edge(match, carry[k], live);
                    if constexpr (Delay) {
                        if (i + 1 == Rows) {
                            for (Size j = 1; j < Delay; ++j) tail[j - 1] = tail[j];
                            if constexpr (local) tail.back() = across.last();
                            else tail.back() = send(t, across).last();
                        }
                    }
                    if (commit) state[i].advance(match, carry[k], across);
                    carry[k] = across.last();
                }
            };
            if constexpr (Rows)
                alpaka::apply([&](auto... h) ALPAKA_LAMBDA_INLINE { (block(h), ...); }, iotaCVec<Size, Rows>());
            else
                for (Size h = 0; h < state.size(); ++h) block(h);
        };
        // Full groups need no per-lane commit test. Frozen lanes still shuffle through the drain.
        Length t = 0;
        if constexpr (!local && Unroll > 1) {
            for (; t + Unroll <= length; t += Unroll) {
                #pragma unroll
                for (unsigned i = 0; i < Unroll; ++i) tick(t + i, true);
            }
        }
        #pragma unroll Unroll
        for (; t < length + drain; t += Steps) tick(t, t < length + skew);
    }

    // Reduce one owner's stages within a worker. A warp thread holds only
    // one stage, at local index zero. Reduce across threads next.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE long score(Index lane, Length rows) const {
        long sum = 0;
        for (Index j = 0; j < V::width(); j += Owners) {
            const Index i = (lane + j) % V::width();
            sum += delta(state.data(), active(lane + j, rows), i);
            // Undo pad columns only across seams within this worker.
            if (j + Owners < V::width())
                for (auto y : tail) sum += y.nonpositive[i] + y.negative[i];
        }
        return sum;
    }
};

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

/// When one word is a run, divide the other word into chunks, first across
/// threads, then across bytes of a SIMD register. A one-thread warp needs no shuffle.
/// Pass the selected words by value: references made nvcc spill both records on Ada and Turing.
ALPAKA_FN_ACC ALPAKA_FN_INLINE void count_run(Acc auto const& acc, Triangle result, Word run, Word text) {
    constexpr unsigned width = lanes_of<ALPAKA_TYPEOF(acc)> == 1 ? 64 : 1;
    const Byte c = run.data[0];
    Length hits = 0;
    const auto chunks = text.length / width;
    for (auto i : onAcc::makeIdxMap(acc, onAcc::worker::threadsInBlock, IdxRange{chunks})) {
        const auto bytes = load<width>(text.data + i.x() * width);
        hits += alpaka::popcount((bytes == c).toBits());
    }
    // A warp thread takes one byte. Only a wider vector can leave a suffix.
    if constexpr (width > 1)
        hits += std::count(text.data + chunks * width, text.data + text.length, c);
    hits = warp_sum(acc, hits);
    if (!warp::getLaneIdx(acc)) result.run(run, text, hits);
}

namespace packs {
using Bits = std::uint64_t;
constexpr unsigned native = getArchSimdWidth<Bits>(api::host, deviceKind::cpu);
// Width and tile budgets are heuristics measured on Ryzen 9950X3D, i9-10980XE
// and DGX Spark. Register pressure and microarchitecture matter as well as width.
// On a two-lane CPU, advance two independent registers per pack.
constexpr unsigned lanes = native == 2 ? 4 : native;
constexpr unsigned flat_packs = native == 2 ? 4 : 8;
static_assert(flat_packs * lanes - 1 <= std::numeric_limits<Byte>::max());
constexpr Size bits = std::numeric_limits<Bits>::digits;
constexpr Size first_tall = 6, max_height = 16;
constexpr Size blocks(Size length) { return divCeil(length, bits); }
using Pack = Simd<Bits, lanes>;
using State = Column<Pack>;
using Masks = MatchRows<Bits>;
using Slot = Group<lanes>;
template<bool Dual>
using Streams = Group<Dual ? lanes / 2 : lanes>;

[[maybe_unused]] bool pairable(Words words) {
    return words.size() > 1 && words[0].length == words[1].length;
}

/// Patterns in a tile are a circular range of a group. A row holds the masks for one byte,
/// in block order, with the same block of all the patterns contiguous.
struct Tile {
    Words texts, group;
    Size first, count, height;

    const Word& pattern(Size lane) const {
        const Size i = first + lane;
        return group[i < group.size() ? i : i - group.size()];
    }

    enum class Side { patterns, texts };
    auto alphabet(Side side) const {
        const bool patterns = side == Side::patterns;
        Byte lo = 255, hi = 0;
        for (Size i = 0; i < (patterns ? count : texts.size()); ++i)
            for (Byte c : (patterns ? pattern(i) : texts[i]).bytes()) {
                lo = std::min(lo, c);
                hi = std::max(hi, c);
            }
        return std::pair{lo, hi};
    }

    Masks masks(Size rows, Size width, Words* cache = nullptr) const {
        // For adjacent circular tiles, remember which group occupies this
        // worker's scratch. A shorter prefix can reuse the same row stride.
        const bool keep = native == 2 && cache && height >= first_tall && height <= max_height
                          && blocks(group.front().length) == rows && group.size() >= lanes && group.size() <= 4 * lanes;
        const bool hit = keep && cache->data() == group.data() && cache->size() >= group.size();
        if (cache && !hit) *cache = keep ? group : Words{};
        if (keep) width = cache->size() + lanes - 1; // Repeat the first lanes after the wrap.
        const Size pitch = rows * width;
        auto& table = persistent(256 * pitch, [](Size n) { return std::vector<Bits>(n); });
        const Masks layout{table.data(), pitch, width};
        const Masks window = layout.shifted(keep ? first : 0);
        if (hit) return window;

        // A retained group must cover every possible text byte, not just this tile.
        const Tile source = keep ? Tile{{}, group, 0, width, rows} : *this;
        auto [lo, hi] = keep ? std::pair<Byte, Byte>{1, 255} : alphabet(Side::texts);
        const bool compare = native >= 8 && height > 1 && hi - lo < 64;
        // Direct comparisons overwrite every requested mask in a compact range.
        // For wider alphabets clear in bulk, then compare only the intersection.
        if (!compare || hi - lo >= 32)
            std::fill_n(table.data() + lo * pitch, (hi - lo + 1) * pitch, Bits{});
        if (compare && hi - lo >= 32) {
            const auto [low, high] = alphabet(Side::patterns);
            lo = std::max(lo, low);
            hi = std::min(hi, high);
        }
        for (Size i = 0; i < (height == 1 ? group.size() : source.count); ++i) {
            const Word& p = source.pattern(i);
            if (!compare) {
                layout.add(p.data, p.length, height == 1 ? p.slot : i, p.offset);
                continue;
            }
            auto remaining = p.bytes();
            for (Size h = 0; h < rows; ++h) {
                const auto bytes = load<bits>(remaining.data(), remaining.size());
                remaining = remaining.subspan(std::min(remaining.size(), bits));
                for (unsigned c = lo; c <= hi; ++c)
                    layout.at(h, i)[c * pitch] = (bytes == static_cast<Byte>(c)).toBits();
            }
        }
        return window;
    }

    /// Two blank bits separate adjacent patterns. Clearing up in the first stops an
    /// addition carry. The second then sends zero horizontal bits into the next pattern.
    template<unsigned Packs>
    void flat(Triangle result, Words* cache) const {
        if constexpr (Packs > 1)
            if (count <= (Packs - 1) * lanes) return flat<Packs - 1>(result, cache);
        // Flatten (text, pack) for the sweep and (pack, lane) for the masks.
        // Each pack is a row of blocks, with no carry from the previous pack.
        using Batch = Group<Packs>;
        const Masks table = masks(Packs, lanes, cache);
        std::array<Pack, Packs> live{};
        for (const Word& p : group)
            live[Slot::group(p.slot)][Slot::item(p.slot)] |= low_bits<Bits>(p.length) << p.offset;
        // A small number of packs leaves the next byte waiting on the preceding
        // column. Interleave a second text of the same length when there is one.
        auto scan = [&]<Size N>(std::span<const Word, N> batch) ALPAKA_LAMBDA_INLINE {
            Stripe<Pack, N * Packs> stripe;
            stripe.template sweep<1, 1, Packs>(batch[0].length, table,
                                               {batch[0].data, N == 2 ? batch[1].data : nullptr, live.data()});
            for (Size t = 0; t < N; ++t)
                for (const Word& p : group)
                    if (&p > &batch[t]) {
                        const auto* column = &stripe.state[Batch::at(t, Slot::group(p.slot))];
                        const long change = delta(column, p.length, Slot::item(p.slot), p.offset);
                        result.put(batch[t], p, batch[t].length + change);
                    }
        };
        for (Words batch = texts; !batch.empty();) {
            const bool pair = Packs <= 2 && pairable(batch);
            if (pair) scan(batch.first<2>());
            else scan(batch.first<1>());
            batch = batch.subspan(pair ? 2 : 1);
        }
    }

    /// H = 0 selects a runtime loop; H = 1 packs independent short patterns.
    template<Size H>
    void scan(Triangle result, Words* cache) const {
        if constexpr (H == 1) return flat<flat_packs>(result, cache);
        if constexpr (native >= 4 && lanes % 2 == 0 && H >= first_tall) {
            if (count <= lanes / 2) {
                // Two equal-length texts share all but one mask column.
                if (native >= 8 && texts.size() == 2) {
                    const Tile both{texts, group, first, count + 1, height};
                    return columns<1, true>(texts.front(), both.masks(height, lanes / 2 + 1), result);
                }
                // Split a pattern across SIMD halves. In a group of at most
                // four consecutive heights >= 6 the first stage is always full.
                constexpr Size rows = (H + 1) / 2;
                Stripe<Pack, rows, lanes / 2, 2, 2> wave;
                const Word& text = texts.front();
                wave.sweep(text.length, masks(2 * rows, lanes / 2), {text.data});
                return finish(result, text, [&](Index i, Size n) { return wave.score(i, n); });
            }
        }
        const Masks table = masks(height, lanes, cache);
        // Narrow workers overlap two columns, or three for an unpruned four- or five-block scan.
        constexpr Size steps = native > 2 ? 1 : (H >= 4 && H < first_tall ? 3 : 2);
        // For disjoint alphabets substitution plus length change is optimal.
        const bool test = native == 2 && H >= first_tall && texts.size() > 1;
        const auto [lo, hi] = test ? alphabet(Side::patterns) : std::pair<Byte, Byte>{};
        for (const Word& text : texts)
            if (test && std::ranges::none_of(text.bytes(), [&](Byte c) { return c >= lo && c <= hi; }))
                finish(result, text, [&](Index, Size m) { return std::max<Size>(m, text.length) - text.length; });
            else columns<steps>(text, table, result);
    }

    // A fixed section owns its columns for the duration of the sweep.
    // The fallback walks an arbitrary number of borrowed columns in place.
    template<Size Rows, Size Steps, bool Dual>
    static void section(std::span<State> out, Masks table, Size n, const Byte* text, const Byte* other) {
        Stripe<Pack, Rows, Dual ? lanes / 2 : lanes> stripe;
        if constexpr (Rows) std::copy_n(out.data(), Rows, stripe.state.begin());
        else stripe.state = out;
        stripe.template sweep<Rows ? Steps : 1, 2>(n, table, {text, other});
        if constexpr (Rows) std::copy_n(stripe.state.begin(), Rows, out.data());
    }

    template<Size Steps, bool Dual = false>
    void columns(const Word& text, Masks table, Triangle result) const {
        static thread_local std::vector<State> storage;
        storage.assign(height, State{});
        std::span<State> state{storage};
        // Only four- and five-block tiles can use three overlapping bytes.
        // Entry zero is a one-byte sweep of any height (tall patterns and tails).
        static constexpr auto by_height = []<Size... I>(CVec<Size, I...>) {
            return std::array{&section<I, Steps, Dual>...};
        }(iotaCVec<Size, Steps == 3 ? first_tall : max_height + 1>());
        const bool prune = Dual || (native <= 2 && height >= first_tall && height <= max_height);
        const Size n = text.length;
        // The circular window is sorted longest first, with at most one wrap.
        const bool wraps = first + count > group.size();
        const Size shortest = (wraps ? group.back() : pattern(count - 1)).length;
        const Size longest = (wraps ? group.front() : pattern(0)).length;
        // A pattern of length m starts with a cost cap of max(m,n). Lower
        // every lane's cap by the same amount, preserving the initial spread.
        const Size base = std::max(n, shortest);
        const Size spread = std::max(n, longest) - base;
        std::array<Size, lanes> saved{};
        Size first_block = 0, end = prune ? 0 : height, cap = base;
        const Size interval = prune ? (Dual ? 48 : 20) : n;
        for (Size j = 0; j < n;) {
            const bool tail = height > max_height || n - j < Steps;
            const Size length = tail ? n - j : std::min(n - j, interval) / Steps * Steps;
            if (prune && !tail) {
                auto edge = saved;
                // S(i,j) = i+j-distance(i,j). Completing through row i costs at
                // most max(m+j, n+i) - S. Only narrow scans pay for a diagonal probe.
                const Size probe = Dual ? 0 : std::min(shortest / bits, (base - n + j + bits / 2) / bits);
                for (Size h = first_block; h < end; ++h) {
                    for (Size i = 0; i < lanes; ++i)
                        edge[i] += bits - state[h].sum(i, ~Bits{});
                    if (h + 1 == probe)
                        cap = std::min(cap, std::max(base + j, n + probe * bits) - std::ranges::min(edge));
                    // A completion costs at least max(m-n+2j, n-m+2i) - S.
                    if (h == first_block && h + 1 < height && 2 * j > n + cap - shortest + std::ranges::max(edge)) {
                        saved = edge;
                        ++first_block;
                    } else if (end == height && h + 1 >= probe) break;
                }
                // During the next interval S can increase by at most two per byte.
                const Size bottom = longest + spread + cap - n + std::ranges::max(edge);
                end = std::clamp(blocks(length + bottom / 2), end, height);
            }
            // The final partial step uses the full column, including retired rows.
            const Size start = tail ? 0 : first_block;
            const auto part = tail ? state : state.subspan(start, end - start);
            by_height[tail ? 0 : part.size()](part, table.shifted(start * table.width), length,
                                              text.data + j, Dual ? texts[1].data + j : nullptr);
            j += length;
        }
        for (Index t = 0; t < (Dual ? 2 : 1); ++t)
            finish(result, t ? texts[1] : text, [&](Index i, Size n) {
                return delta(state.data(), n, Streams<Dual>::at(t, i));
            }, t);
    }

    /// Consecutive circular owners have pattern windows one position apart.
    void finish(Triangle result, const Word& text, auto score, Size stream = 0) const {
        for (Index i = 0; i < count; ++i) {
            const Word& p = pattern(stream + i);
            result.put(text, p, text.length + score(i, p.length));
        }
    }

    /// A word x^k settles its pairs by the number of occurrences of x in the other word.
    void runs(Acc auto const& acc, Triangle result) const {
        if (native >= 8 && group.size() <= 3) {
            for (const Word& run : group)
                for (const Word& text : texts)
                    if (&text > &run) count_run(acc, result, run, text);
            return;
        }
        for (const Word& text : texts) {
            std::array<Size, 256> hits{};
            if (text.uniform) hits[text.data[0]] = text.length;
            else for (Byte c : text.bytes()) ++hits[c];
            for (const Word& run : group) {
                if (&run >= &text) break;
                result.run(run, text, hits[run.data[0]]);
            }
        }
    }
};

struct Jobs {
    std::span<const Tile> tiles;
    Size* next;

    void run(Acc auto const& acc, Size slot, Triangle result) const {
        static constexpr auto scans = []<Size... I>(CVec<Size, I...>) {
            return std::array{&Tile::scan<I>...};
        }(iotaCVec<Size, max_height + 1>());
        Words cache;
        const bool reuse = native == 2 && acc[layer::block].count().x() <= 2;
        for (Size i = slot; i < tiles.size(); i = onAcc::atomicAdd(acc, next, Size{1})) {
            const Tile& tile = tiles[i];
            const Size h = tile.height;
            if (h) (tile.*scans[h <= max_height ? h : 0])(result, reuse ? &cache : nullptr);
            else tile.runs(acc, result);
        }
    }
};

void schedule(std::span<Word> words, std::span<Word> rest, Size concurrency, auto launch) {
    const Words texts{rest};
    // With one worker there is no reason to split a pack's texts across tiles.
    // With many workers, cap the bytes per tile to keep the longest jobs short.
    // With more than ten workers the Spark also uses the slower Cortex-A725s.
    const bool mixed = native == 2 && concurrency > 10;
    const Size rectangle_budget = concurrency == 1 ? ~Size{} : concurrency <= 8 ? 640 : mixed ? 256 : 384;

    std::vector<Tile> tiles;
    tiles.reserve(2 * words.size());
    // Split one axis of a tile. For runs, give wide workers separate result
    // rows; otherwise reuse one histogram per text. All other tiles have a
    // byte budget, with zero meaning one text for a partial rectangle.
    auto enqueue = [&](Tile tile, Size budget = 0) {
        const bool by_run = !tile.height && native >= 8 && concurrency > 1;
        Words& axis = by_run ? tile.group : tile.texts;
        for (Words batch = axis; !batch.empty();) {
            Size n = 1, bytes = batch.front().length;
            if (!tile.height) n = std::min<Size>(batch.size(), by_run ? 3 : 4);
            else while (n < batch.size() && bytes + batch[n].length <= budget) bytes += batch[n++].length;
            if (tile.height == 1 && tile.count <= 2 * lanes && n == 1 && pairable(batch)) ++n;
            axis = batch.first(n);
            tiles.push_back(tile);
            batch = batch.subspan(n);
        }
    };
    // A row starts at zero between groups, or immediately after a circular
    // owner within one group. Keep rank + 1 unwrapped: even the last
    // circular owner (start == size) has an explicit, indivisible text batch.
    auto row = [&](Words patterns, Words batch, Size total, Size start = 0) {
        for (Size k = 0; k < total; k += lanes) {
            const Size first = start ? (start + k) % patterns.size() : k;
            const Size count = std::min<Size>(lanes, total - k);
            const Size tallest = first + count <= patterns.size() ? first : 0;
            const Size budget = start ? ~Size{} : (count == lanes ? rectangle_budget : 0);
            enqueue({batch, patterns, first, count, blocks(patterns[tallest].length)}, budget);
        }
    };

    // Longest patterns first. In a group, each text compares the next half in circular
    // order. In an even group, only the first half owns the diametrically opposite pair.
    std::vector<Words> groups;
    while (!rest.empty() && rest.front().length > bits) {
        const Size height = blocks(rest.front().length);
        const Size lower = height < first_tall ? 2 : std::max(first_tall, height - 3);
        Size n = 1;
        while (n < rest.size() && blocks(rest[n].length) >= lower) ++n;
        const Words group = rest.first(n);
        rest = rest.subspan(n);
        // Fill a pack with the longer patterns so the shorter word supplies the loop
        // count. Turn the remaining rectangle round instead of scanning a near-empty pack.
        for (Words longer : groups) {
            const Size full = longer.size() / lanes * lanes;
            row(longer.first(full), group, full);
            row(group, longer.subspan(full), n);
        }
        groups.push_back(group);
        // For an odd group each owner has the same number of pairs. Two adjacent
        // half packs can advance together if all columns have the same height and length.
        const bool pair = native >= 8 && n % 2 != 0 && n <= lanes + 1 && height >= first_tall && height <= max_height
                          && group.front().length == group.back().length;
        for (Size rank = 0; rank < n; rank += pair ? 2 : 1) {
            const Size batch = pair && rank + 1 < n ? 2 : 1;
            const Size total = (n - 1) / 2 + (n % 2 == 0 && rank < n / 2);
            row(group, group.subspan(rank, batch), total, rank + 1);
        }
    }

    // Place each short pattern in the first lane with enough free rows, longest first.
    // Reuse the layout for all texts. Each text owns only pairs with later patterns.
    while (!rest.empty()) {
        std::array<Byte, flat_packs * lanes> next{};
        // Each non-run has at least two bytes. No lane can fit more of them.
        constexpr Size per_lane = (bits + 2) / (2 + 2);
        auto candidates = rest.first(std::min(rest.size(), next.size() * per_lane));
        for (Word& p : candidates) {
            const auto slot = std::ranges::find_if(next, [&](Byte b) { return b + p.length <= bits; });
            if (slot == next.end()) { p.offset = bits; continue; }
            p.slot = slot - next.begin();
            p.offset = std::exchange(*slot, *slot + p.length + 2); // Leave two guard rows.
        }
        // First fit uses a contiguous prefix: zero marks the first unused slot.
        const Size used = std::ranges::find(next, Byte{}) - next.begin();
        auto spill = std::ranges::stable_partition(candidates, [](const Word& p) { return p.offset < bits; });
        const Words patterns{candidates.begin(), spill.begin()};
        rest = rest.subspan(patterns.size());
        const Size end = texts.size() - rest.size() - 1;
        // More independent columns per text mean fewer bytes per tile.
        const Size limit = native == 2 ? (mixed ? 160 : 384) : used > 2 * lanes ? 640 : 1024;
        enqueue({texts.first(end), patterns, 0, used, 1}, concurrency == 1 ? ~Size{} : limit);
    }
    const Words runs = Words{words}.first(words.size() - texts.size());
    if (!runs.empty()) enqueue({words, runs, 0, 0, 0});

    const Size workers = std::min<Size>(tiles.size(), concurrency);
    // A group of similar tiles can straddle two waves. Reverse alternate waves
    // to separate such tiles in the queue, without estimating or sorting their costs.
    if constexpr (native >= 4)
        for (Size i = workers; i < tiles.size(); i += 2 * workers)
            std::reverse(tiles.begin() + i, tiles.begin() + std::min(i + workers, tiles.size()));
    alignas(getCachelineSize(api::host, deviceKind::cpu)) Size next = workers;
    launch(workers, Jobs{tiles, &next});
}
} // namespace packs

namespace warps {
using Bits = std::uint32_t;
constexpr Index width = std::numeric_limits<Bits>::digits; // Pattern bytes per lane.

/// The pair a < b of the given rank in the order (0,1), (0,2), (1,2), (0,3), … .
ALPAKA_FN_ACC ALPAKA_FN_INLINE std::pair<Index, Index> unrank(Index rank) {
    // b(b − 1)/2 ≤ rank < b(b + 1)/2. For b ≤ 65,535 the root is within
    // 0.6 of b (except rank zero), so even a float leaves just two candidates.
    Index b = static_cast<Index>(alpaka::math::sqrt(2.0f * rank)) + 1;
    if (Size{b} * (b - 1) / 2 > rank) --b;
    return {rank - b * (b - 1) / 2, b};
}

/**
 * Advance one panel of the pattern along the text. The panel starts at pattern byte `start`.
 * Lane zero returns the sum of the vertical differences in the last column of the panel.
 */
ALPAKA_FN_ACC ALPAKA_FN_INLINE int warp_panel(Acc auto const& acc, Word pattern, Word text, Index start = 0,
                                               const Byte* input = nullptr, Byte* output = nullptr) {
    constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>;
    const Index lane = warp::getLaneIdx(acc);
    using Value = Simd<Bits, 1>;
    Stripe<Value, 1, 1, lanes, 1> wave;
    const Index rows = pattern.length - start;
    const Index first = start + std::min(wave.first(lane), rows);
    auto masks = onAcc::declareSharedMdArray<Bits, uniqueId()>(acc, CVec<Index, lanes * 32>{});
    // With pitch == lanes, lane k touches only bank k of shared memory.
    const MatchRows<Bits, true> table{&masks[0], lanes};
    for (Index i = 0; i < 32; ++i) table.base[i * lanes + lane] = 0;
    table.add(pattern.data + first, wave.active(lane, rows), lane);

    const Index last = std::min((rows - 1) / wave.height, Index{lanes - 1});
    // Start the shuffle on send, before committing the column. Even frozen
    // stages must participate while the final active stage drains.
    auto receive = [&](Index t, Carry<Value> above) {
        if (lane >= wave.stride) return above;
        const Bits edge = input && t < text.length ? input[t] : 0;
        return Carry<Value>{edge & 1, edge >> 1};
    };
    auto send = [&](Index t, Carry<Value> across) {
        const auto shifted = across.map([&](Value v) { return warp::shflUp(acc, whole, v.x(), wave.stride); });
        if (output && lane == lanes - 1 && t >= wave.lag(lane)) {
            const auto out = across.last();
            output[t - wave.lag(lane)] = Byte(out.nonpositive.x() | (out.negative.x() << 1));
        }
        return shifted;
    };
    wave.template sweep<1, 32>(text.length, table, {text.data}, lane, last, receive, send);
    return warp_sum(acc, static_cast<int>(wave.score(lane, rows)));
}

/// A block is a warp. Its linear index names a pair in the sorted triangle.
/// Only pairs of two tall words cross a panel; those ranks form a prefix.
struct Jobs {
    const Word* words;
    Byte* boundaries;
    Index longest;

    ALPAKA_FN_ACC void run(Acc auto const& acc, Index rank, Triangle result) const {
        constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>, panel = lanes * width;
        const Index lane = warp::getLaneIdx(acc);
        const auto [a, b] = unrank(rank);
        const bool keep = words[a].length <= panel;
        const Word pattern = words[keep ? a : b], text = words[keep ? b : a];
        if (pattern.uniform || text.uniform)
            return count_run(acc, result, text.uniform ? text : pattern, text.uniform ? pattern : text);

        long score = text.length;
        if (pattern.length <= panel) score += warp_panel(acc, pattern, text);
        else {
            // Alternate two buffers of packed horizontal differences, one byte per text column.
            Byte* input = boundaries + 2 * Size{rank} * longest;
            Byte* output = input + longest;
            for (Index start = 0; start < pattern.length; start += panel) {
                score += warp_panel(acc, pattern, text, start, start ? input : nullptr,
                                    pattern.length - start > panel ? output : nullptr);
                onAcc::syncBlockThreads(acc);
                std::swap(input, output);
            }
        }
        if (!lane) result.put(pattern, text, score);
    }
};

void schedule(const auto& device, auto& queue, std::span<Word> words, Index lanes, long* output, auto launch) {
    static_assert(sizeof(Word) == 16 || host);
    const Size table = words.size_bytes(), count = pairs(words.size());
    Size bytes = table + lanes, tall = 0;
    for (const Word& word : words) {
        bytes += Size{lanes} + word.length;
        tall += word.length > lanes * width;
    }
    const Index longest = words.front().length;
    // Append panel scratch on the device. Only the input prefix is transferred.
    const Size storage = bytes + 2 * pairs(tall) * longest;
    auto& packed = persistent(bytes, [&](Size n) { return onHost::allocMapped<Byte>(device, n); });
    auto& copy = persistent(storage, [&](Size n) { return onHost::alloc<Byte>(device, n); });
    auto& scores = persistent(count, [&](Size n) { return onHost::allocMapped<long>(device, n); });

    // Rebase the disposable sorted records in place. Neighboring texts share a warp of padding.
    Byte* pos = std::fill_n(packed.data() + table, lanes, Byte{});
    for (Word& word : words) {
        Byte* end = std::copy_n(word.data, word.length, pos);
        word.data = copy.data() + (pos - packed.data());
        pos = std::fill_n(end, lanes, Byte{});
    }
    std::memcpy(packed.data(), words.data(), table);
    onHost::memcpy(queue, copy, packed, bytes);
    const Jobs jobs{reinterpret_cast<const Word*>(copy.data()), copy.data() + bytes, longest};
    launch(static_cast<Index>(count), jobs, scores.data());
    onHost::wait(queue);
    std::copy_n(scores.data(), count, output);
}
} // namespace warps

struct Compare {
    ALPAKA_FN_ACC void operator()(Acc auto const& acc, auto jobs, Triangle result) const {
        // A block is exactly one warp (one thread on the CPU).
        jobs.run(acc, acc[layer::block].idx().x(), result);
    }
};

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
    // CPU tiles batch the runs separately. A warp tests for a run inside its pair.
    std::span<Word> ranked{words};
    if constexpr (cpu) ranked = std::ranges::partition(ranked, [](const Word& w) { return w.uniform; });
    std::ranges::sort(ranked, std::greater{}, &Word::length);
    auto launch = [&](auto blocks, auto jobs, long* mapped = nullptr) {
        const Triangle target{result.count, mapped ? mapped : result.distances};
        queue.enqueue(onHost::ThreadSpec{Vec{blocks}, Vec{static_cast<decltype(blocks)>(lanes)}, executor},
                      KernelBundle{Compare{}, jobs, target});
    };
    if constexpr (cpu) packs::schedule(words, ranked, device.getConcurrency(executor), launch);
    else warps::schedule(device, queue, words, lanes, result.distances, launch);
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
