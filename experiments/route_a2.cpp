/**
 * Exact byte Levenshtein distances for all pairs of a list of words: the blocks of a pattern across the lanes.
 *
 * Route A2 starts with the GPU wavefront. A CPU worker runs a wavefront in a SIMD pack.
 * Myers (1999) keeps a column of the edit matrix as bit vectors: a block holds 32 rows on a GPU or 64 on a CPU.
 * The blocks of a pattern form a chain: each block needs the carry of the block above it.
 * The lanes of a warp hold the blocks of one pattern, one text byte apart. A warp compares one pair.
 * The CPU and GPU use the same diagonal order, carry and bit update.
 *
 * Headers: https://github.com/electric-sheeple/alpaka/tree/integration/levenshtein (516a0d29b)
 * Build: CMakeLists.txt of the repository with -DLEV_SOURCE=experiments/route_a2.cpp.
 */
#include <alpaka/alpaka.hpp>
#include <alpaka/intrinsic.hpp>
#include <alpaka/onAcc/warp.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>
#include <ranges>
#include <span>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace alpaka;
using onAcc::concepts::Acc;
using Text = std::string_view;
using Byte = unsigned char;
using Index = std::uint32_t;
using Size = std::size_t;

/// The first backend that the build enables: a device specification and an executor.
constexpr auto backend = std::get<0>(onHost::allBackends(onHost::enabledDeviceSpecs, exec::enabledExecutors));
constexpr auto executor = getExecutor(backend);
constexpr bool host = getApi(backend) == api::host;

constexpr Size pairs(Size count) { return count * (count - 1) / 2; }

/// The position of the pair i < j in the result: (0,1), (0,2), …, (1,2), … .
template<std::unsigned_integral T>
ALPAKA_FN_HOST_ACC constexpr T triangle(T count, T i, T j) {
    return i * (2 * count - 1 - i) / 2 + j - i - 1;
}

/// alpaka::Simd has no complement operator.
template<alpaka::concepts::Simd V>
constexpr auto operator~(const V& v) {
    return v ^ std::numeric_limits<alpaka::GetValueType_t<V>>::max();
}

/**
 * Adjacent cells of the matrix differ by −1, 0 or +1. Sets of rows hold the differences of a block, with one bit for
 * each row. V is the block of one lane.
 * `Changes` holds the vertical differences x of a column: the rows with x = +1 and the rows with x = −1.
 */
template<class V>
struct Changes {
    using Block = alpaka::GetValueType_t<V>;
    V positive, negative;

    /// Every row has +1: the first column of the matrix holds 0, 1, 2, … .
    static constexpr Changes ascending() { return {~V{}, V{}}; }
    /// The sum of the differences in the first `rows` rows of a block, for one row to all rows.
    constexpr int sum(Block rows) const {
        const Block live = ~Block{} >> (std::numeric_limits<Block>::digits - rows);
        return alpaka::popcount(positive & live) - alpaka::popcount(negative & live);
    }
};

/**
 * `Carry` holds the horizontal differences y of the rows of a block: the rows with y ≤ 0 and the rows with y = −1.
 * A row gives its difference to the row below it. A value of zero has +1 in every row: the first row of the matrix.
 */
template<class V>
struct Carry {
    using Block = alpaka::GetValueType_t<V>;
    V not_positive, negative;

    /// Each row takes the difference of the row above it. The first row takes the carry of the block above.
    constexpr Carry below(const Carry& carry) const {
        return {(not_positive << Block{1}) | carry.not_positive, (negative << Block{1}) | carry.negative};
    }
    /// The difference of the last row, in the first row: the carry for the block below.
    constexpr Carry last() const {
        constexpr Block row = std::numeric_limits<Block>::digits - 1;
        return {not_positive >> row, negative >> row};
    }
    /// The carry of one row in two bits, and back.
    constexpr Block packed() const { return not_positive | (negative << Block{1}); }
    static constexpr Carry unpacked(Block bits) { return {bits & Block{1}, bits >> Block{1}}; }
};

