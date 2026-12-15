/**
 * Exact byte Levenshtein distances for all pairs of a list of words: the blocks of a pattern across the lanes.
 *
 * This file holds one of the two placements of levenshtein.cpp alone, as that file has it.
 * Myers (1999) keeps a column of the edit matrix as bit vectors: one block holds 32 rows of a pattern.
 * The blocks of a pattern form a chain: each block needs the carry of the block above it.
 * The lanes of a warp hold the blocks of one pattern, one text byte apart. A warp compares one pair.
 * A warp of a GPU has 32 lanes. A warp of a CPU backend of alpaka has one lane.
 *
 * Headers: https://github.com/electric-sheeple/alpaka/tree/integration/levenshtein (516a0d29b)
 * Build: CMakeLists.txt of the repository with -DLEV_SOURCE=experiments/forms/blocks_across_lanes.cpp.
 */
#include <alpaka/alpaka.hpp>
#include <alpaka/intrinsic.hpp>
#include <alpaka/onAcc/warp.hpp>

#include <algorithm>
#include <array>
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

constexpr Size pairs(Size count) { return count * (count - 1) / 2; }

/// The position of the pair i < j in the result: (0,1), (0,2), …, (1,2), … .
template<std::unsigned_integral T>
ALPAKA_FN_HOST_ACC constexpr T triangle(T count, T i, T j) {
    return i * (2 * count - 1 - i) / 2 + j - i - 1;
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
using Bits = std::uint32_t;
constexpr Index width = std::numeric_limits<Bits>::digits; ///< The pattern bytes of a block.
/// The lanes of a warp of the accelerator.
template<Acc T_Acc>
constexpr Index lanes_of = T_Acc::getWarpSize();
/**
 * The most warps of a thread block. An executor with smaller thread blocks gets fewer.
 * One warp is the fastest on a TITAN RTX and on an RTX 2000E Ada: four warps take 3 % and 12 % more time there.
 * Four warps are the fastest on a GB10, by 1 %. Eight warps are slower on all three.
 */
#ifndef LEV_WARPS_PER_BLOCK
#define LEV_WARPS_PER_BLOCK 1
#endif
constexpr Index most_warps = LEV_WARPS_PER_BLOCK;

/// A word in the packed list. The device reads its bytes at `offset`.
struct Packed {
    Index original; ///< The position in the input.
    Index length;
    Index offset;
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

    ALPAKA_FN_ACC Bits& low(Byte c) const { return column[(c % 16) * workers]; }
    ALPAKA_FN_ACC Bits& high(Byte c) const { return column[(16 + c / 16) * workers]; }

    ALPAKA_FN_ACC void prepare(const Byte* pattern, Index length) const {
        for (Index i = 0; i < 32; ++i) column[i * workers] = 0;
        for (Index i = 0; i < width && i < length; ++i) {
            const Byte c = pattern[i];
            low(c) |= Bits{1} << i;
            high(c) |= Bits{1} << i;
        }
    }

    ALPAKA_FN_ACC Bits operator[](Byte c) const { return low(c) & high(c); }
};

/// The horizontal differences between two panels: one packed carry for each text byte.
/// The input and the output are distinct buffers. A barrier of the thread block separates consecutive panels.
struct Boundary {
    Byte* input;
    Byte* output;
};

/**
 * Advance one panel of the pattern along the text. The panel starts at pattern byte `start`.
 * Lane zero returns the sum of the vertical differences in the last column of the panel.
 */
ALPAKA_FN_ACC ALPAKA_FN_INLINE int differences(Acc auto const& acc, Packed pattern, Packed text, Index start,
                                               const Byte* bytes, Boundary edges) {
    constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>, panel = lanes * width, workers = most_warps * lanes;
    const Index lane = warp::getLaneIdx(acc);
    // The pattern bytes of this lane and of the lanes below it. A lane below the pattern has none.
    const Index first = alpaka::math::min(start + lane * width, pattern.length);
    const Index remaining = pattern.length - first;
    auto masks = onAcc::declareSharedMdArray<Bits, uniqueId()>(acc, CVec<Index, workers * 32>{});
    const Matches<workers> table{&masks[acc[layer::thread].idx().x()]};
    table.prepare(bytes + pattern.offset + first, remaining);
    // A text of at most one panel goes to shared memory, between two runs of zero bytes: one byte for each lane.
    // A tick then reads no global memory: 65.0 µs instead of 72.0 µs on a TITAN RTX, 68.5 µs instead of 74.2 µs
    // on an RTX 2000E Ada. The barrier stands in the branch: after the branch, the TITAN RTX loses the gain.
    auto staged = onAcc::declareSharedMdArray<Byte, uniqueId()>(acc, CVec<Index, most_warps * (panel + 2 * lanes)>{});
    const Byte* source = bytes + text.offset;
    if (text.length <= panel) {
        Byte* const local = &staged[warp::getWarpIdx(acc) * (panel + 2 * lanes)];
        for (Index i = lane; i < text.length + 2 * lanes; i += lanes)
            local[i] = i < lanes || i >= lanes + text.length ? Byte{0} : source[i - lanes];
        onAcc::syncBlockThreads(acc);
        source = local + lanes;
    }

    auto column = Changes<Bits>::ascending();
    // The horizontal differences of the lane above. Their last row is the carry of this lane.
    // The first values are a difference of zero. It preserves the column of a lane that waits for its text.
    Carry<Bits> above{.not_positive = ~Bits{0}, .negative = 0};
    // The last lane with rows in this panel finishes `last` ticks after lane zero.
    const Index blocks = (pattern.length - start + width - 1) / width;
    const Index last = blocks >= lanes ? lanes - 1 : blocks - 1;
    // Without this request, the 72 words of the benchmark take 36% longer.
    #pragma unroll 64
    for (Index t = 0; t < text.length + last; ++t) {
        // Before and after its text, a lane reads a zero byte of the padding. It matches no pattern byte.
        const Bits matches = table[source[static_cast<int>(t) - static_cast<int>(lane)]];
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
                t < text.length + lane);
    }
    // Count the rows that the pattern has. The reduction gives the sum of the warp to lane zero.
    int delta = remaining ? column.sum(alpaka::math::min(remaining, Index{width})) : 0;
    for (Index step = lanes / 2; step; step /= 2)
        delta += warp::shflDown(acc, whole, delta, step);
    return delta;
}

