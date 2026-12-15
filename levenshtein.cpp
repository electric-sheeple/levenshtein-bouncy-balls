// CPU changes from myers-fast.cpp: the SIMD pack width and pruning-check
// interval are derived from the Alpaka host architecture properties.
/**
 * Exact byte Levenshtein distances for all pairs of a list of words, on a GPU or on a CPU.
 *
 * Myers (1999) keeps a column of the edit matrix as bit vectors: one block holds 32 or 64 rows of a pattern.
 * A text byte advances a block with one addition and a few logical operations. `advance` states this update once.
 *
 * The algorithm has two parallel dimensions. The patterns of a text are independent of each other.
 * The blocks of a pattern form a chain: each block needs the carry of the block above it.
 * A backend has lanes that advance in step: the threads of a warp on a GPU, the lanes of a SIMD pack on a CPU.
 * The backend decides which dimension goes across its lanes.
 * - A GPU thread is slow alone. The blocks of a pattern go across the lanes of a warp, one text byte apart (`warps`).
 * - A CPU thread is fast alone. The patterns of a text go across the lanes of a pack, and the blocks of a pattern
 *   stay in a loop. The texts go across the threads of the executor (`packs`).
 *
 * Headers: https://github.com/electric-sheeple/alpaka/tree/integration/levenshtein (516a0d29b)
 * Build: a CMake file with add_subdirectory(<alpaka>), add_library(levenshtein STATIC levenshtein.cpp),
 * target_link_libraries(levenshtein PRIVATE alpaka::alpaka) and alpaka_finalize(levenshtein) gives the library.
 * The alpaka options select the backend. For a GPU: -Dalpaka_DEP_CUDA=ON -Dalpaka_HOST_Cpu=OFF -Dalpaka_HOST_NumaCpu=OFF.
 * The races, their harness and the results: https://github.com/electric-sheeple/levenshtein-bouncy-balls
 */
#include "backendRegistry.hpp"

#include <alpaka/alpaka.hpp>
#include <alpaka/intrinsic.hpp>
#include <alpaka/onAcc/warp.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace alpaka;
using namespace lev::alpaka;
using onAcc::concepts::Acc;
using Text = std::string_view;
using Byte = unsigned char;
using Index = std::uint32_t;
using Size = std::size_t;

constexpr Size pairs(Size count) { return count * (count - 1) / 2; }

/// The position of the pair i < j in the result: (0,1), (0,2), …, (1,2), … .
template<std::unsigned_integral T>
ALPAKA_FN_HOST_ACC constexpr T triangle(T count, T i, T j) {
    return i * (2 * count - 1 - i) / 2 + j - i - 1;
}

/// The complement of a set of rows in each lane of a pack. alpaka::Simd has no operator ~.
template<alpaka::concepts::Simd V>
constexpr auto operator~(const V& rows) {
    return rows ^ std::numeric_limits<alpaka::GetValueType_t<V>>::max();
}

/**
 * Adjacent cells of the matrix differ by −1, 0 or +1. Sets of rows hold the differences of a block, with one bit for
 * each row. V holds one block for each lane: a pack on a CPU, the scalar of one thread on a GPU.
 * `Changes` holds the vertical differences x of a column: the rows with x = +1 and the rows with x = −1.
 */
template<class V>
struct Changes {
    using Block = alpaka::GetValueType_t<V>;
    V positive, negative;

    /// Every row has +1: the first column of the matrix holds 0, 1, 2, … .
    static constexpr Changes ascending() { return {~V{}, V{}}; }
    /// One lane of a pack.
    constexpr Changes<Block> lane(std::size_t index) const { return {positive[index], negative[index]}; }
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

/// No exchange between the two halves of an update.
struct Nothing {
    constexpr void operator()(const auto&) const {}
};

/**
 * Advance one block by one text byte: the update of Myers (1999), which both placements state through this function.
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
template<class V, class Between = Nothing>
ALPAKA_FN_INLINE constexpr Carry<V> advance(Changes<V>& column, const V& matches, const Carry<V>& carry,
                                                   Between&& between = {}, bool commit = true) {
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

/**
 * The blocks of a pattern across the lanes of a warp. One warp compares one pair.
 * Lane k processes text byte t − k at tick t. A shuffle then gives its horizontal differences to lane k + 1.
 * The warp holds a panel of 32 pattern bytes for each lane. The next panel takes the horizontal differences of the last lane.
 * The wavefront of a warp follows SandSnip3r: https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af
 */
namespace warps {

namespace warp = alpaka::onAcc::warp;
constexpr auto whole = warp::participation::wholeWarp;
using Bits = std::uint32_t;
constexpr Index width = std::numeric_limits<Bits>::digits; ///< The pattern bytes of a block.
/// The lanes of a warp of the accelerator.
template<Acc T_Acc>
constexpr Index lanes_of = T_Acc::getWarpSize();
#ifndef LEV_WARPS_PER_BLOCK
#define LEV_WARPS_PER_BLOCK 1
#endif
constexpr Size max_warps_per_block = std::max(Size{1}, Size{LEV_WARPS_PER_BLOCK});

/// Choose a frame specification from the device properties.
/// On the host each text is one frame item. On the GPU one warp compares one pair; spread the
/// warps over a few blocks per multiprocessor, capped by LEV_WARPS_PER_BLOCK, with one warp
/// per block for tall words.
inline auto makeFrameSpec(auto const& device, Size count, bool oneWarpPerBlock, auto executor) {
    auto const props = device.getDeviceProperties();
    Size const warpSize = std::max(Size{1}, Size(props.warpSize));
    if (warpSize == 1) return onHost::FrameSpec{Vec{count}, Vec{Size{1}}, executor};
    constexpr Size blocksPerMultiProcessor = 2;
    Size const maskWords = warpSize <= 32 ? 128 : 32;
    Size const panel = warpSize * width;
    Size const sharedPerWarp = warpSize * maskWords * sizeof(Bits) + panel + 2 * warpSize;
    Size const sharedWarps = props.sharedMemPerBlockBytes
        ? std::max(Size{1}, Size(props.sharedMemPerBlockBytes) / std::max(Size{1}, sharedPerWarp))
        : std::numeric_limits<Size>::max();
    Size const workers = std::max(Size{1}, Size(props.multiProcessorCount));
    Size const maxWarps = std::min(
        {std::max(Size{1}, Size(props.maxThreadsPerBlock) / warpSize), sharedWarps, max_warps_per_block});
    Size const warpsPerBlock = oneWarpPerBlock
        ? Size{1}
        : std::clamp(divCeil(count, workers * blocksPerMultiProcessor), Size{1}, maxWarps);
    return onHost::FrameSpec{Vec{divCeil(count, warpsPerBlock)}, Vec{warpsPerBlock * warpSize}, executor};
}

/// A word in the packed list. The device reads its bytes at `offset`.
struct Packed {
    Index original; ///< The position in the input.
    Index length;
    Index offset;
};

/**
 * The match masks of one block in multidimensional shared memory.
 * The second index is a thread slot, so the masks of a thread are a column and lane k uses only bank k.
 * The static extents turn the stride into a constant and avoid a runtime index multiplication.
 * A single table of the used alphabet costs one load; with 64 lanes the two 16-mask tables cost two loads.
 */
template<std::uint32_t T_Alphabet, bool T_Direct, class T_Table>
struct Matches {
    mutable T_Table table;
    std::uint32_t slot;