/**
 * Advance one block by one text byte: the update of Myers (1999).
 *
 * A cell is its diagonal neighbour plus d, and d is 0 or 1. It is 0 if the bytes of the cell match, if the left cell
 * is smaller than the diagonal neighbour, or if the cell above is smaller.
 * The difference along one axis is then d minus the difference along the other axis.
 *
 * `column` holds the vertical differences and `matches` the rows whose pattern byte equals the text byte.
 * `carry` is the horizontal difference of the row above the block. The function returns that of the last row.
 * `between` receives the horizontal differences of all rows before the column changes: there the lanes of a warp
 * exchange them. A lane that waits for its text does not commit: its block keeps its column.
 */
template<class V, class Between>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE Carry<V> advance(Changes<V>& column, const V& matches, const Carry<V>& carry,
                                                   Between&& between, bool commit) {
    auto& [up, down] = column;
    // The match and the left cell give d = 0 for a row alone.
    const auto& free = matches | down;
    // "The cell above is smaller" passes down a run of rows with +1, and it starts where such a row matches.
    // These are the carries of an addition. Without a match, the sum bit of a row states that d is 0:
    // a set bit in a row without +1, a clear bit in a row with +1.
    const auto& sum = ((matches & up) + up) + carry.negative;
    // Horizontal y = d − x from the vertical x: y ≤ 0 where x ≥ d, and y = −1 where x = +1 and d = 0.
    const Carry<V> across{(up | matches | sum) & ~down, up & (matches | ~sum)};
    between(across);
    if (commit) {
        // Vertical y = d − x from the horizontal x of the row above: y = +1 where x ≤ d − 1, y = −1 where x = +1 and d = 0.
        // `free` is enough for d here: if only the cell above gives d = 0, x is −1 and y is +1 for both values of d.
        const auto& above = across.below(carry);
        up = (above.negative & free) | (above.not_positive & ~free);
        down = free & ~above.not_positive;
    }
    return across.last();
}

/*
 * One warp compares one pair.
 * Lane k processes text byte t − k at tick t. A shuffle then gives its horizontal differences to lane k + 1.
 * The warp holds a panel of 32 pattern bytes for each lane. The next panel takes the horizontal differences of the last lane.
 * The wavefront of a warp follows SandSnip3r: https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af
 */

namespace warp = alpaka::onAcc::warp;
constexpr auto whole = warp::participation::wholeWarp;
using Bits = std::conditional_t<host, std::uint64_t, std::uint32_t>;
constexpr Index width = std::numeric_limits<Bits>::digits; ///< The pattern bytes of a block.
/// The lanes of a warp of the accelerator.
template<Acc T_Acc>
constexpr Index lanes_of = T_Acc::getWarpSize();

/// Sum one value per lane. Only lane zero uses the result.
template<class T>
ALPAKA_FN_ACC ALPAKA_FN_INLINE T warp_sum(Acc auto const& acc, T value) {
    for (Index step = lanes_of<ALPAKA_TYPEOF(acc)> / 2; step; step /= 2)
        value += warp::shflDown(acc, whole, value, step);
    return value;
}

/// A word in the packed list. The device reads its bytes at `offset`.
struct Packed {
    Index original; ///< The position in the input.
    Index length;
    Index offset;
    bool uniform;
};

/**
 * The match masks of one block. Two sets of 16 masks replace 256 masks: one set for each half of a byte.
 * A bit survives the intersection only if both halves of the byte match.
 * The masks of a thread are `workers` entries apart. Lane k then uses only bank k of the shared memory.
 * With adjacent masks, the 72 words of the benchmark take twice the time.
 */
template<Index workers>
struct Matches {
    Bits* column;

    ALPAKA_FN_HOST_ACC Bits& low(Byte c) const { return column[(c % 16) * workers]; }
    ALPAKA_FN_HOST_ACC Bits& high(Byte c) const { return column[(16 + c / 16) * workers]; }

    ALPAKA_FN_HOST_ACC void prepare(const Byte* pattern, Index length) const {
        for (Index i = 0; i < 32; ++i) column[i * workers] = 0;
        for (Index i = 0; i < width && i < length; ++i) {
            const Byte c = pattern[i];
            low(c) |= Bits{1} << i;
            high(c) |= Bits{1} << i;
        }
    }

