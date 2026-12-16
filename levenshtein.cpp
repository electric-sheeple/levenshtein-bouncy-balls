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
#include <new>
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
using Text = std::span<const Byte>;

constexpr auto backend = std::get<0>(onHost::allBackends(onHost::enabledDeviceSpecs, exec::enabledExecutors));
constexpr auto executor = getExecutor(backend);
constexpr bool host = getApi(backend) == api::host;
using Length = std::conditional_t<host, Size, Index>;
constexpr Size pairs(Size count) { return count * (count - 1) / 2; }

/// Original indices survive sorting. On a device, data points into the uploaded list.
struct Word {
    const Byte* data;
    Length length;
    // Triangle count fits int, so a word index fits in 16 bits.
    std::uint16_t index;
    bool uniform : 1;
    Byte offset : 7 = 0; // For short patterns: first bit within a slot.
    Byte slot = 0; // Flattened (pack, lane) for a short-pattern segment.

    Size size() const { return length; }
    Text bytes() const { return {data, length}; }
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
constexpr auto operator~(const V& v) { return v ^ std::numeric_limits<GetValueType_t<V>>::max(); }

template<class Block>
ALPAKA_FN_HOST_ACC constexpr Block low_bits(unsigned rows) {
    return ~Block{} >> (std::numeric_limits<Block>::digits - rows);
}

/// One bit per pattern row. A byte selects a contiguous row of blocks.
/// With little scratch per lane, factor that row into two half-byte lookups.
template<class Block, bool split = false>
struct MatchRows {
    Block* base;
    std::conditional_t<split, Index, Size> pitch;

    ALPAKA_FN_HOST_ACC void add(const Byte* pattern, Length n, Index slot, Length stride = 0,
                                unsigned offset = 0) const {
        constexpr unsigned width = std::numeric_limits<Block>::digits;
        for (Length i = 0; i < n; ++i) {
            Block* row = base + slot + (i / width) * stride;
            const Block bit = Block{1} << ((i + offset) % width);
            const Byte c = pattern[i];
            if constexpr (split) {
                row[(c % 16) * pitch] |= bit;
                row[(16 + c / 16) * pitch] |= bit;
            } else row[c * pitch] |= bit;
        }
    }