/// The distance of one pair. A pattern that fits in one panel needs no boundary storage.
ALPAKA_FN_ACC ALPAKA_FN_INLINE long distance(Acc auto const& acc, Packed longer, Packed shorter, const Byte* bytes,
                                            Byte* boundaries, Index longest, Index pair) {
    constexpr Index panel = lanes_of<ALPAKA_TYPEOF(acc)> * width;
    if (!shorter.length) return longer.length;
    // The longer word is the pattern if one panel holds it. The shorter text then gives fewer ticks.
    const bool fits = longer.length <= panel;
    const Packed pattern = fits ? longer : shorter;
    const Packed text = fits ? shorter : longer;
    // The last column starts with the text length in the first row of the matrix.
    long score = text.length;
    if (pattern.length <= panel) return score + differences(acc, pattern, text, 0, bytes, {});

    // Both words are tall. The pairs of tall words have the first ranks, so the rank selects the two buffers.
    boundaries += 2 * Size{pair} * longest;
    Boundary edges{boundaries, boundaries + longest};
    for (Index start = 0; start < pattern.length; start += panel) {
        score += differences(acc, pattern, text, start, bytes, edges);
        onAcc::syncBlockThreads(acc);
        edges = {edges.output, edges.input};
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

/// The pair a < b of the given rank in the order (0,1), (0,2), (1,2), (0,3), … .
ALPAKA_FN_ACC ALPAKA_FN_INLINE std::pair<Index, Index> unrank(Index rank) {
    // b(b − 1)/2 ≤ rank < b(b + 1)/2. The square root leaves two candidates for b.
    Index b = static_cast<Index>(alpaka::math::sqrt(2.0 * rank)) + 1;
    if (Size{b} * (b - 1) / 2 > rank) --b;
    return {rank - b * (b - 1) / 2, b};
}

/// Each warp compares one pair. The words are in order of decreasing length, so the first ranks hold the longest.
struct Compare {
    ALPAKA_FN_ACC void operator()(Acc auto const& acc, const Packed* words, Index count, const Byte* bytes,
                                  long* output, Byte* boundaries, Index longest) const {
        const Index pair = acc[layer::block].idx().x() * warp::getNumWarps(acc) + warp::getWarpIdx(acc);
        if (pair >= pairs(count)) return;
        const auto [a, b] = unrank(pair);
        const Packed longer = words[a], shorter = words[b];
        const long score = distance(acc, longer, shorter, bytes, boundaries, longest, pair);
        if (warp::getLaneIdx(acc) == 0) {
            // The output has the order of the input: (0,1), (0,2), …, (1,2), … .
            const auto [i, j] = std::minmax(longer.original, shorter.original);
            output[triangle(count, i, j)] = score;
        }
    }
};

/// Pack the words for the device, compare all their pairs in one kernel and copy the scores.
/// The device gets every word: a preparation on the host costs more time than the pairs that it removes.
void all_pairs(char** input, Index count, long* output) {
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue();
    static const Index lanes = device.getDeviceProperties().warpSize;
    static const Index block_warps = std::min(
        most_warps, onHost::getMaxThreadsPerBlock(getApi(backend), getDeviceKind(backend), executor) / lanes);
    // Each view measures its word once. A word above one panel is tall.
    const std::vector<Text> list(input, input + count);
    const Size table = count * sizeof(Packed);
    Size bytes = table + lanes, tall = 0, longest = 0;
    for (Text word : list) {
        bytes += lanes + word.size();
        tall += word.size() > lanes * width;
        longest = std::max(longest, word.size());
    }
    // The device gets one copy of the packed list and writes the scores to mapped host memory.
    // Each further transfer is a launch, and a device reads its own memory faster than mapped host memory.
    auto& packed = persistent(bytes, [](Size n) { return onHost::allocMapped<Byte>(device, n); });
    auto& copy = persistent(bytes, [](Size n) { return onHost::alloc<Byte>(device, n); });
    auto& scores = persistent(pairs(count), [](Size n) { return onHost::allocMapped<long>(device, n); });
    // Two buffers for each pair of tall words.
    auto& boundaries = persistent(2 * pairs(tall) * longest, [](Size n) { return onHost::alloc<Byte>(device, n); });

    // The layout is the descriptors of the words, then zeros, word, zeros, word, …, zeros: one zero byte for each lane.
    Packed* words = new (packed.data()) Packed[count];
    Byte* cursor = packed.data() + table;
    for (Index i = 0; i < count; ++i) {
        cursor = std::fill_n(cursor, lanes, Byte{0});
        words[i] = {i, static_cast<Index>(list[i].size()), static_cast<Index>(cursor - packed.data())};
        cursor = std::ranges::copy(list[i], cursor).out;
    }
    std::fill_n(cursor, lanes, Byte{0});
    // The first ranks hold the longest words.
    std::ranges::sort(std::span{words, count}, std::ranges::greater{}, &Packed::length);
    onHost::memcpy(queue, copy, packed, bytes);
    // A text above one panel passes no barrier at its start, and a pair of two tall words has a barrier between
    // its panels. The warps of a thread block must pass the same barriers, so a tall word gives each warp its own block.
    const Index per_block = tall ? 1 : block_warps;
    const Index thread_blocks = divCeil(static_cast<Index>(pairs(count)), per_block);
    queue.enqueue(onHost::ThreadSpec{Vec{thread_blocks}, Vec{lanes * per_block}, executor},
                  KernelBundle{Compare{}, reinterpret_cast<const Packed*>(copy.data()), count, copy.data(),
                               scores.data(), boundaries.data(),
                               static_cast<Index>(longest)});
    onHost::wait(queue);
    std::copy_n(scores.data(), pairs(count), output);
}

} // namespace

// The result of bddicken/languages. The caller frees the distance array first, then the result.
struct distances_result_t {
    long* distances;
    int count;
};

extern "C" distances_result_t* distances(char** words, int count) noexcept {
    const int pairs = count * (count - 1) / 2;
    auto* result = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    *result = {static_cast<long*>(std::malloc(sizeof(long) * pairs)), pairs};
    if (pairs == 0) return result;
    all_pairs(words, static_cast<Index>(count), result->distances);
    return result;
}