    ALPAKA_FN_HOST_ACC Bits operator[](Byte c) const { return low(c) & high(c); }
};

/// The horizontal differences between two panels: one packed carry for each text byte.
/// The input and the output are distinct buffers. A barrier of the thread block separates consecutive panels.
struct Boundary {
    Byte* input;
    Byte* output;
};

/// On a CPU one SIMD pack takes the place of a warp. Use only as many lanes
/// as the last panel needs, rounded up to a power of two.
constexpr Index cpu_lanes = 8;
constexpr Index cpu_jobs = 96;
static_assert(std::has_single_bit(cpu_lanes) && cpu_jobs > 0);
#ifdef LEV_A2_STREAMS
constexpr bool delay_masks = LEV_A2_DELAY;
constexpr Index streams = LEV_A2_STREAMS;
static_assert(streams == 1 || streams == 2);
#else
// Choosing delayed masks and overlapping scans when a panel fits in one vector is a heuristic.
// It worked on the Ryzen 9 9950X3D, Core i9-10980XE and DGX Spark (GB10), but isn't universal:
// register pressure and microarchitecture matter too.
constexpr bool full_vector = getArchSimdWidth<Bits>(api::host, deviceKind::cpu) >= cpu_lanes;
constexpr bool delay_masks = full_vector;
constexpr Index streams = host && full_vector ? 2 : 1;
#endif

struct HostWord : Packed {
    const Bits* masks{};
};

template<Index lanes = cpu_lanes>
ALPAKA_FN_INLINE auto with_lanes(Index length, auto f) {
    if constexpr (lanes > 1)
        if (length <= (lanes / 2) * width) return with_lanes<lanes / 2>(length, f);
    return f.template operator()<lanes>();
}

/// A vector load gives one byte's matches for every block. Lane k needs
/// the byte k ticks ago. At stage d delay lanes whose index contains bit d
/// by d ticks. Unroll by the longest delay so every slot has a constant index.
template<class V>
struct Diagonal {
    static constexpr Index lanes = V::width();
    static constexpr Index group = lanes == 1 ? 1 : lanes / 2;
    std::array<V, lanes - 1> pending{};

    template<Index tick, Index d = 1>
    ALPAKA_FN_INLINE V feed(V now) {
        if constexpr (d == lanes) return now;
        else {
            auto& slot = pending[d - 1 + tick % d];
            const V delayed([&](auto k) -> Bits { return k & d ? slot[Index(k)] : now[Index(k)]; });
            slot = now;
            return feed<tick, 2 * d>(delayed);
        }
    }
};

/// A CPU worker can overlap two independent wavefronts with equal text
/// lengths and pattern block counts. The last blocks can have different sizes.
template<class Word>
struct Pair {
    const Word& pattern;
    const Word& text;
};