    static constexpr Index words = T_Direct ? T_Alphabet : 32;

    constexpr Bits& at(Index c) const { return table[Vec{static_cast<std::uint32_t>(c), slot}]; }

    constexpr void prepare(const Byte* pattern, Index length) const {
        for (Index i = 0; i < words; ++i) at(i) = 0;
        for (Index i = 0; i < width && i < length; ++i) {
            const Byte c = pattern[i];
            if constexpr (T_Direct)
                at(c) |= Bits{1} << i;
            else {
                at(c % 16) |= Bits{1} << i;
                at(16 + c / 16) |= Bits{1} << i;
            }
        }
    }

    constexpr Bits operator[](Byte c) const {
        if constexpr (T_Direct)
            return at(c);
        else
            return at(c % 16) & at(16 + c / 16);
    }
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
template<std::uint32_t T_Alphabet>
ALPAKA_FN_ACC ALPAKA_FN_INLINE int differences(Acc auto const& acc, Packed pattern, Packed text, Index start,
                                               const Byte* bytes, Boundary edges) {
    constexpr Index lanes = lanes_of<ALPAKA_TYPEOF(acc)>, panel = lanes * width;
    const Index lane = warp::getLaneIdx(acc);
    // The pattern bytes of this lane and of the lanes below it. A lane below the pattern has none.
    const Index first = alpaka::math::min(start + lane * width, pattern.length);
    const Index remaining = pattern.length - first;
    constexpr bool direct = lanes <= 32 && !std::is_same_v<ALPAKA_TYPEOF(acc.getDeviceKind()), deviceKind::IntelGpu>;
    constexpr auto dims = CVec<std::uint32_t, direct ? T_Alphabet : 32u,
                               static_cast<std::uint32_t>(max_warps_per_block * lanes)>{};
    auto masks = onAcc::declareSharedMdArray<Bits, uniqueId()>(acc, dims);
    const Matches<T_Alphabet, direct, ALPAKA_TYPEOF(masks)> table{
        masks, static_cast<std::uint32_t>(acc[layer::thread].idx().x())};
    table.prepare(bytes + pattern.offset + first, remaining);
    // A text of at most one panel goes to shared memory, between two runs of zero bytes: one byte for each lane.
    // A tick then reads no global memory: 65.0 µs instead of 72.0 µs on a TITAN RTX, 68.5 µs instead of 74.2 µs
    // on an RTX 2000E Ada. The barrier stands in the branch: after the branch, the TITAN RTX loses the gain.
    Byte* const staged = onAcc::getDynSharedMem<Byte>(acc);
    const Byte* source = bytes + text.offset;
    if (text.length <= panel) {
        Byte* const local = staged + warp::getWarpIdx(acc) * (panel + 2 * lanes);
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
    if (start == 0 && pattern.length <= panel && text.length >= lanes) {
        const Carry<Bits> zero{};
        auto exchange = [&](const Carry<Bits>& across) {
            above = {warp::shflUp(acc, whole, across.not_positive, 1u),
                     warp::shflUp(acc, whole, across.negative, 1u)};
        };
        auto step = [&](const Bits& matches) {
            const Carry<Bits> carry = lane ? above.last() : zero;
            advance(column, matches, carry, exchange, true);
        };
        for (Index t = 0; t < lanes; ++t)
            step(table[source[static_cast<int>(t) - static_cast<int>(lane)]]);
        Bits matches = table[source[static_cast<int>(lanes) - static_cast<int>(lane)]];
        #pragma unroll 4
        for (Index t = lanes; t < text.length; ++t) {
            const Bits next = table[source[static_cast<int>(t + 1) - static_cast<int>(lane)]];
            step(matches);
            matches = next;
        }
        for (Index s = 0; s < last; ++s) {
            const Index t = text.length + s;
            const Bits next = table[source[static_cast<int>(t) - static_cast<int>(lane)]];
            const Carry<Bits> carry = lane ? above.last() : zero;
            advance(column, next, carry, exchange, s < lane);
        }
    } else {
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
    }
    // Count the rows that the pattern has. The reduction gives the sum of the warp to lane zero.
    int delta = remaining ? column.sum(alpaka::math::min(remaining, Index{width})) : 0;
    for (Index step = lanes / 2; step; step /= 2)
        delta += warp::shflDown(acc, whole, delta, step);
    return delta;
}

/// The distance of one pair. A pattern that fits in one panel needs no boundary storage.
template<std::uint32_t T_Alphabet>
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
    if (pattern.length <= panel) return score + differences<T_Alphabet>(acc, pattern, text, 0, bytes, {});

    // Both words are tall. The pairs of tall words have the first ranks, so the rank selects the two buffers.
    boundaries += 2 * Size{pair} * longest;
    Boundary edges{boundaries, boundaries + longest};
    for (Index start = 0; start < pattern.length; start += panel) {
        score += differences<T_Alphabet>(acc, pattern, text, start, bytes, edges);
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

ALPAKA_FN_ACC ALPAKA_FN_INLINE std::uint64_t integerSqrt(std::uint64_t value) {
    std::uint64_t result = 0;
    std::uint64_t bit = std::uint64_t{1} << 62;
    while (bit > value) bit >>= 2;
    while (bit != 0) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
}

/// The pair a < b of the given rank in the order (0,1), (0,2), (1,2), (0,3), … .
ALPAKA_FN_ACC ALPAKA_FN_INLINE std::pair<Index, Index> unrank(Index rank) {
    // b(b − 1)/2 ≤ rank < b(b + 1)/2. The integer square root avoids device fp64.
    Index b = static_cast<Index>(integerSqrt(std::uint64_t{2} * rank)) + 1;
    if (Size{b} * (b - 1) / 2 > rank) --b;
    return {rank - b * (b - 1) / 2, b};
}

/// Each warp compares one pair. The words are in order of decreasing length, so the first ranks hold the longest.
template<std::uint32_t T_Alphabet>
struct Compare {
    std::uint32_t dynSharedMemBytes = 0;

    ALPAKA_FN_ACC void operator()(Acc auto const& acc, const Packed* words, Index count, const Byte* bytes,
                                  long* output, Byte* boundaries, Index longest, Size kernelPairs) const {
        const Size pairCount = pairs(count);
        for (auto idx : onAcc::makeIdxMap(acc, onAcc::worker::linearWarpsInGrid, IdxRange{kernelPairs})) {
            const Size pairIndex = static_cast<Size>(idx.x());
            const bool valid = pairIndex < pairCount;
            const Index pair = static_cast<Index>(valid ? pairIndex : 0);
            const auto [a, b] = unrank(pair);
            const Packed longer = words[a], shorter = words[b];
            const long score = distance<T_Alphabet>(acc, longer, shorter, bytes, boundaries, longest, pair);
            if (valid && warp::getLaneIdx(acc) == 0) {
                const auto [i, j] = std::minmax(longer.original, shorter.original);
                output[triangle(count, i, j)] = score;
            }
        }
    }
};

/// Pack the words for the device, compare all their pairs in one kernel and copy the scores.
template<std::size_t BackendIndex>
void run(alpaka::concepts::Executor auto executor, char** input, Index count, long* output) {
    constexpr auto backend = std::get<BackendIndex>(backends);
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue();
    static const Index lanes = device.getDeviceProperties().warpSize;
    static std::vector<Text> list;
    list.assign(input, input + count);
    constexpr bool compressed = getDeviceKind(backend) == deviceKind::nvidiaGpu;
    const Size table = count * sizeof(Packed);
    Size bytes = table + lanes, tall = 0, longest = 0;
    Byte minByte = 255, maxByte = 0;
    for (Text word : list) {
        bytes += lanes + word.size();
        tall += word.size() > lanes * width;
        longest = std::max(longest, word.size());
        if constexpr (compressed) {
            for (Byte c : word) {
                minByte = std::min(minByte, c);
                maxByte = std::max(maxByte, c);
            }
        } else {
            for (Byte c : word) maxByte = std::max(maxByte, c);
        }
    }
    const Index byteRange
        = compressed && maxByte >= minByte ? Index{maxByte} - Index{minByte} + 1 : 0;
    auto& packed = persistent(bytes, [](Size n) { return onHost::allocMapped<Byte>(device, n); });
    auto& copy = persistent(bytes, [](Size n) { return onHost::alloc<Byte>(device, n); });
    auto& scores = persistent(pairs(count), [](Size n) { return onHost::allocMapped<long>(device, n); });
    auto& boundaries = persistent(2 * pairs(tall) * longest, [](Size n) { return onHost::alloc<Byte>(device, n); });

    Packed* words = new (packed.data()) Packed[count];
    Byte* cursor = packed.data() + table;
    for (Index i = 0; i < count; ++i) {
        cursor = std::fill_n(cursor, lanes, Byte{0});
        words[i] = {i, static_cast<Index>(list[i].size()), static_cast<Index>(cursor - packed.data())};
        if constexpr (compressed)
            for (Byte c : list[i]) *cursor++ = static_cast<Byte>(c - minByte + 1);
        else
            cursor = std::ranges::copy(list[i], cursor).out;
    }
    std::fill_n(cursor, lanes, Byte{0});
    std::ranges::sort(std::span{words, count}, std::ranges::greater{}, &Packed::length);
    onHost::memcpy(queue, copy, packed, bytes);
    auto const spec = makeFrameSpec(device, pairs(count), tall != 0, executor);
    const Size frameWidth = static_cast<Size>(spec.getFrameExtents().product());
    const Size warpsPerBlock = frameWidth / lanes;
    const Size frames = static_cast<Size>(spec.getNumFrames().product());
    const Size panel = lanes * width;
    const Size staged = warpsPerBlock * (panel + 2 * lanes);
    const Size sharedBytes = staged;
    auto enqueue = [&](auto tag) {
        constexpr std::uint32_t Alphabet = decltype(tag)::value;
        queue.enqueue(spec,
                      KernelBundle{Compare<Alphabet>{static_cast<std::uint32_t>(sharedBytes)},
                                   reinterpret_cast<const Packed*>(copy.data()), count, copy.data(),
                                   scores.data(), boundaries.data(),
                                   static_cast<Index>(longest), frames * warpsPerBlock});
    };
    if constexpr (compressed) {
        if (byteRange < 32)
            enqueue(std::integral_constant<std::uint32_t, 32>{});
        else if (byteRange < 48)
            enqueue(std::integral_constant<std::uint32_t, 48>{});
        else if (byteRange < 64)
            enqueue(std::integral_constant<std::uint32_t, 64>{});
        else if (byteRange < 80)
            enqueue(std::integral_constant<std::uint32_t, 80>{});
        else if (byteRange < 96)
            enqueue(std::integral_constant<std::uint32_t, 96>{});
        else if (byteRange < 128)
            enqueue(std::integral_constant<std::uint32_t, 128>{});
        else
            enqueue(std::integral_constant<std::uint32_t, 256>{});
    } else if (maxByte < 128) {
        enqueue(std::integral_constant<std::uint32_t, 128>{});
    } else {
        enqueue(std::integral_constant<std::uint32_t, 256>{});
    }
    onHost::wait(queue);
    std::copy_n(scores.data(), pairs(count), output);
}
} // namespace warps

/**
 * The patterns of a text across the lanes of a SIMD pack. One scan of a text compares it with all patterns of the pack.
 *
 * 1. A word of one repeated byte needs no matrix. A count of that byte in the other word gives the distance.
 * 2. The other words form bands of equal block count, in order of length. A band has one table of match masks.
 * 3. Each text scans the bands that own its pairs, one pack of patterns at a time.
 *    One-block patterns need no carry. Patterns of six or more blocks update only the blocks
 *    that an optimal path can cross.
 *
 * The batch of patterns in the lanes of a pack and the bit selection in `advance` follow can1357:
 * https://gist.github.com/can1357/e3ed79b1e56221e1588f693117c8c3c9
 */
namespace packs {

using Bits = std::uint64_t;
constexpr Size block_bits = std::numeric_limits<Bits>::digits;
/// The scans have one instance for each number of blocks up to this limit. A longer pattern uses a loop.
constexpr Size max_height = 20;

constexpr unsigned cpu_cacheline_bytes = alpaka::getCachelineSize(alpaka::api::host, alpaka::deviceKind::cpu);
constexpr unsigned cpu_register_bytes = std::min(
    alpaka::getArchSimdWidth<std::uint8_t>(alpaka::api::host, alpaka::deviceKind::cpu),
    cpu_cacheline_bytes / 2);

template<std::unsigned_integral T>
constexpr unsigned lanes_of = std::min<unsigned>(
    alpaka::getArchSimdWidth<T>(alpaka::api::host, alpaka::deviceKind::cpu),
    cpu_register_bytes / sizeof(T));
constexpr unsigned native_width = lanes_of<Bits>;
/// Eight lanes can hold two independent groups of patterns without a second register.
constexpr bool wide = native_width >= 8;

constexpr Size blocks(Size length) noexcept { return divCeil(length, block_bits); }

/// All bytes are equal. This includes the empty word.
bool uniform(Text word) noexcept {
    return word.empty() || word.find_first_not_of(word.front()) == Text::npos;
}

/// Call visit(0) to visit(Count − 1). The fold gives each call a constant index, which a loop does not guarantee.
template<Size Count>
ALPAKA_FN_INLINE constexpr void each_index(std::invocable<Size> auto&& visit) noexcept {
    alpaka::apply([&](auto... i) ALPAKA_LAMBDA_INLINE { (visit(i), ...); },
                  alpaka::iotaCVec<Size, Count>());
}

template<alpaka::concepts::Simd Pack>
ALPAKA_FN_INLINE constexpr Pack load(const typename Pack::value_type* source) noexcept {
    Pack values;
    values.copyFrom(source, alpaka::AutoAligned{});
    return values;
}

/// A stream compares one text with a contiguous set of pattern lanes. `table` points to the first of these lanes.
struct Stream {
    const Bits* table;
    Text text;
};

/**
 * Advance `Height` blocks, from block `first`, by `Steps` text bytes. The carry passes down the blocks of a column.
 * Adjacent text positions have independent carries, so their updates overlap in time.
 * A table row holds `pitch` lanes. The rows of two bytes are `stride` lanes apart.
 */
template<Size Steps, Size Height, alpaka::concepts::Simd V, Size Streams>
ALPAKA_FN_INLINE constexpr void columns(std::array<Changes<V>, Height>& state,
                                     const std::array<Stream, Streams>& input,
                                     Size pitch, Size stride, Size first, Size position) noexcept {
    static_assert(V::width() % Streams == 0);
    constexpr Size lanes_per_text = V::width() / Streams;
    std::array<Carry<V>, Steps> carry{};
    std::array<std::array<const Bits*, Streams>, Steps> rows;
    for (Size i = 0; i < Steps; ++i)
        for (Size s = 0; s < Streams; ++s)
            rows[i][s] = input[s].table + std::uint8_t(input[s].text[position + i]) * stride;

    each_index<Height>([&](Size h) ALPAKA_LAMBDA_INLINE {
        const Size offset = (first + h) * pitch;
        for (Size i = 0; i < Steps; ++i) {
            const V matches([&](Size lane) ALPAKA_LAMBDA_INLINE {
                return rows[i][lane / lanes_per_text][offset + lane % lanes_per_text];
            });
            carry[i] = advance(state[h], matches, carry[i]);
        }
    });
}

/// The number of text bytes in one call of `columns`. The values come from measurements for each pack width.
template<alpaka::concepts::Simd V>
constexpr Size section_steps = V::width() == 1 ? 3 : V::width() == 2 ? 5 : V::width() >= 8 ? 1 : 2;

/// Keep the active blocks in a fixed-size array for the whole section of text.
template<Size Active, alpaka::concepts::Simd V, Size Streams>
ALPAKA_FN_INLINE constexpr void section(Changes<V>* output, const std::array<Stream, Streams>& input,
                                     Size pitch, Size stride, Size first, Size begin, Size count) noexcept {
    std::array<Changes<V>, Active> state;
    std::copy_n(output, Active, state.begin());
    for (Size i = 0; i < count; i += section_steps<V>)
        columns<section_steps<V>>(state, input, pitch, stride, first, begin + i);
    std::copy_n(state.begin(), Active, output);
}

/**
 * Scan the text, but update only the blocks that an optimal path can cross. Return the number of text bytes done.
 *
 * Let S(i,j) = i + j − distance(i,j). It never decreases along a row or column.
 * A path through (i,j) costs at least max(m − n + 2j, n − m + 2i) − S(i,j).
 * Compare each term with the cost max(m,n) of substitutions and the necessary length change.
 * Use the least restrictive limits over all pattern lengths m in the pack. The text length is n.
 */
template<alpaka::concepts::Simd V, Size Streams>
ALPAKA_FN_INLINE constexpr Size bounded(std::span<Changes<V>> state,
             const std::array<Stream, Streams>& input, Size pitch, Size shortest, Size longest) noexcept {
    constexpr auto by_height = []<Size... H>(std::index_sequence<H...>) {
        return std::array{&section<H + 1, V, Streams>...};
    }(std::make_index_sequence<max_height>{});
    const Size n = input.front().text.size();
    const Size top = n + (n - std::min(shortest, n));
    const Size bottom = longest + (longest - std::min(longest, n));
    using Savings = std::array<Size, V::width()>;
    const auto include = [&](Savings& savings, Size h) {
        for (Size lane = 0; lane < V::width(); ++lane)
            savings[lane] += block_bits - state[h].lane(lane).sum(block_bits);
    };

    // A completion by substitutions and the necessary length change improves the upper bound.
    // gap is the minimum excess of the pattern length over the text length in any lane.
    const Size gap = shortest - std::min(shortest, n);
    Size improvement = 0;
    Savings retired{};
    Size first = 0, end = 0;
    constexpr Size steps = section_steps<V>;
    constexpr Size interval = cpu_cacheline_bytes / 2; // Update the bounds once per section, not once per byte.
    Size j = 0;
    while (n - j >= steps) {
        const Size count = std::min(n - j, interval) / steps * steps;
        // Freeze a whole block only if every lane excludes its last row and all rows above it.
        while (first + 1 < state.size() && first < end) {
            auto next = retired;
            include(next, first);
            if (2 * j + improvement <= top + std::ranges::max(next)) break;
            retired = next;
            ++first;
        }

        // Probe the complete block nearest the diagonal that reaches the bottom right corner.
        // Through (i,j) the completion costs max(m + j, n + i) − S. Use the smallest saving.
        const Size probe = std::min(state.size() - 1, (j + gap + block_bits / 2) / block_bits);
        auto savings = retired;
        Size h = first;
        if (first < probe && probe <= end) {
            for (; h < probe; ++h) include(savings, h);
            const Size least = std::ranges::min(savings);
            const Size cost = std::max(j + gap, probe * block_bits) - gap;
            if (least > cost) improvement = std::max(improvement, least - cost);
        }
        if (end < state.size()) {
            for (; h < end; ++h) include(savings, h);
            // A path can save at most two more edits per text byte. New rows start with deletions.
            const Size last = count + (bottom - improvement + std::ranges::max(savings)) / 2;
            end = std::clamp(blocks(last), end, state.size());
        }
        by_height[end - first - 1](state.data() + first, input, pitch, state.size() * pitch, first, j, count);
        j += count;
    }
    return j;
}

/// Scan one or two texts of equal length against packs of `Width` lanes in total. Return the last column.
template<Size Height, unsigned Width, Size Streams>
ALPAKA_FN_INLINE constexpr auto scan(const std::array<Stream, Streams>& input, Size pitch, Size shortest,
                                     Size longest) noexcept {
    using V = alpaka::Simd<Bits, Width>;
    std::array<Changes<V>, Height> state;
    state.fill(Changes<V>::ascending());
    const Size n = input.front().text.size();
    Size j = 0;
    if constexpr (Height >= 6) {
        j = bounded<V>(state, input, pitch, shortest, longest);
    } else {
        constexpr Size steps = Height < 4 ? 2 : 3;
        for (; n - j >= steps; j += steps) columns<steps>(state, input, pitch, Height * pitch, 0, j);
    }
    for (; j < n; ++j) columns<1>(state, input, pitch, Height * pitch, 0, j);
    return state;
}

/// The upper triangle stores the distances in the original input order.
struct Triangle {
    Size count;
    long* output;

    void put(Size a, Size b, Size distance) const noexcept {
        const auto [i, j] = std::minmax(a, b);
        output[triangle(count, i, j)] = static_cast<long>(distance);
    }
};

struct Word {
    Text bytes;
    Size index;       ///< The position in the input list.
    Bits letters = 0; ///< One bit for each byte value modulo 64 that the word contains.

    Size size() const noexcept { return bytes.size(); }
    /// The number of blocks. On a narrow CPU, zero stands for a pattern that fits in a 32-bit lane.
    Size height() const noexcept { return !wide && size() <= 32 ? 0 : blocks(size()); }
};

using Words = std::span<const Word>;

/**
 * Mark each byte of a pattern in a table of match masks. The row of byte c and block k holds `pitch` lanes.
 * Bit i of lane l in that row is set if byte 64k + i of pattern l is c.
 */
template<std::unsigned_integral T>
void mark(T* table, Size height, Size pitch, Size lane, Text pattern) noexcept {
    for (Size i = 0; i < pattern.size(); ++i)
        table[(std::uint8_t(pattern[i]) * height + i / block_bits) * pitch + lane] |= T{1} << (i % block_bits);
}

/// One-block patterns need no carry. Eight registers advance in one pass over the text.
template<std::unsigned_integral T>
constexpr Size flat_width = 8 * lanes_of<T>;

/// The number of patterns that one scan of a text compares.
constexpr Size capacity(Size height) noexcept {
    if (height == 0) return flat_width<std::uint32_t>;
    if (height == 1) return flat_width<Bits>;
    // A second register exposes independent updates on a two-lane CPU.
    return std::max(native_width, height <= 3 ? 8u : 4u);
}

/**
 * The patterns with the same number of blocks, in order of length, and their table of match masks.
 *
 * A text from another band scans all members. A text of this band scans the members that follow it in circular order:
 * the next half of the band. In a band of even size, only the first half owns the opposite member.
 * Each table row repeats its first lanes at the end, so a circular range of patterns is one contiguous load.
 */
struct Band {
    template<typename T>
    using MaskBuffer = decltype(onHost::allocHost<T>(std::size_t{1}));

    Words members;
    Size height;
    Size pitch;       ///< The number of lanes in a table row.
    Bits letters = 0; ///< The union of the letters of the members.
    static constexpr unsigned short_lanes = lanes_of<std::uint32_t>;
    std::optional<MaskBuffer<std::uint32_t>> small; ///< The masks of patterns that fit in 32 bits.
    std::optional<MaskBuffer<Bits>> full;

    template<std::unsigned_integral T>
    MaskBuffer<T> prepare(Size alphabet) const {
        const Size rows = std::max<Size>(height, 1);
        auto masks = onHost::allocHost<T>(alphabet * rows * pitch);
        std::fill_n(masks.data(), masks.getExtents().x(), T{0});
        for (Size i = 0; i < members.size(); ++i) mark(masks.data(), rows, pitch, i, members[i].bytes);
        for (Size offset = 0; offset < masks.getExtents().x(); offset += pitch) {
            T* row = masks.data() + offset;
            std::copy_n(row, std::min(members.size(), pitch - members.size()), row + members.size());
        }
        return masks;
    }

    Band(Words words, Size alphabet) : members(words), height(words.front().height()) {
        for (const Word& word : members) letters |= word.letters;
        // A circular scan reads at most half the band. Round the last load to a full register.
        Size padding = capacity(height) - 1;
        if (height == 1) padding = std::min(padding, words.size() / 2 + native_width - 1);
        pitch = words.size() + padding;
        if (height == 0) small.emplace(prepare<std::uint32_t>(alphabet));
        else full.emplace(prepare<Bits>(alphabet));

        // A full register of short patterns can share the text loop with the 64-bit registers.
        if constexpr (wide) {
            if (height == 1 && words.size() > short_lanes && words[short_lanes - 1].size() <= 32) {
                small.emplace(onHost::allocHost<std::uint32_t>(alphabet * short_lanes));
                for (Size row = 0; row < alphabet; ++row)
                    std::copy_n(full->data() + row * pitch, short_lanes, small->data() + row * short_lanes);
            }
        }
    }

    const Word& at(Size index) const noexcept {
        return members[index < members.size() ? index : index - members.size()];
    }

    /// The number of members that a text of this band scans.
    Size following(Size rank) const noexcept {
        const Size n = members.size();
        return (n - 1) / 2 + (n % 2 == 0 && rank < n / 2);
    }

    /// Short patterns need no carries. In a multiblock pair, scan the shorter text.
    bool owns(Size text_height) const noexcept {
        return height < 2 ? height <= text_height : 2 <= text_height && text_height <= height;
    }

    /**
     * One-block patterns. No carry links the lanes, so Count lanes advance in one pass over the text.
     * With Prefix, a 32-bit pack holds the first short_lanes members and the 64-bit packs start after them.
     */
    template<std::unsigned_integral T, bool Prefix = false, Size Count = flat_width<T>>
    void flat(const T* table, Size start, Size n, const Word& text, Triangle result) const noexcept {
        constexpr unsigned lanes = lanes_of<T>;
        // Use the smallest number of registers that holds n patterns.
        if constexpr (Count > lanes) {
            if (n <= Count - lanes) return flat<T, Prefix, Count - lanes>(table, start, n, text, result);
        }
        using V = alpaka::Simd<T, lanes>;
        using Short = alpaka::Simd<std::uint32_t, short_lanes>;
        auto prefix = Changes<Short>::ascending();
        std::array<Changes<V>, Count / lanes> state;
        state.fill(Changes<V>::ascending());
        for (std::uint8_t c : text.bytes) {
            if constexpr (Prefix) advance(prefix, load<Short>(small->data() + c * short_lanes), {});
            const T* row = table + c * pitch + start;
            each_index<Count / lanes>([&](Size k) ALPAKA_LAMBDA_INLINE {
                advance(state[k], load<V>(row + k * lanes), {});
            });
        }
        if constexpr (Prefix) {
            for (Size i = 0; i < short_lanes; ++i)
                result.put(members[i].index, text.index, text.size() + prefix.lane(i).sum(members[i].size()));
        }
        for (Size i = 0; i < n; ++i) {
            const Word& pattern = at(start + i);
            result.put(pattern.index, text.index, text.size() + state[i / lanes].lane(i % lanes).sum(pattern.size()));
        }
    }

    /// Patterns of Height blocks. One register holds the same block of Width patterns.
    template<Size Height, unsigned Width = capacity(Height)>
    void packed(Size start, Size n, const Word& text, Triangle result) const noexcept {
        // A partial pack uses a narrower register on the same match table, even when only one pattern remains.
        if constexpr (Width > 1 && !wide) {
            if (n == 1) return packed<Height, 1>(start, n, text, result);
        }
        if constexpr (Width > native_width) {
            if (n <= native_width) return packed<Height, native_width>(start, n, text, result);
        }
        const std::array input{Stream{full->data() + start, text.bytes}};
        const auto& state = scan<Height, Width>(input, pitch, members.front().size(), members.back().size());
        store(state, 0, start, n, text, result);
    }

    /// Two texts of this band of equal length. Each uses half the lanes for its own set of patterns.
    template<Size Height>
    void paired(Size rank, Triangle result) const noexcept {
        const auto& first = members[rank];
        const auto& second = members[rank + 1];
        const Size a = rank + 1, b = (rank + 2) % members.size();
        const std::array input{Stream{full->data() + a, first.bytes}, Stream{full->data() + b, second.bytes}};
        const auto& state = scan<Height, native_width>(input, pitch, first.size(), first.size());
        store(state, 0, a, following(rank), first, result);
        store(state, native_width / 2, b, following(rank + 1), second, result);
    }

    /// Above max_height, the loop over the blocks stays a loop and no bound limits the matrix.
    void tall(Size start, Size n, const Word& text, Triangle result) const {
        using V = alpaka::Simd<Bits, native_width>;
        std::vector<Changes<V>> state(height, Changes<V>::ascending());
        for (std::uint8_t c : text.bytes) {
            const Bits* row = full->data() + c * height * pitch + start;
            Carry<V> carry{};
            for (Size h = 0; h < height; ++h) carry = advance(state[h], load<V>(row + h * pitch), carry);
        }
        store(state, 0, start, n, text, result);
    }

    /// Lane offset + i of the last column holds the pattern at start + i. The first row holds the text length.
    void store(const std::ranges::random_access_range auto& state, Size offset, Size start, Size n,
               const Word& text, Triangle result) const noexcept {
        for (Size i = 0; i < n; ++i) {
            const auto& pattern = at(start + i);
            Size score = text.size();
            for (Size h = 0; h < std::ranges::size(state); ++h)
                score += state[h].lane(offset + i).sum(std::min(block_bits, pattern.size() - h * block_bits));
            result.put(pattern.index, text.index, score);
        }
    }

    /// Compare a text with `count` members from `start` in circular order, one pack at a time.
    template<Size Height>
    void compare(const Word& text, Size start, Size count, Triangle result) const {
        if constexpr (wide && Height >= 6 && Height <= max_height) {
            // Two adjacent texts of this band share a register if each circular range fits in half of it.
            // The text of even rank scans for both.
            if (text.height() == Height && members.size() <= native_width + 1
                && members.front().size() == members.back().size()) {
                const Size rank = &text - members.data();
                if (rank % 2) return;
                if (rank + 1 < members.size()) return paired<Height>(rank, result);
            }
        }
        while (count != 0) {
            const Size n = std::min(capacity(Height), count);
            if constexpr (Height == 0) flat(small->data(), start, n, text, result);
            else if constexpr (Height == 1) {
                if (wide && start == 0 && n > short_lanes && small.has_value())
                    flat<Bits, true>(full->data(), short_lanes, n - short_lanes, text, result);
                else flat(full->data(), start, n, text, result);
            } else if constexpr (Height > max_height) tall(start, n, text, result);
            else packed<Height>(start, n, text, result);
            start += n;
            if (start >= members.size()) start -= members.size();
            count -= n;
        }
    }

    /// Compute the distances between a text and the members whose pairs this band owns.
    void evaluate(const Word& text, Triangle result) const {
        if (!owns(text.height())) return;
        Size start = 0, count = members.size();
        if (text.height() == height) {
            const Size rank = &text - members.data();
            start = rank + 1 == count ? 0 : rank + 1;
            count = following(rank);
        }
        // Different bytes can share a bit. An empty intersection still proves that no byte matches.
        if ((letters & text.letters) == 0) {
            for (const Word& pattern : members)
                result.put(pattern.index, text.index, std::max(text.size(), pattern.size()));
            return;
        }
        // The table turns the block count of the band into a template argument.
        using Compare = void (Band::*)(const Word&, Size, Size, Triangle) const;
        static constexpr auto by_height = []<Size... H>(std::index_sequence<H...>) {
            return std::array<Compare, sizeof...(H)>{&Band::compare<H>...};
        }(std::make_index_sequence<max_height + 2>{});
        (this->*by_height[std::min(height, max_height + 1)])(text, start, count, result);
    }
};

/**
 * Prepare the list in one pass over its bytes. The first `runs` words are uniform.
 *
 * A word of k equal bytes x needs no matrix: distance(xᵏ, w) = max(k, |w|) − min(k, count of x in w).
 * Each word settles its pairs with the uniform words before it, from a count of its own bytes.
 * The other words get dense byte IDs in `storage`, because a small alphabet gives small tables of match masks.
 * Return the size of that alphabet.
 */
unsigned encode(std::span<Word> words, Size runs, char* storage, Triangle result) noexcept {
    std::array<int, 256> id;
    id.fill(-1);
    unsigned alphabet = 0;
    for (Size i = 0; i < words.size(); ++i) {
        Word& word = words[i];
        std::array<Size, 256> count{};
        if (i < runs) {
            if (!word.bytes.empty()) count[std::uint8_t(word.bytes.front())] = word.size();
        } else {
            const char* const begin = storage;
            Bits letters = 0;
            for (std::uint8_t c : word.bytes) {
                if (runs) ++count[c];
                if (id[c] < 0) id[c] = alphabet++;
                *storage++ = static_cast<char>(id[c]);
                letters |= Bits{1} << (c % block_bits);
            }
            word = {{begin, storage}, word.index, letters};
        }
        for (const Word& run : words.first(std::min(i, runs))) {
            const Size hits = run.size() ? std::min(run.size(), count[std::uint8_t(run.bytes.front())]) : 0;
            result.put(word.index, run.index, std::max(run.size(), word.size()) - hits);
        }
    }
    return alphabet;
}


/// The texts of a list, the bands that they scan and the place of the result.
struct Work {
    Words texts;
    std::span<const Band> bands;
    Triangle result;
};

/// A thread block scans one text. The texts are independent, so each thread takes the next text that is free.
struct Scan {
    static constexpr auto ompSchedule = OmpSchedule::dynamicBlocks;

    ALPAKA_FN_ACC void operator()(Acc auto const& acc, const Work* work) const {
        // The longest texts come first.
        for (auto idx : onAcc::makeIdxMap(acc, onAcc::worker::threadsInGrid,
                                          IdxRange{work->texts.size()})) {
            const Word& text = work->texts[work->texts.size() - 1 - static_cast<Size>(idx.x())];
            for (const Band& band : work->bands) band.evaluate(text, work->result);
        }
    }
};

template<std::size_t BackendIndex>
void run(alpaka::concepts::Executor auto executor, char** input, Size count, long* output) {
    const Triangle result{count, output};
    std::vector<Word> words;
    Size bytes = 0;
    for (Size i = 0; i < count; ++i) {
        words.push_back({input[i], i});
        bytes += words.back().size();
    }
    const auto rest = std::ranges::partition(words, uniform, &Word::bytes);
    std::vector<char> ids(bytes);
    const unsigned alphabet = encode(words, words.size() - rest.size(), ids.data(), result);
    if (rest.empty()) return;

    std::ranges::sort(rest, {}, &Word::size);
    std::vector<Band> bands;
    for (auto first = rest.begin(); first != rest.end();) {
        const auto last = std::find_if(first, rest.end(), [&](const Word& w) { return w.height() != first->height(); });
        bands.emplace_back(Words{first, last}, alphabet);
        first = last;
    }
    constexpr auto backend = std::get<BackendIndex>(backends);
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue(queueKind::blocking);
    const Work work{rest, bands, result};
    auto const spec = warps::makeFrameSpec(device, rest.size(), true, executor);
    queue.enqueue(spec, KernelBundle{Scan{}, &work});
}

} // namespace packs

struct Compute {
    template<std::size_t BackendIndex>
    static void run(char** input, int count, long* result) {
        constexpr auto backend = std::get<BackendIndex>(backends);
        constexpr auto executor = getExecutor(backend);
        if constexpr (getApi(backend) == api::host)
            packs::run<BackendIndex>(executor, input, static_cast<Size>(count), result);
        else
            warps::run<BackendIndex>(executor, input, static_cast<Index>(count), result);
    }
};
} // namespace

LEV_ALPAKA_DEFINE_BACKEND_EXPORTS(Compute)