    ALPAKA_FN_HOST_ACC Block get(Byte c, Index slot) const {
        const Block* p = base + slot;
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

    // Advance one block. The addition propagates a match down a run of +1
    // differences. Blank guard rows stop it between independent patterns.
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE Carry<V> step(const V& match, const Carry<V>& in, V live,
                                                      auto exchange, bool commit) {
        const V free = match | down;
        const V active = up & live;
        const V sum = ((match & up) + active) + in.negative;
        const Carry<V> across{(active | match | sum) & ~down, active & (match | ~sum)};
        exchange(across); // Start the shuffle before updating the column, even during drain.
        if (commit) {
            const V above = (across.nonpositive << Block{1}) | in.nonpositive;
            up = (((across.negative << Block{1}) | in.negative) & free) | (above & ~free);
            down = free & ~above;
        }
        return across.last();
    }

    ALPAKA_FN_HOST_ACC int sum(Size lane, Block live) const {
        auto get = [lane](const V& v) -> Block {
            if constexpr (alpaka::concepts::Simd<V>) return v[lane];
            else return v;
        };
        return alpaka::popcount(get(up) & live) - alpaka::popcount(get(down) & live);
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

/// Most blocks continue their predecessor. An independent pack has
/// its own top edge and can have blank guard rows between short patterns.
template<class V>
struct BlockInput {
    V match, live = ~V{};
    bool independent = false;
};

/// All lanes tick through the drain. A lane commits only through its
/// own last column, unless its placement compensates for padding at readout.
template<class T>
struct Ticks {
    T length, drain = 0, skew = 0;
};

/// Local storage and iteration are independent of lane placement. A tick
/// advances Steps adjacent bytes; callers pass a multiple of Steps and
/// handle any remainder with a one-byte sweep over the same state.
/// A positive Delay also routes the bottom edge to the next stripe, which
/// reads the same byte Delay ticks later. No feedback storage for local scans.
template<class V, Size Rows>
struct Stripe {
    // Rows == 0 borrows a runtime view for tall patterns and incomplete final steps.
    std::conditional_t<Rows == 0, std::span<Column<V>>, std::array<Column<V>, Rows>> state;

    template<Size Steps = 1, Size Delay = 0, unsigned Unroll = 1,
             class Counter, class Receive = std::nullptr_t, class Send = std::nullptr_t>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE auto sweep(Ticks<Counter> ticks, auto read,
                                                   Receive receive = {}, Send send = {}) {
        static_assert(Steps && Unroll);
        static_assert(!Delay || (Rows && Steps == 1)); // One edge per delayed tick.
        const auto [length, drain, skew] = ticks;
        std::array<Carry<V>, Delay> history{};
        if constexpr (Delay) history.fill(Carry<V>{~V{}, V{}}.last());
        auto tick = [&](Counter t, bool commit) ALPAKA_LAMBDA_INLINE {
            std::array<Carry<V>, Steps> carry{};
            if constexpr (Delay) carry[0] = receive(t, history.front());
            auto block = [&](auto i) ALPAKA_LAMBDA_INLINE {
                auto transfer = [&](Carry<V> across) ALPAKA_LAMBDA_INLINE {
                    if constexpr (Delay) {
                        if (i + 1 != Rows) return;
                        for (Size k = 1; k < Delay; ++k) history[k - 1] = history[k];
                        history.back() = send(t, across).last();
                    }
                };
                for (Size k = 0; k < Steps; ++k) {
                    const BlockInput<V> input{read(t + k, i)};
                    if (input.independent) carry[k] = {};
                    carry[k] = state[i].step(input.match, carry[k], input.live, transfer, commit);
                }
            };
            if constexpr (Rows)
                alpaka::apply([&](auto... h) ALPAKA_LAMBDA_INLINE { (block(h), ...); }, iotaCVec<Size, Rows>());
            else
                for (Size h = 0; h < state.size(); ++h) block(h);
        };
        // Full groups need no per-lane commit test. Lanes beyond the text
        // still exchange carries until the last stripe has drained.
        Counter t = 0;
        if constexpr (Delay && Unroll > 1) {
            for (; t + Unroll <= length; t += Unroll) {
                #pragma unroll
                for (unsigned i = 0; i < Unroll; ++i) tick(t + i, true);
            }
        }
        #pragma unroll Unroll
        for (; t < length + drain; t += Steps) tick(t, t < length + skew);
        return history;
    }
};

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

    // A CPU thread owns the entire field. A warp thread owns one value.
    template<class V>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE static V map(Index lane, auto f) {
        auto value = [&](Index l) ALPAKA_LAMBDA_INLINE { return f(group(l), item(l)); };
        if constexpr (alpaka::concepts::Simd<V>) return V(value);
        else return value(lane);
    }
};

/// A pipeline is a rectangular group. Each stage owns Rows consecutive blocks
/// per owner. The same text column arrives Delay ticks later at the next stage.
template<class V, Index Owners, Index Stages, Index Rows, Index Delay>
struct Pipeline {
    using Lanes = Group<Owners>;
    using Bits = GetValueType_t<V>;
    static constexpr Index stride = Owners; // distance to the same owner in the next stage
    static constexpr bool local = alpaka::concepts::Simd<V>;
    static constexpr Index height = Rows * std::numeric_limits<Bits>::digits;
    static_assert(Stages > 0 && Rows > 0 && Delay > 0);
    static_assert(local || Delay == 1); // Warp padding covers one byte per stage.

    Stripe<V, Rows> stripe;
    std::array<Carry<V>, Delay> tail;

    ALPAKA_FN_HOST_ACC static constexpr Index lag(Index lane) { return Lanes::group(lane) * Delay; }
    ALPAKA_FN_HOST_ACC static constexpr Index first(Index lane) { return Lanes::group(lane) * height; }
    ALPAKA_FN_HOST_ACC static constexpr Length active(Index lane, Length rows) {
        return first(lane) < rows ? std::min(rows - first(lane), Length{height}) : Length{};
    }

    // The logical mask address is (text byte, pattern block, owner) on both.
    template<unsigned Unroll = 1>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void run(const Word& text, auto table, Index lane, Index last,
                                                auto receive, auto send) {
        auto match = [&](Length t, Index h) ALPAKA_LAMBDA_INLINE {
            return Lanes::template map<V>(lane, [&](Index stage, Index i) ALPAKA_LAMBDA_INLINE {
                const auto j = static_cast<std::ptrdiff_t>(t) - stage * Delay;
                // Warp input already has padding at both ends.
                if constexpr (local)
                    if (static_cast<Length>(j) >= text.length) return Bits{};
                return table.get(text.data[j], Lanes::at(stage * Rows + h, i));
            });
        };
        const Length drain = last * Delay;
        const Ticks ticks{text.length, drain, local ? drain : lag(lane)};
        tail = stripe.template sweep<1, Delay, Unroll>(ticks, match, receive, send);
    }

    ALPAKA_FN_INLINE void run(const Word& text, auto table) requires(local) {
        static_assert(V::width() == Owners * Stages);
        auto receive = [](Length, Carry<V> from) ALPAKA_LAMBDA_INLINE {
            return from.map([](V v) ALPAKA_LAMBDA_INLINE {
                return V([&](Index l) ALPAKA_LAMBDA_INLINE { return l < stride ? Bits{} : Bits(v[l - stride]); });
            });
        };
        run(text, table, 0, Stages - 1, receive, [](Length, Carry<V> e) { return e; });
    }

    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE long part(Index lane, Length rows) const {
        return delta(stripe.state.data(), active(lane, rows), lane);
    }

    // Internal stages are full; the last may end partway through a block.
    long score(Index owner, Length rows) const requires(local) {
        long sum = 0;
        for (Index s = 0; s < Stages; ++s) {
            const Index lane = Lanes::at(s, owner);
            sum += part(lane, rows);
            // A vector commits through drain. Each internal stage ran
            // Delay columns beyond its consumer: undo just those columns.
            if (s + 1 < Stages)
                for (auto y : tail) sum += y.nonpositive[lane] + y.negative[lane];
        }
        return sum;
    }
};

template<class V>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE V load(const typename V::value_type* address) {
    V v;
    v.copyFrom(address, AutoAligned{});
    return v;
}

/// A short tail is zero-padded; a byte of a nonempty C string cannot match the padding.
template<unsigned Width>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE auto chunk(const Word& word, Length first) {
    using Bytes = Simd<Byte, Width>;
    if constexpr (Width > 1) {
        if (first + Width <= word.length) return load<Bytes>(word.data + first);
        std::array<Byte, Width> tail{};
        if (first < word.length) std::copy_n(word.data + first, word.length - first, tail.begin());
        return load<Bytes>(tail.data());
    } else return Bytes{word.data[first]};
}

/// When one word is a run, divide the other word into chunks, first across
/// threads, then across bytes of a SIMD register. A one-thread warp needs no shuffle.
/// Pass the selected words by value: references made nvcc spill both records on Ada and Turing.
ALPAKA_FN_ACC ALPAKA_FN_INLINE void count_run(Acc auto const& acc, Triangle result, Word run, Word text) {
    constexpr unsigned width = lanes_of<ALPAKA_TYPEOF(acc)> == 1 ? 64 : 1;
    Length hits = 0;
    if (run.length) {
        const auto chunks = divCeil(text.length, Length{width});
        for (auto i : onAcc::makeIdxMap(acc, onAcc::worker::threadsInBlock, IdxRange{chunks}))
            hits += alpaka::popcount((chunk<width>(text, i.x() * width) == run.data[0]).toBits());
    }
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
constexpr Size max_height = 16;
constexpr Size blocks(Size length) { return divCeil(length, bits); }
constexpr Bits live_rows(const Word& p) { return low_bits<Bits>(p.length) << p.offset; }
using Pack = Simd<Bits, lanes>;
using State = Column<Pack>;
using Slot = Group<lanes>;
using Half = Group<std::max(1u, lanes / 2)>;

struct Alphabet {
    Byte lo = 255, hi = 0; // An uncomputed range must never rule out a match.

    bool disjoint(const Word& text) const {
        return lo <= hi && std::ranges::none_of(text.bytes(), [&](Byte c) { return c >= lo && c <= hi; });
    }

    void include(const Word& word) {
        for (Byte c : word.bytes()) {
            lo = std::min(lo, c);
            hi = std::max(hi, c);
        }
    }
};

struct Masks : MatchRows<Bits> {
    Size width; // Distance between blocks within a byte row. The pitch spans all blocks.

    const Bits* operator[](Byte c) const { return base + c * pitch; }
    Masks shifted(Size offset) const { return {{base + offset, pitch}, width}; }

    Pack read(Byte c, Size h) const { return load<Pack>((*this)[c] + h * width); }
};

/// One worker can keep a circular group across adjacent tiles of the same launch.
struct MaskCache {
    const Word* group = nullptr;
    Masks masks{};
};

/// Patterns in a tile are a circular range of a group. A row holds the masks for one byte,
/// in block order, with the same block of all the patterns contiguous.
struct Tile {
    Words texts, group;
    Size first, count, height;

    const Word& pattern(Size lane) const {
        const Size i = first + lane;
        return group[i < group.size() ? i : i - group.size()];
    }

    Alphabet alphabet() const {
        Alphabet range;
        for (Size i = 0; i < count; ++i) range.include(pattern(i));
        return range;
    }

    Masks masks(Size rows, Size width) const {
        // Clear only the rows that can be read. An empty text range requests
        // a complete table for later tiles; zero never occurs in a C string.
        static thread_local std::vector<Bits> table;
        const Size pitch = rows * width;
        if (table.size() < 256 * pitch) table.resize(256 * pitch);
        const Masks layout{{table.data(), pitch}, width};
        Alphabet range;
        for (const Word& text : texts) range.include(text);
        auto [lo, hi] = texts.empty() ? Alphabet{1, 255} : range;
        if constexpr (native >= 8) {
            // A comparison produces a whole block of matches if the text alphabet is compact.
            if (hi - lo < 64 && rows > 1) {
                // In a wide alphabet, avoid comparing every block against bytes
                // outside the pattern range. Clear those rows in bulk instead.
                if (hi - lo >= 32) {
                    const auto [low, high] = alphabet();
                    const unsigned begin_byte = std::clamp<unsigned>(low, lo, hi + 1);
                    const unsigned end_byte = std::clamp<unsigned>(high + 1, begin_byte, hi + 1);
                    std::fill_n(table.data() + lo * pitch, (begin_byte - lo) * pitch, Bits{});
                    std::fill_n(table.data() + end_byte * pitch, (hi + 1 - end_byte) * pitch, Bits{});
                    if (begin_byte == end_byte) return layout;
                    lo = begin_byte;
                    hi = end_byte - 1;
                }
                for (Size lane = 0; lane < count; ++lane) {
                    for (Size h = 0; h < rows; ++h) {
                        const auto bytes = chunk<bits>(pattern(lane), h * bits);
                        for (unsigned c = lo; c <= hi; ++c)
                            table[c * pitch + h * width + lane] = (bytes == static_cast<Byte>(c)).toBits();
                    }
                }
                return layout;
            }
        }
        std::fill_n(table.data() + lo * pitch, (hi - lo + 1) * pitch, Bits{});
        for (Size i = 0; i < (rows == 1 ? group.size() : count); ++i) {
            const Word& p = pattern(i);
            layout.add(p.data, p.length, rows == 1 ? p.slot : i, width, p.offset);
        }
        return layout;
    }

    static bool pairable(Words words) {
        return words.size() > 1 && words[0].size() == words[1].size();
    }

    /// Two blank bits separate adjacent patterns. Clearing up in the first stops an
    /// addition carry. The second then sends zero horizontal bits into the next pattern.
    template<unsigned Packs>
    void flat(Triangle result) const {
        if constexpr (Packs > 1)
            if (count <= (Packs - 1) * lanes) return flat<Packs - 1>(result);
        // Flatten (text, pack) for the sweep and (pack, lane) for the masks.
        using Batch = Group<Packs>;
        constexpr Size pitch = Packs * lanes;
        const Masks table = masks(1, pitch);
        std::array<Pack, Packs> live{};
        for (const Word& p : group) live[Slot::group(p.slot)][Slot::item(p.slot)] |= live_rows(p);
        // A small number of packs leaves the next byte waiting on the preceding
        // column. Interleave a second text of the same length when there is one.
        auto scan = [&]<Size N>(std::span<const Word, N> batch) ALPAKA_LAMBDA_INLINE {
            Stripe<Pack, N * Packs> stripe;
            stripe.sweep(Ticks{batch.front().size()}, [&](Size t, Size h) ALPAKA_LAMBDA_INLINE {
                const Size pack = Batch::item(h);
                const Bits* row = table[batch[Batch::group(h)].data[t]];
                return BlockInput<Pack>{load<Pack>(row + pack * lanes), live[pack], true};
            });
            for (Size t = 0; t < N; ++t)
                for (const Word& p : group)
                    if (&p > &batch[t]) {
                        const auto* column = &stripe.state[Batch::at(t, Slot::group(p.slot))];
                        const long change = delta(column, p.length, Slot::item(p.slot), p.offset);
                        result.put(batch[t], p, batch[t].size() + change);
                    }
        };
        for (Words batch = texts; !batch.empty();) {
            const bool pair = Packs <= 2 && pairable(batch);
            if (pair) scan(batch.first<2>());
            else scan(batch.first<1>());
            batch = batch.subspan(pair ? 2 : 1);
        }
    }

    /// For dual circular owners, the second mask window starts one lane later.
    template<Size Rows, Size Steps, bool Dual = false>
    static void section(State* output, Masks table, const Byte* text, Size length, const Byte* other = nullptr) {
        Stripe<Pack, Rows> stripe;
        std::copy_n(output, Rows, stripe.state.begin());
        stripe.template sweep<Steps, 0, 2>(Ticks{length}, [&](Size t, auto h) ALPAKA_LAMBDA_INLINE {
            if constexpr (Dual) {
                const Size offset = h * (lanes / 2 + 1);
                return Half::map<Pack>(0, [&](Index stream, Index i) ALPAKA_LAMBDA_INLINE {
                    return table[(stream ? other : text)[t]][offset + i + stream];
                });
            } else return table.read(text[t], h);
        });
        std::copy_n(stripe.state.begin(), Rows, output);
    }

    Masks scan_masks(Size rows, MaskCache* cache) const {
        if constexpr (native == 2) {
            if (cache && rows >= 6 && rows <= max_height && blocks(group.front().size()) == rows
                && group.size() >= lanes && group.size() <= 4 * lanes) {
                // Repeat the first lanes at the end so a load can cross the wrap.
                // Only rectangles can request a shorter prefix of this same
                // group, and their full packs never wrap around that prefix.
                const Size width = group.size() + lanes - 1;
                if (cache->group != group.data() || cache->masks.width < width) {
                    const Tile whole{{}, group, 0, width, rows};
                    *cache = {group.data(), whole.masks(rows, width)};
                }
                return cache->masks.shifted(first);
            }
            if (cache) cache->group = nullptr;
        }
        return masks(rows, lanes);
    }

    /// H = 0 selects a runtime loop for arbitrary heights.
    template<Size H>
    void scan(Triangle result, MaskCache* cache) const {
        const Size rows = H ? H : height;
        const Masks table = scan_masks(rows, cache);
        // Amortize the range test over a batch of expensive scans. Disjoint
        // alphabets admit no matches, so substitution plus length change is optimal.
        Alphabet range;
        if constexpr (native == 2 && H >= 6)
            if (texts.size() > 1) range = alphabet();
        for (const Word& text : texts) {
            if (range.disjoint(text)) {
                for (Size i = 0; i < count; ++i)
                    result.put(text, pattern(i), std::max(text.length, pattern(i).length));
            } else scan_text<H>(text, table, rows, result);
        }
    }

    template<bool Dual = false>
    Size bounded(const Word& text, Masks table, std::span<State> state) const {
        const Size rows = state.size();
        Size j = 0;
        // S(i,j) = i+j-distance(i,j). Passing through row i costs at least
        // max(m-n+2j, n-m+2i) - S. Compare with max(m,n) in every lane.
        const Size n = text.size();
        Size top = n, bottom = 0, shortest = pattern(0).size();
        for (Size i = 0; i < count; ++i) {
            const Size m = pattern(i).size();
            shortest = std::min(shortest, m);
            top = std::max(top, n + n - std::min(n, m));
            bottom = std::max(bottom, m + m - std::min(n, m));
        }
        constexpr Size steps = Dual ? 1 : 2, interval = Dual ? 48 : 20;
        std::array<Size, lanes> saved{};
        Size first_block = 0, end = 0, improvement = 0;
        const Size gap = shortest - std::min(shortest, n);
        while (n - j >= steps) {
            const Size length = std::min(n - j, interval) / steps * steps;
            auto edge = saved;
            // A completion via row i costs at most max(m+j, n+i) - S(i,j).
            // Probe a full block near the final diagonal. Use the smallest
            // saving over the pack. In the wide two-text scan the probe costs
            // more than it saves, so retain the original upper bound there.
            const Size probe = Dual ? 0 : std::min(shortest / bits, (j + gap + bits / 2) / bits);
            for (Size h = first_block; h < end; ++h) {
                if (end == rows && h >= std::max(first_block + 1, probe)) break;
                for (Size i = 0; i < lanes; ++i)
                    edge[i] += bits - state[h].sum(i, ~Bits{});
                if (h + 1 == probe) {
                    const Size least = std::ranges::min(edge);
                    const Size via = std::max(j + gap, probe * bits) - gap;
                    if (least > via) improvement = std::max(improvement, least - via);
                }
                if (h == first_block && h + 1 < rows && 2 * j + improvement > top + std::ranges::max(edge)) {
                    saved = edge;
                    ++first_block;
                }
            }
            // During the next interval S can increase by at most two per byte.
            end = std::clamp(blocks(length + (bottom - improvement + std::ranges::max(edge)) / 2), end, rows);
            static constexpr auto by_height = []<Size... I>(CVec<Size, I...>) {
                return std::array{&section<I + 1, steps, Dual>...};
            }(iotaCVec<Size, max_height>());
            const auto run = by_height[end - first_block - 1];
            run(state.data() + first_block, table.shifted(first_block * table.width), text.data + j,
                length, Dual ? texts[1].data + j : nullptr);
            j += length;
        }
        return j;
    }

    /// Consecutive circular owners have pattern windows one position apart.
    void finish(Triangle result, const Word& text, auto score, Size stream = 0) const {
        for (Index i = 0; i < count; ++i) {
            const Word& p = pattern(stream + i);
            result.put(text, p, text.size() + score(i, p.length));
        }
    }

    template<Size H>
    void scan_text(const Word& text, Masks table, Size rows, Triangle result) const {
        std::conditional_t<H == 0, std::vector<State>, std::array<State, H>> state;
        if constexpr (!H) state.resize(rows);
        Size j = 0;
        if constexpr (H >= 6 && native <= 2) j = bounded(text, table, state);
        else if constexpr (H > 0) {
            constexpr Size stride = native > 2 ? 1 : H <= 3 ? 2 : 3;
            const Size length = text.size() / stride * stride;
            section<H, stride>(state.data(), table, text.data, length);
            j = length;
        }
        if (j < text.size()) {
            auto read = [&](Size t, Size h) { return table.read(text.data[j + t], h); };
            Stripe<Pack, 0>{state}.sweep(Ticks{text.size() - j}, read);
        }
        finish(result, text, [&](Index l, Size n) { return delta(state.data(), n, l); });
    }

    /// Two equal-length texts, with one full column per lane. Consecutive circular ranges
    /// share all but one pattern; the extra lane in each table row covers their union.
    void paired(Triangle result) const {
        Tile both = *this;
        ++both.count;
        const Masks table = both.masks(height, lanes / 2 + 1);
        std::array<State, max_height> state{};
        bounded<true>(texts.front(), table, std::span{state}.first(height));
        for (Size t = 0; t < 2; ++t)
            finish(result, texts[t], [&](Index i, Size n) { return delta(state.data(), n, Half::at(t, i)); }, t);
    }

    /// Split each pattern in two. The upper half of the lanes advances the second stripe
    /// a few ticks later. Only the carry between stripes crosses lanes.
    template<Size Rows>
    void striped(Triangle result) const {
        // Groups span at most four consecutive heights >= 6, so the first stripe
        // is full even in the shortest live lane.
        Pipeline<Pack, lanes / 2, 2, Rows, 2> wave;
        const Word& text = texts.front();
        wave.run(text, masks(2 * Rows, lanes / 2));
        finish(result, text, [&](Index i, Size n) { return wave.score(i, n); });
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
            if (text.uniform && text.length) hits[text.data[0]] = text.length;
            else for (Byte c : text.bytes()) ++hits[c];
            for (const Word& run : group) {
                if (&run >= &text) break;
                const Size n = run.size() ? hits[run.data[0]] : 0;
                result.run(run, text, n);
            }
        }
    }

    void evaluate(Triangle result, MaskCache* cache) const {
        if (height == 1) {
            if (cache) cache->group = nullptr;
            return flat<flat_packs>(result);
        }
        if constexpr (native >= 4 && lanes % 2 == 0) {
            if (height >= 6 && height <= max_height && count <= lanes / 2) {
                if constexpr (native >= 8)
                    if (texts.size() == 2) return paired(result);
                static constexpr auto stripes = []<Size... I>(CVec<Size, I...>) {
                    return std::array{&Tile::striped<I + 3>...};
                }(iotaCVec<Size, max_height / 2 - 2>());
                return (this->*stripes[(height + 1) / 2 - 3])(result);
            }
        }
        static constexpr auto scans = []<Size... I>(CVec<Size, I...>) {
            return std::array{&Tile::scan<I>...};
        }(iotaCVec<Size, max_height + 1>());
        (this->*scans[height < scans.size() ? height : 0])(result, cache);
    }

    /// Split by text bytes (zero budget: one text per partial rectangle).
    /// Keep a second equal-length text with a small independent pack.
    void enqueue(std::vector<Tile>& tiles, Size budget) const {
        for (Words batch = texts; !batch.empty();) {
            Size n = 1, bytes = batch.front().size();
            while (n < batch.size() && bytes + batch[n].size() <= budget) bytes += batch[n++].size();
            if (height == 1 && count <= 2 * lanes && n == 1 && pairable(batch)) ++n;
            tiles.push_back({batch.first(n), group, first, count, height});
            batch = batch.subspan(n);
        }
    }
};

struct Jobs {
    const Tile* tiles;
    Size count;
    Size* next;

    void run(Acc auto const& acc, Size slot, Triangle result) const {
        MaskCache cache;
        const bool reuse = native == 2 && acc[layer::block].count().x() <= 2;
        for (Size i = slot; i < count; i = onAcc::atomicAdd(acc, next, Size{1})) {
            if (tiles[i].height) tiles[i].evaluate(result, reuse ? &cache : nullptr);
            else tiles[i].runs(acc, result);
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
    auto rectangle = [&](Words patterns, Words batch) {
        for (Size first = 0; first < patterns.size(); first += lanes) {
            const Size count = std::min<Size>(lanes, patterns.size() - first);
            const Tile tile{batch, patterns, first, count, blocks(patterns[first].size())};
            tile.enqueue(tiles, count == lanes ? rectangle_budget : 0);
        }
    };

    // Longest patterns first. In a group, each text compares the next half in circular
    // order. In an even group, only the first half owns the diametrically opposite pair.
    std::vector<Words> groups;
    Size start = 0;
    while (start < texts.size() && texts[start].size() > bits) {
        const Size height = blocks(texts[start].size());
        const Size lower = height <= 5 ? 2 : std::max<Size>(6, height - 3);
        Size end = start + 1;
        while (end < texts.size() && blocks(texts[end].size()) >= lower) ++end;
        const Words group = texts.subspan(start, end - start);
        const Size n = group.size();
        // Fill a pack with the longer patterns so the shorter word supplies the loop
        // count. Turn the remaining rectangle round instead of scanning a near-empty pack.
        for (Words longer : groups) {
            const Size full = longer.size() / lanes * lanes;
            rectangle(longer.first(full), group);
            rectangle(group, longer.subspan(full));
        }
        groups.push_back(group);
        // For an odd group each owner has the same number of pairs. Two adjacent
        // half packs can advance together if all columns have the same height and length.
        const bool pair = native >= 8 && n % 2 != 0 && n <= lanes + 1 && height >= 6 && height <= max_height
                          && group.front().size() == group.back().size();
        for (Size rank = 0; rank < n; rank += pair ? 2 : 1) {
            const Size batch = pair && rank + 1 < n ? 2 : 1;
            const Size total = (n - 1) / 2 + (n % 2 == 0 && rank < n / 2);
            for (Size k = 0; k < total; k += lanes) {
                const Size first = (rank + 1 + k) % n;
                const Size length = std::min<Size>(lanes, total - k);
                const Size tallest = first + length <= n ? first : 0;
                tiles.push_back({group.subspan(rank, batch), group, first, length, blocks(group[tallest].size())});
            }
        }
        start = end;
    }

    // Place each short pattern in the first lane with enough free rows, longest first.
    // Reuse the layout for all texts. Each text owns only pairs with later patterns.
    auto remaining = rest.subspan(start);
    while (!remaining.empty()) {
        std::array<Byte, flat_packs * lanes> next{};
        Size used = 0, n = 0;
        // Each non-run has at least two bytes. No lane can fit more of them.
        constexpr Size per_lane = (bits + 2) / (2 + 2);
        auto candidates = remaining.first(std::min(remaining.size(), next.size() * per_lane));
        for (Word& p : candidates) {
            Size k = 0;
            while (k < used && next[k] + p.size() > bits) ++k;
            if (k == next.size()) { p.offset = bits; continue; }
            p.slot = k;
            p.offset = next[k];
            next[k] += p.size() + 2; // Two guard rows, unless this is the last pattern in the lane.
            used = std::max(used, k + 1);
            ++n;
        }
        if (n != candidates.size())
            std::stable_partition(candidates.begin(), candidates.end(), [](const Word& p) { return p.offset < bits; });
        const Words patterns = remaining.first(n);
        remaining = remaining.subspan(n);
        const Size end = texts.size() - remaining.size() - 1;
        // More independent columns per text mean fewer bytes per tile.
        const Size limit = native == 2 ? (mixed ? 160 : 384) : used > 2 * lanes ? 640 : 1024;
        const Size budget = concurrency == 1 ? ~Size{} : limit;
        Tile{texts.first(end), patterns, 0, used, 1}.enqueue(tiles, budget);
    }
    const Words runs = Words{words}.first(words.size() - texts.size());
    if (!runs.empty()) {
        // Multiple writers benefit from owning separate result rows. One
        // worker can count all run bytes in a single pass over each text.
        if (native >= 8 && concurrency > 1) {
            for (Size i = 0; i < runs.size(); i += 3)
                tiles.push_back({words, runs.subspan(i, std::min<Size>(3, runs.size() - i)), 0, 0, 0});
        } else {
            for (Size i = 0; i < words.size(); i += 4)
                tiles.push_back({Words{words}.subspan(i, std::min<Size>(4, words.size() - i)), runs, 0, 0, 0});
        }
    }

    const Size workers = std::min<Size>(tiles.size(), concurrency);
    // A group of similar tiles can straddle two waves. Reverse alternate waves
    // to separate such tiles in the queue, without estimating or sorting their costs.
    if constexpr (native >= 4)
        for (Size i = workers; i < tiles.size(); i += 2 * workers)
            std::reverse(tiles.begin() + i, tiles.begin() + std::min(i + workers, tiles.size()));
    alignas(getCachelineSize(api::host, deviceKind::cpu)) Size next = workers;
    launch(workers, Jobs{tiles.data(), tiles.size(), &next});
}
} // namespace packs

namespace warps {
using Bits = std::uint32_t;
constexpr Index width = std::numeric_limits<Bits>::digits; // Pattern bytes per lane.

/// The horizontal differences between two panels: one packed carry for each text byte.
/// The input and the output are distinct buffers. A barrier of the thread block separates consecutive panels.
struct Boundary {
    Byte* input;
    Byte* output;
};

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
ALPAKA_FN_ACC ALPAKA_FN_INLINE int warp_panel(Acc auto const& acc, Word pattern, Word text, Index start,
                                               Boundary edges) {
    constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>, panel = lanes * width;
    const Index lane = warp::getLaneIdx(acc);
    Pipeline<Bits, 1, lanes, 1, 1> wave;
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
    auto receive = [&](Index t, Carry<Bits> above) {
        if (lane >= wave.stride) return above;
        const Bits edge = start && t < text.length ? edges.input[t] : 0;
        return Carry<Bits>{edge & 1, edge >> 1};
    };
    auto send = [&](Index t, Carry<Bits> across) {
        const auto shifted = across.map([&](Bits v) { return warp::shflUp(acc, whole, v, wave.stride); });
        if (lane == lanes - 1 && t >= wave.lag(lane) && rows > panel) {
            const auto out = across.last();
            edges.output[t - wave.lag(lane)] = Byte(out.nonpositive | (out.negative << 1));
        }
        return shifted;
    };
    wave.template run<32>(text, table, lane, last, receive, send);
    return warp_sum(acc, static_cast<int>(wave.part(lane, rows)));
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
        if (pattern.length <= panel) score += warp_panel(acc, pattern, text, 0, {});
        else {
            Byte* p = boundaries + 2 * Size{rank} * longest;
            Boundary edges{p, p + longest};
            for (Index start = 0; start < pattern.length; start += panel) {
                score += warp_panel(acc, pattern, text, start, edges);
                onAcc::syncBlockThreads(acc);
                std::swap(edges.input, edges.output);
            }
        }
        if (!lane) result.put(pattern, text, score);
    }
};

/// Reuse storage between calls, never its contents.
auto& persistent(Size size, auto allocate) {
    static auto buffer = allocate(std::max<Size>(size, 1));
    if (static_cast<Size>(buffer.getExtents().x()) < size) buffer = allocate(size);
    return buffer;
}

void schedule(const auto& device, auto& queue, Words words, Index lanes, long* output, auto launch) {
    static_assert(sizeof(Word) == 16 || host);
    const Size table = words.size_bytes();
    Size bytes = table + lanes, tall = 0;
    for (const Word& word : words) {
        bytes += Size{lanes} + word.length;
        tall += word.length > lanes * width;
    }
    const Index longest = words.front().length;
    auto& boundaries = persistent(2 * pairs(tall) * longest, [&](Size n) { return onHost::alloc<Byte>(device, n); });
    auto& packed = persistent(bytes, [&](Size n) { return onHost::allocMapped<Byte>(device, n); });
    auto& copy = persistent(bytes, [&](Size n) { return onHost::alloc<Byte>(device, n); });
    auto& scores = persistent(pairs(words.size()), [&](Size n) { return onHost::allocMapped<long>(device, n); });

    // A single transfer, including padding so a lane can read either side of the text.
    Word* records = new (packed.data()) Word[words.size()];
    Size pos = table;
    for (Word word : words) {
        std::fill_n(packed.data() + pos, lanes, Byte{});
        pos += lanes;
        std::memcpy(packed.data() + pos, word.data, word.length);
        word.data = copy.data() + pos;
        *records++ = word;
        pos += word.length;
    }
    std::fill_n(packed.data() + pos, lanes, Byte{});
    onHost::memcpy(queue, copy, packed, bytes);
    const Jobs jobs{reinterpret_cast<const Word*>(copy.data()), boundaries.data(), longest};
    launch(static_cast<Index>(pairs(words.size())), jobs, scores.data());
    onHost::wait(queue);
    std::copy_n(scores.data(), pairs(words.size()), output);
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
    static auto queue = device.makeQueue([] {
        if constexpr (cpu) return queueKind::blocking;
        else return queueKind::nonBlocking;
    }());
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