/// The warp's diagonal traversal, with lane shifts in place of shuffles.
/// Keep the columns and carries separate from the history of match masks.
template<Index lanes, Size n>
ALPAKA_FN_INLINE void vector_panel(const std::array<Pair<HostWord>, n>& pairs, Index start,
                                   const Byte* bytes, const std::array<Boundary, n>& edges,
                                   std::array<long, n>& score) {
    using V = Simd<Bits, lanes>;
    auto rows = [&](Size i) { return std::min(pairs[i].pattern.length - start, lanes * width); };
    const Index last = (rows(0) - 1) / width;
    const Index length = pairs[0].text.length;
    const bool write = start + lanes * width < pairs[0].pattern.length;
    std::array<Changes<V>, n> columns;
    columns.fill(Changes<V>::ascending());
    std::array<Carry<V>, n> carries;
    carries.fill({V::fill(1), V::fill(0)});
    struct Source {
        const Byte* text;
        const Bits* masks;
        Diagonal<V> diagonal;
    };
    std::array<Source, n> sources;
    for (Size i = 0; i < n; ++i) {
        sources[i].text = bytes + pairs[i].text.offset;
        sources[i].masks = pairs[i].pattern.masks + Size{start / width} * 32;
    }

    auto tick = [&](Size i, Index t, V matches, Byte edge) {
        auto& carry = carries[i];
        carry.not_positive[0] = edge & 1;
        carry.negative[0] = edge >> 1;
        const auto across = advance(columns[i], matches, carry, [](auto const&) {}, true);
        auto shift = [](const V& v) {
            return V([&](auto k) {
                if constexpr (k == 0) return Bits{};
                else return Bits{v[k - 1]};
            });
        };
        carry = {shift(across.not_positive), shift(across.negative)};
        if (write && t >= lanes - 1)
            edges[i].output[t - (lanes - 1)] = Byte(across.not_positive[lanes - 1] | (across.negative[lanes - 1] << 1));
    };
    auto step = [&]<Size j>(Index t) {
        for (Size i = 0; i < n; ++i) {
            auto load = [&](Index row) {
                V v;
                v.copyFrom(sources[i].masks + row * lanes, AutoAligned{});
                return v;
            };
            const Byte c = sources[i].text[t];
            const V matches = load(c % 16) & load(16 + c / 16);
            tick(i, t, sources[i].diagonal.template feed<j>(matches), start ? edges[i].input[t] : Byte{});
        }
    };
    constexpr Index group = Diagonal<V>::group;
    Index t = 0;
    if constexpr (delay_masks)
        for (; t + group <= length; t += group)
            [&]<Size... j>(std::index_sequence<j...>) {
                (step.template operator()<j>(t + j), ...);
            }(std::make_index_sequence<group>{});

    // Look up any remaining ticks directly. Each lane finishes once;
    // score it before later ticks overwrite its state.
    auto gather = [&](Size i, Index t) {
        return V([&](auto k) {
            const Byte c = sources[i].text[std::ptrdiff_t(t) - std::ptrdiff_t(k)];
            return sources[i].masks[(c % 16) * lanes + k] & sources[i].masks[(16 + c / 16) * lanes + k];
        });
    };
    for (; t < length; ++t)
        for (Size i = 0; i < n; ++i)
            tick(i, t, gather(i, t), start ? edges[i].input[t] : Byte{});
    for (Index k = 0; k < last; ++k) {
        for (Size i = 0; i < n; ++i) {
            score[i] += alpaka::popcount(Bits(columns[i].positive[k]))
                      - alpaka::popcount(Bits(columns[i].negative[k]));
            tick(i, t, gather(i, t), 0);
        }
        ++t;
    }
    for (Size i = 0; i < n; ++i) {
        const Changes<Bits> tail{Bits(columns[i].positive[last]), Bits(columns[i].negative[last])};
        score[i] += tail.sum(rows(i) - last * width);
    }
}

/**
 * Advance one panel of the pattern along the text. The panel starts at pattern byte `start`.
 * Lane zero returns the sum of the vertical differences in the last column of the panel.
 */
