/**
 * Exact all-pairs byte Levenshtein, using alpaka (electric-sheeple/alpaka 516a0d29b).
 * Link this file to alpaka::alpaka and call alpaka_finalize on its target.
 * The build selects a single backend: serial CPU, OpenMP team or CUDA device.
 *
 * A stripe is a column of Myers (1999) bit blocks. One lane advances its stripe
 * sequentially. Independent lanes can compare different patterns; cooperating
 * lanes start at successive offsets in the text and exchange the bottom carry.
 * One CPU worker and a team run exactly the same tile kernel. A short pattern
 * shares its block with other patterns; long patterns may use both dimensions.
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
    Byte offset : 7 = 0; // For short patterns: first row and lane in a register file.
    Byte slot = 0;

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

    ALPAKA_FN_HOST_ACC void add(const Byte* pattern, Length n, Length stride = 0, unsigned offset = 0) const {
        constexpr unsigned width = std::numeric_limits<Block>::digits;
        for (Length i = 0; i < n; ++i) {
            Block* row = base + (i / width) * stride;
            const Block bit = Block{1} << ((i + offset) % width);
            const Byte c = pattern[i];
            if constexpr (split) {
                row[(c % 16) * pitch] |= bit;
                row[(16 + c / 16) * pitch] |= bit;
            } else row[c * pitch] |= bit;
        }
    }

    // A SIMD load takes a contiguous row. A warp thread needs just its own block.
    ALPAKA_FN_HOST_ACC auto operator[](Byte c) const {
        if constexpr (split) return base[(c % 16) * pitch] & base[(16 + c / 16) * pitch];
        else return base + c * pitch;
    }
};

// Horizontal differences, following can1357: all zero bits mean +1 (the top row).
template<class V>
struct Carry {
    using Block = GetValueType_t<V>;
    V nonpositive, negative;

    ALPAKA_FN_HOST_ACC Carry last() const {
        constexpr Block row = std::numeric_limits<Block>::digits - 1;
        return {nonpositive >> row, negative >> row};
    }
};

// A local block hands its carry straight to the next block, without a lane exchange.
struct Local {
    ALPAKA_FN_HOST_ACC constexpr void operator()(const auto&) const {}
};

template<class V>
struct Column {
    using Block = GetValueType_t<V>;
    V up = ~V{}, down{}; // Vertical differences: the first column is 0, 1, 2, ...

    // Advance one block. The addition propagates a match down a run of +1
    // differences. Blank guard rows stop it between independent patterns.
    template<class Exchange = Local>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE Carry<V> step(const V& match, const Carry<V>& in, V live = ~V{},
                                                       Exchange exchange = {}, bool commit = true) {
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

/// A register stripe. N adjacent text positions have independent carries;
/// for each position a block takes its predecessor's carry. A warp thread
/// owns a single block; a CPU lane typically owns the entire pattern.
template<class V, Size Rows>
struct Stripe {
    std::array<Column<V>, Rows> state;

    template<Size N, class Masks, class Exchange = Local>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE void advance(std::array<Carry<V>, N>& carry, Masks match,
                                                     Exchange exchange = {}, bool commit = true) {
        alpaka::apply([&](auto... h) ALPAKA_LAMBDA_INLINE {
            auto block = [&](auto i) ALPAKA_LAMBDA_INLINE {
                auto transfer = [&](Carry<V> across) ALPAKA_LAMBDA_INLINE {
                    if (i + 1 == Rows) exchange(across);
                };
                for (Size k = 0; k < N; ++k)
                    carry[k] = state[i].step(match(i, k), carry[k], ~V{}, transfer, commit);
            };
            (block(h), ...);
        }, iotaCVec<Size, Rows>());
    }

    // One stripe feeds the next after Delay ticks. A zero horizontal difference
    // and no matches leave a waiting column unchanged. Even finished lanes must
    // participate in the exchange until the last active lane drains.
    template<Size Delay, unsigned Group = 1>
    ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE auto wave(Length length, Length drain, Length skew,
                                                  auto match, auto receive, auto send) {
        std::array<Carry<V>, Delay> history;
        history.fill({~V{}, V{}});
        auto tick = [&](Length t, bool commit) ALPAKA_LAMBDA_INLINE {
            std::array<Carry<V>, 1> carry{receive(t, history.front().last())};
            advance(carry, [&](auto h, Size) ALPAKA_LAMBDA_INLINE { return match(t, h); },
                    [&](Carry<V> across) ALPAKA_LAMBDA_INLINE {
                        for (Size i = 1; i < Delay; ++i) history[i - 1] = history[i];
                        history.back() = send(t, across);
                    }, commit);
        };
        // Full groups have no per-lane commit test. Only the tail can drain.
        Length t = 0;
        if constexpr (Group > 1) {
            for (; t + Group <= length; t += Group) {
                #pragma unroll
                for (unsigned i = 0; i < Group; ++i) tick(t + i, true);
            }
        }
        #pragma unroll Group
        for (; t < length + drain; ++t) tick(t, t < length + skew);
        return history;
    }
};

namespace packs {
using Bits = std::uint64_t;
constexpr unsigned native = getArchSimdWidth<Bits>(api::host, deviceKind::cpu);
// Width and tile budgets are heuristics measured on Ryzen 9950X3D, i9-10980XE
// and DGX Spark. Register pressure and microarchitecture matter as well as width.
// On a two-lane CPU, advance two independent registers per pack.
constexpr unsigned lanes = native == 2 ? 4 : native;
constexpr unsigned flat_registers = native == 2 ? 4 : 8;
static_assert(flat_registers * lanes - 1 <= std::numeric_limits<Byte>::max());
constexpr Size bits = std::numeric_limits<Bits>::digits;
constexpr Size max_height = 16;
constexpr Size blocks(Size length) { return divCeil(length, bits); }
constexpr Bits live_rows(const Word& p) { return low_bits<Bits>(p.length) << p.offset; }
using Pack = Simd<Bits, lanes>;
using State = Column<Pack>;
using Edge = Carry<Pack>;

template<class V>
ALPAKA_FN_INLINE V load(const typename V::value_type* address) {
    V v;
    v.copyFrom(address, AutoAligned{});
    return v;
}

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

    Masks shifted(Size offset) const { return {{base + offset, pitch}, width}; }
};

/// One worker can keep a circular group across adjacent tiles of the same launch.
struct MaskCache {
    const Word* group = nullptr;
    Size rows = 0;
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
                    const Text bytes = pattern(lane).bytes();
                    for (Size h = 0; h < rows; ++h) {
                        Simd<Byte, bits> chunk;
                        if ((h + 1) * bits <= bytes.size()) {
                            chunk.copyFrom(bytes.data() + h * bits, AutoAligned{});
                        } else {
                            std::array<Byte, bits> tail{};
                            if (h * bits < bytes.size())
                                std::copy_n(bytes.data() + h * bits, bytes.size() - h * bits, tail.begin());
                            chunk.copyFrom(tail.data(), AutoAligned{});
                        }
                        for (unsigned c = lo; c <= hi; ++c)
                            table[c * pitch + h * width + lane] = (chunk == static_cast<Byte>(c)).toBits();
                    }
                }
                return layout;
            }
        }
        std::fill_n(table.data() + lo * pitch, (hi - lo + 1) * pitch, Bits{});
        if (rows == 1) {
            for (const Word& p : group)
                MatchRows<Bits>{table.data() + p.slot, pitch}.add(p.data, p.length, 0, p.offset);
        } else {
            for (Size lane = 0; lane < count; ++lane) {
                const Word& p = pattern(lane);
                MatchRows<Bits>{table.data() + lane, pitch}.add(p.data, p.length, width);
            }
        }
        return layout;
    }

    /// Two blank bits separate adjacent patterns. Clearing up in the first stops an
    /// addition carry. The second then sends zero horizontal bits into the next pattern.
    template<unsigned Registers>
    void flat(Triangle result) const {
        if constexpr (Registers > 1)
            if (count <= (Registers - 1) * lanes) return flat<Registers - 1>(result);
        constexpr Size pitch = Registers * lanes;
        const Masks table = masks(1, pitch);
        std::array<Pack, Registers> live{};
        for (const Word& p : group) live[p.slot / lanes][p.slot % lanes] |= live_rows(p);
        // A small number of registers leaves the next byte waiting on the preceding
        // column. Interleave a second text of the same length when there is one.
        auto scan = [&]<Size N>(std::span<const Word, N> batch) ALPAKA_LAMBDA_INLINE {
            std::array<std::array<State, Registers>, N> state{};
            for (Size j = 0; j < batch.front().size(); ++j)
                for (Size t = 0; t < N; ++t) {
                    const Bits* row = table[batch[t].data[j]];
                    for (Size k = 0; k < Registers; ++k)
                        state[t][k].step(load<Pack>(row + k * lanes), {}, live[k]);
                }
            for (Size t = 0; t < N; ++t)
                for (const Word& p : group)
                    if (&p > &batch[t]) {
                        const auto& column = state[t][p.slot / lanes];
                        result.put(batch[t], p, batch[t].size() + column.sum(p.slot % lanes, live_rows(p)));
                    }
        };
        for (Size i = 0; i < texts.size();) {
            if constexpr (Registers <= 2) {
                if (i + 1 < texts.size() && texts[i].size() == texts[i + 1].size()) {
                    scan(texts.subspan(i).first<2>());
                    i += 2;
                    continue;
                }
            }
            scan(texts.subspan(i).first<1>());
            ++i;
        }
    }

    /// N adjacent text positions have independent carries. Give each block a constant
    /// index so the compiler can hold the active columns in registers for this section.
    template<Size Rows, Size N, bool Dual = false>
    static void section(State* output, Masks table, const Byte* text, Size length, const Byte* other = nullptr) {
        Stripe<Pack, Rows> stripe;
        std::copy_n(output, Rows, stripe.state.begin());
        #pragma unroll 2
        for (Size j = 0; j < length; j += N) {
            std::array<Edge, N> carry{};
            std::array<const Bits*, N> row;
            for (Size k = 0; k < N; ++k)
                row[k] = table[text[j + k]];
            stripe.advance(carry, [&](auto i, Size k) ALPAKA_LAMBDA_INLINE {
                if constexpr (!Dual) return load<Pack>(row[k] + i * table.width);
                else {
                    // The second text owns the same circular range shifted by one pattern.
                    static_assert(N == 1);
                    constexpr Size half = lanes / 2;
                    const Bits* a = row[0] + i * (half + 1);
                    const Bits* b = table[other[j]] + i * (half + 1) + 1;
                    return Pack([&](Size lane) ALPAKA_LAMBDA_INLINE {
                        return lane < half ? a[lane] : b[lane - half];
                    });
                }
            });
        }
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
                if (cache->group != group.data() || cache->rows != rows || cache->masks.width < width) {
                    const Tile whole{{}, group, 0, width, rows};
                    *cache = {group.data(), rows, whole.masks(rows, width)};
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
                if (h != first_block && end == rows && h >= probe) break;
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
            static constexpr auto by_height = []<Size... I>(std::index_sequence<I...>) {
                return std::array{&section<I + 1, steps, Dual>...};
            }(std::make_index_sequence<max_height>{});
            const auto run = by_height[end - first_block - 1];
            run(state.data() + first_block, table.shifted(first_block * table.width), text.data + j,
                length, Dual ? texts[1].data + j : nullptr);
            j += length;
        }
        return j;
    }

    /// Sum the last column in original pattern order. For a split pattern
    /// the second stripe starts half a vector further along.
    template<Size Split = 0>
    void finish(Triangle result, const Word& text, const auto& state, Size stream = 0,
                std::span<const Edge> pending = {}) const {
        for (Size i = 0; i < count; ++i) {
            const Word& p = pattern(stream + i);
            Size score = text.size();
            // The first stripe ran through the padding. Undo its final ticks.
            if constexpr (Split)
                for (auto y : pending) score += y.nonpositive[i] + y.negative[i];
            for (Size h = 0; h < blocks(p.size()); ++h) {
                Size block = h, lane = stream * (lanes / 2) + i;
                if constexpr (Split) {
                    block = h % Split;
                    lane += h / Split * (lanes / 2);
                }
                score += state[block].sum(lane, low_bits<Bits>(std::min(bits, p.size() - h * bits)));
            }
            result.put(text, p, score);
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
        for (; j < text.size(); ++j) {
            Edge carry{};
            for (Size h = 0; h < rows; ++h)
                carry = state[h].step(load<Pack>(table[text.data[j]] + h * table.width), carry);
        }
        finish(result, text, state);
    }

    /// Two equal-length texts, with one full column per lane. Consecutive circular ranges
    /// share all but one pattern; the extra lane in each table row covers their union.
    void paired(Triangle result) const {
        Tile both = *this;
        ++both.count;
        const Masks table = both.masks(height, lanes / 2 + 1);
        std::array<State, max_height> state{};
        bounded<true>(texts.front(), table, std::span{state}.first(height));
        for (Size t = 0; t < 2; ++t) finish(result, texts[t], state, t);
    }

    /// Split each pattern in two. The upper half of the lanes advances the second stripe
    /// a few ticks later. Only the carry between stripes crosses lanes.
    template<Size Rows>
    void striped(Triangle result) const {
        // Groups span at most four consecutive heights >= 6, so the first stripe
        // is full even in the shortest live lane.
        constexpr Size width = lanes / 2;
        const Masks table = masks(2 * Rows, width);
        const Word& text = texts.front();
        Stripe<Pack, Rows> stripe;
        constexpr Size delay = 2;
        const std::array<Bits, Rows * width> empty{};
        auto match = [&](Size t, auto h) ALPAKA_LAMBDA_INLINE {
            auto row = [&](Size j, Size half) ALPAKA_LAMBDA_INLINE {
                return j < text.size() ? table[text.data[j]] + half * Rows * width : empty.data();
            };
            const Bits* a = row(t, 0);
            const Bits* b = row(t - delay, 1);
            return Pack([&](Size i) ALPAKA_LAMBDA_INLINE {
                return i < width ? a[h * width + i] : b[h * width + i - width];
            });
        };
        auto receive = [](Size, Edge last) ALPAKA_LAMBDA_INLINE {
            auto across = [](Pack v) ALPAKA_LAMBDA_INLINE {
                return Pack([&](Size i) ALPAKA_LAMBDA_INLINE { return i < width ? Bits{} : Bits(v[i - width]); });
            };
            return Edge{across(last.nonpositive), across(last.negative)};
        };
        // Both stripes commit through the drain; finish() corrects the first.
        auto tail = stripe.template wave<delay>(text.size(), delay, delay, match, receive,
                                                 [](Size, Edge e) { return e; });
        for (Edge& e : tail) e = e.last();
        finish<Rows>(result, text, stripe.state, 0, tail);
    }

    /// A word x^k settles its pairs by the number of occurrences of x in the other word.
    void runs(Triangle result) const {
        if (native >= 8 && group.size() <= 3) {
            // Group writes by run. When the runs lead the input, each worker owns whole
            // result rows. One SIMD comparison counts matches in a block of bytes.
            for (const Word& run : group) {
                const Byte c = run.size() ? run.data[0] : 0;
                for (const auto& text : texts) {
                    if (&text <= &run) continue;
                    auto rest = text.bytes();
                    Size hits = 0;
                    while (rest.size() >= bits) {
                        const auto block = load<Simd<Byte, bits>>(rest.data());
                        hits += alpaka::popcount((block == c).toBits());
                        rest = rest.subspan(bits);
                    }
                    hits += std::count(rest.begin(), rest.end(), c);
                    result.run(run, text, hits);
                }
            }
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
        if (height == 0) return runs(result);
        if (height == 1) {
            if (cache) cache->group = nullptr;
            return flat<flat_registers>(result);
        }
        if constexpr (native >= 4 && lanes % 2 == 0) {
            if (height >= 6 && height <= max_height && count <= lanes / 2) {
                if constexpr (native >= 8)
                    if (texts.size() == 2) return paired(result);
                static constexpr auto stripes = []<Size... I>(std::index_sequence<I...>) {
                    return std::array{&Tile::striped<I + 3>...};
                }(std::make_index_sequence<max_height / 2 - 2>{});
                return (this->*stripes[(height + 1) / 2 - 3])(result);
            }
        }
        static constexpr auto scans = []<Size... I>(std::index_sequence<I...>) {
            return std::array{&Tile::scan<I>...};
        }(std::make_index_sequence<max_height + 1>{});
        (this->*scans[height < scans.size() ? height : 0])(result, cache);
    }
};

struct Jobs {
    const Tile* tiles;
    Size count;
    Size* next;

    void run(Acc auto const& acc, Size slot, Triangle result) const {
        MaskCache cache;
        const bool reuse = native == 2 && acc[layer::block].count().x() <= 2;
        for (Size i = slot; i < count; i = onAcc::atomicAdd(acc, next, Size{1}))
            tiles[i].evaluate(result, reuse ? &cache : nullptr);
    }
};

/// A batch of short texts amortizes mask construction without tying up one worker for long.
Size batch_size(Words texts, Size budget) {
    Size n = 1, bytes = texts.front().size();
    while (n < texts.size() && bytes + texts[n].size() <= budget) bytes += texts[n++].size();
    return n;
}

[[maybe_unused]] void rectangle(std::vector<Tile>& tiles, Words patterns, Words texts, Size budget) {
    for (Size k = 0; k < patterns.size(); k += lanes) {
        const Size count = std::min<Size>(lanes, patterns.size() - k);
        for (Size j = 0; j < texts.size();) {
            // A partial pack can use both stripes for a single text.
            const Size n = count == lanes ? batch_size(texts.subspan(j), budget) : 1;
            tiles.push_back({texts.subspan(j, n), patterns, k, count, blocks(patterns[k].size())});
            j += n;
        }
    }
}

void schedule(std::span<Word> words, std::span<Word> rest, Size concurrency, auto launch) {
    const Words texts{rest};
    // With one worker there is no reason to split a pack's texts across tiles.
    // With many workers, cap the bytes per tile to keep the longest jobs short.
    // With more than ten workers the Spark also uses the slower Cortex-A725s.
    const bool mixed = native == 2 && concurrency > 10;
    const Size rectangle_budget = concurrency == 1 ? ~Size{} : concurrency <= 8 ? 640 : mixed ? 256 : 384;

    std::vector<Tile> tiles;
    tiles.reserve(2 * words.size());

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
        // Fill a register with the longer patterns so the shorter word supplies the loop
        // count. Turn the remaining rectangle round instead of scanning a near-empty register.
        for (Words longer : groups) {
            const Size full = longer.size() / lanes * lanes;
            rectangle(tiles, longer.first(full), group, rectangle_budget);
            rectangle(tiles, group, longer.subspan(full), rectangle_budget);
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
        std::array<Byte, flat_registers * lanes> next{};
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
        for (Size i = 0; i < end;) {
            Size batch = batch_size(texts.subspan(i, end - i), budget);
            if (used <= 2 * lanes && batch == 1 && i + 1 < end && texts[i].size() == texts[i + 1].size())
                batch = 2;
            tiles.push_back({texts.subspan(i, batch), patterns, 0, used, 1});
            i += batch;
        }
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
namespace warp = alpaka::onAcc::warp;
constexpr auto whole = warp::participation::wholeWarp;
using Bits = std::uint32_t;
constexpr Index width = std::numeric_limits<Bits>::digits; // Pattern bytes per lane.
template<Acc T_Acc>
constexpr Index lanes_of = T_Acc::getWarpSize();

/// Sum one value per lane. Only lane zero uses the result.
template<class T>
ALPAKA_FN_ACC ALPAKA_FN_INLINE T warp_sum(Acc auto const& acc, T value) {
    for (Index step = lanes_of<ALPAKA_TYPEOF(acc)> / 2; step; step /= 2)
        value += warp::shflDown(acc, whole, value, step);
    return value;
}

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
    // The bytes of this and later blocks. Lanes beyond the pattern have none.
    const Index first = alpaka::math::min(start + lane * width, static_cast<Index>(pattern.length));
    const Index remaining = pattern.length - first;
    auto masks = onAcc::declareSharedMdArray<Bits, uniqueId()>(acc, CVec<Index, lanes * 32>{});
    // With pitch == lanes, lane k touches only bank k of shared memory.
    const MatchRows<Bits, true> table{&masks[lane], lanes};
    for (Index i = 0; i < 32; ++i) table.base[i * lanes] = 0;
    table.add(pattern.data + first, alpaka::math::min(remaining, Index{width}));

    // Read the uploaded text directly. Each word has a warp of zero padding at both ends.
    const Byte* source = text.data - lane;

    Stripe<Bits, 1> stripe;
    const Index last = alpaka::math::min(static_cast<Index>((pattern.length - start - 1) / width), Index{lanes - 1});
    auto receive = [&](Index t, Carry<Bits> above) {
        if (lane) return above;
        const Bits edge = start && t < text.length ? edges.input[t] : 0;
        return Carry<Bits>{edge & 1, edge >> 1};
    };
    auto send = [&](Index t, Carry<Bits> across) {
        const Carry<Bits> shifted{warp::shflUp(acc, whole, across.nonpositive, 1u),
                                  warp::shflUp(acc, whole, across.negative, 1u)};
        if (lane == lanes - 1 && t >= lane && start + panel < pattern.length) {
            const auto out = across.last();
            edges.output[t - lane] = Byte(out.nonpositive | (out.negative << 1));
        }
        return shifted;
    };
    stripe.wave<1, 32>(text.length, last, lane, [&](Index t, auto) { return table[source[t]]; }, receive, send);
    // Count the rows that the pattern has. The reduction gives the sum of the warp to lane zero.
    int delta = remaining ? stripe.state[0].sum(0, low_bits<Bits>(alpaka::math::min(remaining, Index{width}))) : 0;
    return warp_sum(acc, delta);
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
        if (pattern.uniform || text.uniform) {
            const Word run = text.uniform ? text : pattern;
            const Word other = text.uniform ? pattern : text;
            Index hits = 0;
            if (run.length)
                for (Index i = lane; i < other.length; i += lanes)
                    hits += other.data[i] == *run.data;
            hits = warp_sum(acc, hits);
            if (!lane) result.run(run, other, hits);
            return;
        }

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