ALPAKA_FN_ACC ALPAKA_FN_INLINE int warp_panel(Acc auto const& acc, Packed pattern, Packed text, Index start,
                                               const Byte* bytes, Boundary edges) {
    constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>, panel = lanes * width;
    const Index lane = warp::getLaneIdx(acc);
    // The bytes of this and later blocks. Lanes beyond the pattern have none.
    const Index first = alpaka::math::min(start + lane * width, pattern.length);
    const Index remaining = pattern.length - first;
    auto masks = onAcc::declareSharedMdArray<Bits, uniqueId()>(acc, CVec<Index, lanes * 32>{});
    const Matches<lanes> table{&masks[lane]};
    table.prepare(bytes + pattern.offset + first, remaining);
    // A text of at most one panel goes to shared memory, between two runs of zero bytes: one byte for each lane.
    auto staged = onAcc::declareSharedMdArray<Byte, uniqueId()>(acc, CVec<Index, panel + 2 * lanes>{});
    const Byte* source = bytes + text.offset;
    if (text.length <= panel) {
        Byte* const local = &staged[0];
        for (Index i = lane; i < text.length + 2 * lanes; i += lanes)
            local[i] = i < lanes || i >= lanes + text.length ? Byte{0} : source[i - lanes];
        onAcc::syncBlockThreads(acc);
        source = local + lanes;
    }

    source -= lane; // Both the packed and the staged text have a full warp of leading zeros.

    auto column = Changes<Bits>::ascending();
    // The horizontal differences of the lane above. Their last row is the carry of this lane.
    // A difference of zero preserves the column of a lane that waits for its text.
    Carry<Bits> above{.not_positive = ~Bits{0}, .negative = 0};
    // The last lane with rows in this panel finishes `last` ticks after lane zero.
    const Index blocks = (pattern.length - start + width - 1) / width;
    const Index last = blocks >= lanes ? lanes - 1 : blocks - 1;
    auto tick = [&](Index t, bool commit) {
        // Before and after its text, a lane reads a zero byte of the padding. It matches no pattern byte.
        const Bits matches = table[source[t]];
        // Lane zero takes the carry of the panel above. The first panel has the first row of the matrix there.
        const auto& edge = Carry<Bits>::unpacked(start && lane == 0 && t < text.length ? edges.input[t] : 0);
        const Carry<Bits> carry = lane ? above.last() : edge;
        // Every lane must continue the shuffles after it finishes its own text. It then commits no change.
        advance(column, matches, carry,
                [&](const Carry<Bits>& across) {
                    above = {warp::shflUp(acc, whole, across.not_positive, 1u),
                             warp::shflUp(acc, whole, across.negative, 1u)};
                    // The last lane writes the boundary for the next panel.
                    if (lane == lanes - 1 && t >= lane && start + panel < pattern.length)
                        edges.output[t - lane] = across.last().packed();
                },
                commit);
    };
    // Whole groups need no per-lane commit test. Only the remainder includes the drain.
    Index t = 0;
    for (; t + 32 <= text.length; t += 32) {
        #pragma unroll
        for (Index i = 0; i < 32; ++i) tick(t + i, true);
    }
    #pragma unroll 32
    for (; t < text.length + last; ++t) tick(t, t < text.length + lane);
    // Count the rows that the pattern has. The reduction gives the sum of the warp to lane zero.
    int delta = remaining ? column.sum(alpaka::math::min(remaining, Index{width})) : 0;
    return warp_sum(acc, delta);
}

/// Distances for one or more pairs of the same shape. A single panel
/// needs no boundary storage. A CPU job reuses its buffers across ranks.
template<class Word, Size n>
ALPAKA_FN_ACC ALPAKA_FN_INLINE std::array<long, n> scan(
    Acc auto const& acc, const std::array<Pair<Word>, n>& input, const Byte* bytes,
    Byte* boundaries, Index longest, Index slot) {
    constexpr Index panel = (host ? cpu_lanes : lanes_of<ALPAKA_TYPEOF(acc)>) * width;
    const auto& [pattern, text] = input[0];
    std::array<long, n> score;
    score.fill(text.length);
    if (!pattern.length || !text.length) {
        score.fill(pattern.length + text.length);
        return score;
    }
    // The distance from a run is max(lengths) minus the number of usable matches.
    if constexpr (n == 1) {
        if (pattern.uniform || text.uniform) {
            const auto& run = text.uniform ? text : pattern;
            const auto& other = text.uniform ? pattern : text;
            const Byte c = bytes[run.offset];
            Index hits = 0;
            for (Index i = warp::getLaneIdx(acc); i < other.length; i += lanes_of<ALPAKA_TYPEOF(acc)>)
                hits += bytes[other.offset + i] == c;
            return {std::max(pattern.length, text.length) - std::min(run.length, warp_sum(acc, hits))};
        }
    }
    auto add = [&](Index start, const std::array<Boundary, n>& edges) {
        if constexpr (host)
            with_lanes(pattern.length - start, [&]<Index lanes>() {
                vector_panel<lanes>(input, start, bytes, edges, score);
            });
        else
            score[0] += warp_panel(acc, pattern, text, start, bytes, edges[0]);
    };
    if (pattern.length <= panel) {
        add(0, {});
        return score;
    }
    std::array<Boundary, n> edges;
    for (Size i = 0; i < n; ++i) {
        Byte* p = boundaries + 2 * (Size{slot} + i) * longest;
        edges[i] = {p, p + longest};
    }
    for (Index start = 0; start < pattern.length; start += panel) {
        add(start, edges);
        onAcc::syncBlockThreads(acc);
        for (auto& edge : edges) std::swap(edge.input, edge.output);
    }
    return score;
}

/// A buffer that persists between calls and grows when a call needs more elements.
/// Each lambda expression has its own type, so each place that calls this function has its own buffer.
auto& persistent(Size size, auto&& allocate) {
    static auto buffer = allocate(std::max<Size>(size, 1));
    if (static_cast<Size>(buffer.getExtents().x()) < size) buffer = allocate(size);
    return buffer;
}

/// CPU workers reuse one set of masks per input word. Each panel has
/// the same 32 rows as a GPU table, with a CPU vector for each row.
void prepare(const auto& device, std::span<HostWord> words, const Byte* bytes) {
    Size blocks = 0;
    for (const auto& word : words) blocks += divCeil(word.length, width);
    // Rounding the last panel to a power of two uses fewer than twice the live blocks.
    auto& masks = persistent(2 * blocks * 32, [&](Size n) { return onHost::alloc<Bits>(device, n); });
    Bits* cursor = masks.data();
    for (auto& word : words) {
        const Byte* p = bytes + word.offset;
        if (word.uniform) continue;
        word.masks = cursor;
        for (Index start = 0; start < word.length; start += cpu_lanes * width) {
            const Index live = std::min(word.length - start, cpu_lanes * width);
            with_lanes(live, [&]<Index lanes>() {
                for (Index k = 0; k < lanes; ++k) {
                    const Index first = std::min(live, k * width);
                    Matches<lanes>{cursor + k}.prepare(p + start + first, live - first);
                }
                cursor += 32 * lanes;
            });
        }
    }
}

/// The pair a < b of the given rank in the order (0,1), (0,2), (1,2), (0,3), … .
ALPAKA_FN_ACC ALPAKA_FN_INLINE std::pair<Index, Index> unrank(Index rank) {
    // b(b − 1)/2 ≤ rank < b(b + 1)/2. For b ≤ 65,535 the root is within
    // 0.6 of b (except rank zero), so even a float leaves just two candidates.
    Index b = static_cast<Index>(alpaka::math::sqrt(2.0f * rank)) + 1;
    if (Size{b} * (b - 1) / 2 > rank) --b;
    return {rank - b * (b - 1) / 2, b};
}

/// A GPU block has exactly one warp, comparing one pair. CPU jobs take strided ranks so the
/// longest pairs are not all assigned to the same worker.
struct Compare {
#ifdef _OPENMP
    static constexpr auto ompSchedule = OmpSchedule::dynamicBlocks;
#endif

    template<class Word>
    ALPAKA_FN_ACC void operator()(Acc auto const& acc, const Word* words, Index count, const Byte* bytes,
                                  long* output, Byte* boundaries, Index longest) const {
        const Index slot = acc[layer::block].idx().x();
        auto get = [&](Index rank) {
            const auto [a, b] = unrank(rank);
            // On a CPU, fewer ticks outweigh writing intermediate boundaries.
            const bool keep = host || words[a].length <= lanes_of<ALPAKA_TYPEOF(acc)> * width;
            return keep ? Pair<Word>{words[a], words[b]} : Pair<Word>{words[b], words[a]};
        };
        auto run = [&]<Size n>(const std::array<Pair<Word>, n>& batch, Index first) {
            const auto score = scan(acc, batch, bytes, boundaries, longest, first);
            if (warp::getLaneIdx(acc) == 0) {
                for (Size k = 0; k < n; ++k) {
                    const auto [i, j] = std::minmax(batch[k].pattern.original, batch[k].text.original);
                    output[triangle(count, i, j)] = score[k];
                }
            }
        };
        const Index first = streams * slot;
        for (Index rank = first; rank < pairs(count); rank += streams * cpu_jobs) {
            const auto a = get(rank);
            if constexpr (streams == 2) {
                if (rank + 1 < pairs(count)) {
                    const auto b = get(rank + 1);
                    if (a.text.length && a.text.length == b.text.length &&
                        divCeil(a.pattern.length, width) == divCeil(b.pattern.length, width) &&
                        !a.pattern.uniform && !b.pattern.uniform && !a.text.uniform && !b.text.uniform) {
                        run(std::array{a, b}, first);
                        continue;
                    }
                    run(std::array{b}, first + 1);
                }
            }
            run(std::array{a}, first);
            if constexpr (!host) break;
        }
    }
};

/// Pack and rank once per call. GPU threads stage their own masks; a CPU
/// worker reads a table shared with the other pairs of the same word.
template<class Word = std::conditional_t<host, HostWord, Packed>>
void all_pairs(char** input, Index count, long* output) {
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue([] {
        if constexpr (host) return queueKind::blocking;
        else return queueKind::nonBlocking;
    }());
    static const Index physical = device.getDeviceProperties().warpSize;
    static const Index lanes = host ? cpu_lanes : physical;
    const std::vector<Text> list(input, input + count);
    const Size table = count * sizeof(Word);
    Size bytes = table + lanes, tall = 0, longest = 0;
    for (Text word : list) {
        bytes += lanes + word.size();
        tall += word.size() > lanes * width;
        longest = std::max(longest, word.size());
    }
    const Index jobs = host ? std::min<Size>(cpu_jobs, divCeil(pairs(count), Size{streams}))
                            : pairs(count);
    // Only pairs of two tall words cross a GPU panel. They have the first ranks.
    // CPU jobs keep the longer pattern and reuse their own boundary buffers.
    const Size slots = host && tall ? streams * jobs : pairs(tall);
    auto& boundaries = persistent(2 * slots * longest, [](Size n) { return onHost::alloc<Byte>(device, n); });
    auto& packed = persistent(bytes, [](Size n) { return onHost::allocMapped<Byte>(device, n); });
    Word* words = new (packed.data()) Word[count];
    Byte* cursor = packed.data() + table;
    for (Index i = 0; i < count; ++i) {
        cursor = std::fill_n(cursor, lanes, Byte{0});
        const Text word = list[i];
        const bool uniform = !word.empty() &&
            std::all_of(word.begin() + 1, word.end(), [&](char c) { return c == word[0]; });
        static_cast<Packed&>(words[i]) = {i, static_cast<Index>(word.size()),
                                          static_cast<Index>(cursor - packed.data()), uniform};
        cursor = std::ranges::copy(word, cursor).out;
    }
    std::fill_n(cursor, lanes, Byte{0});
    std::ranges::sort(std::span{words, count}, std::ranges::greater{}, &Packed::length);
    auto launch = [&](const Byte* data, long* result) {
        queue.enqueue(onHost::ThreadSpec{Vec{jobs}, Vec{physical}, executor},
                      KernelBundle{Compare{}, reinterpret_cast<const Word*>(data), count, data,
                                   result, boundaries.data(), static_cast<Index>(longest)});
        onHost::wait(queue);
    };
    if constexpr (host) {
        prepare(device, std::span{words, count}, packed.data());
        launch(packed.data(), output);
    } else {
        auto& copy = persistent(bytes, [](Size n) { return onHost::alloc<Byte>(device, n); });
        auto& scores = persistent(pairs(count), [](Size n) { return onHost::allocMapped<long>(device, n); });
        onHost::memcpy(queue, copy, packed, bytes);
        launch(copy.data(), scores.data());
        std::copy_n(scores.data(), pairs(count), output);
    }
}

} // namespace

// The result of bddicken/languages. The caller frees the distance array first, then the result.
struct distances_result_t {
    long* distances;
    int count;
};

extern "C" distances_result_t* distances(char** words, int count) noexcept {
    const int total = static_cast<int>(pairs(static_cast<Size>(count)));
    auto* result = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    *result = {static_cast<long*>(std::malloc(sizeof(long) * total)), total};
    if (total == 0) return result;
    all_pairs(words, static_cast<Index>(count), result->distances);
    return result;
}
