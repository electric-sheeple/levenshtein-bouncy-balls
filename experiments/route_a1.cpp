/**
 * Exact byte Levenshtein distances for all pairs of a list of words: the patterns of a text across the lanes.
 *
 * Route A1: adapt the original CPU form to a team of workers with short patterns sharing lanes.
 * Myers (1999) keeps a column of the edit matrix as bit vectors: one block holds 64 rows of a pattern.
 * Independent patterns go across the lanes of a SIMD pack. The blocks of a pattern stay in a loop.
 * Workers claim scans and build their own match tables.
 *
 * Headers: https://github.com/electric-sheeple/alpaka/tree/integration/levenshtein (516a0d29b)
 * Build: CMakeLists.txt of the repository with -DLEV_SOURCE=experiments/route_a1.cpp.
 */
#include <alpaka/alpaka.hpp>
#include <alpaka/intrinsic.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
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
using Size = std::size_t;

/// The first backend that the build enables: a device specification and an executor.
constexpr auto backend = std::get<0>(onHost::allBackends(onHost::enabledDeviceSpecs, exec::enabledExecutors));
constexpr auto executor = getExecutor(backend);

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
 * each row. V is a pack: it holds one block for each lane.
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
 * `live` excludes the blank rows between short patterns. All rows are live in a multiblock scan.
 */
template<class V>
ALPAKA_FN_HOST_ACC ALPAKA_FN_INLINE Carry<V> advance(Changes<V>& column, const V& matches,
                                                    const Carry<V>& carry, V live = ~V{}) {
    auto& [up, down] = column;
    // The match and the left cell give d = 0 for a row alone.
    const auto& free = matches | down;
    // "The cell above is smaller" passes down a run of rows with +1, and it starts where such a row matches.
    // These are the carries of an addition. Without a match, the sum bit of a row states that d is 0:
    // a set bit in a row without +1, a clear bit in a row with +1.
    // Blank rows have no match. Mask the second addend in parallel with the first.
    const V active = up & live;
    const auto& sum = ((matches & up) + active) + carry.negative;
    // Horizontal y = d − x from the vertical x: y ≤ 0 where x ≥ d, and y = −1 where x = +1 and d = 0.
    const Carry<V> across{(active | matches | sum) & ~down, active & (matches | ~sum)};
    // Vertical y = d − x from the horizontal x of the row above: y = +1 where x ≤ d − 1, y = −1 where x = +1 and d = 0.
    // `free` is enough for d here: if only the cell above gives d = 0, x is −1 and y is +1 for both values of d.
    const auto& above = across.below(carry);
    up = (above.negative & free) | (above.not_positive & ~free);
    down = free & ~above.not_positive;
    return across.last();
}

/*
 * One scan of a text compares it with all patterns of a pack.
 *
 * 1. A word of one repeated byte needs no matrix. A count of that byte in the other word gives the distance.
 * 2. The other words form bands of equal block count. A worker builds a band’s masks on its first use.
 * 3. Each text scans the bands that own its pairs, one pack of patterns at a time.
 *    One-block patterns need no carry. Patterns of six or more blocks update only the blocks
 *    that an optimal path can cross.
 *
 * The batch of patterns in the lanes of a pack and the bit selection in `advance` follow can1357:
 * https://gist.github.com/can1357/e3ed79b1e56221e1588f693117c8c3c9
 */

using Bits = std::uint64_t;
constexpr Size block_bits = std::numeric_limits<Bits>::digits;
/// The scans have one instance for each number of blocks up to this limit. A longer pattern uses a loop.
constexpr Size max_height = 20;
constexpr Size bounded_height = 6; ///< First height at which scan() prunes blocks.

constexpr unsigned native_width = alpaka::getArchSimdWidth<Bits>(api::host, deviceKind::cpu);
/// Eight lanes can hold two independent groups of patterns without a second register.
constexpr bool wide = native_width >= 8;

constexpr Size blocks(Size length) noexcept { return divCeil(length, block_bits); }

/// All bytes are equal. This includes the empty word.
bool uniform(Text word) noexcept {
    return word.size() < 2 || std::memcmp(word.data(), word.data() + 1, word.size() - 1) == 0;
}

/// Call visit(0) to visit(Count − 1). The fold gives each call a constant index, which a loop does not guarantee.
template<Size Count>
ALPAKA_FN_INLINE void each_index(std::invocable<Size> auto&& visit) noexcept {
    alpaka::apply([&](auto... i) ALPAKA_LAMBDA_INLINE { (visit(i), ...); },
                  alpaka::iotaCVec<Size, Count>());
}

template<alpaka::concepts::Simd Pack>
ALPAKA_FN_INLINE Pack load(const typename Pack::value_type* source) noexcept {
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
ALPAKA_FN_INLINE void columns(std::array<Changes<V>, Height>& state, const std::array<Stream, Streams>& input,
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
void section(Changes<V>* output, const std::array<Stream, Streams>& input, Size pitch, Size stride,
             Size first, Size begin, Size count) noexcept {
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
Size bounded(std::span<Changes<V>> state, const std::array<Stream, Streams>& input, Size pitch,
             Size shortest, Size longest) noexcept {
    static constexpr auto by_height = []<Size... H>(std::index_sequence<H...>) {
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
    constexpr Size interval = V::width() >= 8 ? 48 : 20; // Update the bounds once per section, not once per byte.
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
ALPAKA_FN_INLINE auto scan(const std::array<Stream, Streams>& input, Size pitch, Size shortest, Size longest) noexcept {
    using V = alpaka::Simd<Bits, Width>;
    std::array<Changes<V>, Height> state;
    state.fill(Changes<V>::ascending());
    const Size n = input.front().text.size();
    Size j = 0;
    if constexpr (Height >= bounded_height) {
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
    Byte low = 255, high = 0; ///< Inclusive range of this nonuniform word.
    Byte slot = 0, shift = 0; ///< Lane and first bit of a one-block pattern.

    Size size() const noexcept { return bytes.size(); }
    Size height() const noexcept { return blocks(size()); }
    Bits live() const noexcept { return (~Bits{} >> (block_bits - size())) << shift; }
};

using Words = std::span<const Word>;

/// One pass over a text can advance up to this many registers of short patterns.
constexpr Size flat_registers = 8;
static_assert(flat_registers * native_width - 1 <= std::numeric_limits<Byte>::max());

/// Fill lanes longest pattern first. Leave two blank rows between neighbors.
/// A pattern that does not fit waits for the next band; smaller ones can still fill gaps.
void place(std::span<Word> words, std::vector<Words>& bands) {
    while (!words.empty()) {
        std::array<Byte, flat_registers * native_width> next{};
        // Bound the search on long lists. Even two-byte patterns need two guard rows between them.
        constexpr Size per_lane = (block_bits + 2) / (2 + 2);
        auto candidates = words.last(std::min(words.size(), next.size() * per_lane));
        Size count = 0;
        for (auto& word : candidates | std::views::reverse) {
            Size lane = 0;
            while (lane < next.size() && next[lane] + word.size() > block_bits) ++lane;
            if (lane == next.size()) {
                word.shift = block_bits;
                continue;
            }
            word.slot = lane;
            word.shift = next[lane];
            next[lane] += word.size() + 2;
            ++count;
        }
        // Keep both the selected patterns and the remainder in length order.
        if (count < candidates.size())
            std::stable_partition(candidates.begin(), candidates.end(), [](const Word& p) { return p.shift == block_bits; });
        bands.emplace_back(words.last(count));
        words = words.first(words.size() - count);
    }
}

/// On a wide CPU, one comparison gives all 64 bits for a byte. Use this
/// for multiblock words when there are fewer byte values than bit positions.
[[maybe_unused]] void mark_blocks(Bits* table, Size height, Size pitch, Size lane, const Word& word) noexcept {
    for (Size h = 0; h < word.height(); ++h) {
        Simd<Byte, block_bits> chunk;
        const auto* bytes = reinterpret_cast<const Byte*>(word.bytes.data()) + h * block_bits;
        const Size n = word.size() - h * block_bits;
        if (n >= block_bits) chunk.copyFrom(bytes, AutoAligned{});
        else {
            std::array<Byte, block_bits> tail{};
            std::copy_n(bytes, n, tail.begin());
            chunk.copyFrom(tail.data(), AutoAligned{});
        }
        for (unsigned c = word.low; c <= word.high; ++c)
            table[(c * height + h) * pitch + lane] = (chunk == static_cast<Byte>(c)).toBits();
    }
}

/// The number of multiblock patterns in one pack.
constexpr Size capacity(Size height) noexcept {
    if (height > max_height) return native_width; // The fallback loop updates just one register.
    // A second register exposes independent updates on a two-lane CPU.
    return std::max(native_width, height <= 3 ? 8u : 4u);
}

/**
 * Patterns in length order and their table of match masks. Only unbounded scans can use a
 * mix of heights: zero-pad the masks to the tallest, then score just the live rows of each lane.
 *
 * Short patterns share lanes. A text owns the pairs with short patterns before it in storage order.
 * A multiblock text in its own band scans the members that follow it in circular order:
 * the next half of the band. In a band of even size, only the first half owns the opposite member.
 * A full circular row repeats its first lanes at the end, so a wrapping range is one contiguous load.
 */
struct Band {
    Words members;
    Size height;
    Byte low = 255, high = 0;
    Size pitch;       ///< The number of lanes in a table row.
    std::vector<Bits> full; ///< Match masks indexed by byte, block and lane, in that order.

    /// A nonzero origin selects the lanes after a circular owner. Two half-register
    /// ranges overlap in all but one lane. Keep whole-band ranks for the result.
    void reset(Words words, Size alphabet, bool tight = false, Size origin = 0) {
        // Storage starts zeroed. Clear the previous layout's writes, including the
        // live bits at byte zero, before changing the stride or the alphabet.
        if (!full.empty()) {
            const Size stride = height * pitch;
            if (height == 1) std::fill_n(full.data(), pitch, Bits{});
            std::fill(full.data() + low * stride, full.data() + (high + 1) * stride, Bits{});
        }
        members = words;
        height = words.back().height();
        low = 255;
        high = 0;
        Size slots = 0;
        for (const Word& word : members) {
            low = std::min(low, word.low);
            high = std::max(high, word.high);
            slots = std::max(slots, Size{word.slot} + 1);
        }
        if (height == 1) pitch = divCeil(slots, Size{native_width}) * native_width;
        else if (origin) pitch = wide ? native_width / 2 + 1 : capacity(height);
        else if (tight) pitch = members.size();
        else pitch = members.size() + capacity(height) - 1;
        const Size stride = height * pitch;
        if (full.size() < alphabet * stride) full.resize(alphabet * stride);
        if (height == 1) {
            // Byte zero cannot occur in a word. Keep the lanes' live rows there.
            for (const Word& p : members) {
                full[p.slot] |= p.live();
                for (Size i = 0; i < p.size(); ++i)
                    full[std::uint8_t(p.bytes[i]) * pitch + p.slot] |= Bits{1} << (p.shift + i);
            }
            return;
        }
        const Size count = origin ? pitch : members.size();
        for (Size i = 0; i < count; ++i) {
            const Word& word = at(origin + i);
            if (wide && Size(word.high - word.low) < block_bits) {
                mark_blocks(full.data(), height, pitch, i, word);
                continue;
            }
            for (Size j = 0; j < word.size(); ++j)
                full[(std::uint8_t(word.bytes[j]) * height + j / block_bits) * pitch + i] |= Bits{1} << (j % block_bits);
        }
        if (tight || origin) return;
        for (Size offset = low * stride; offset < (high + 1) * stride; offset += pitch) {
            Bits* row = full.data() + offset;
            std::copy_n(row, std::min(members.size(), pitch - members.size()), row + members.size());
        }
    }

    /// Only a circular window has fewer slots than members in a multiblock band.
    bool window() const noexcept { return pitch < members.size() && height > 1; }

    const Word& at(Size index) const noexcept {
        return members[index < members.size() ? index : index - members.size()];
    }

    /// The number of members that a text of this band scans.
    Size following(Size rank) const noexcept {
        const Size n = members.size();
        return (n - 1) / 2 + (n % 2 == 0 && rank < n / 2);
    }

    /// Two adjacent texts of equal length can each use half a register.
    static bool pairable(Words group) noexcept {
        const Size h = group.front().height();
        return wide && h >= bounded_height && h <= max_height && group.size() <= native_width + 1
            && group.front().size() == group.back().size();
    }

    /// One or two texts of equal length share the masks but have independent columns.
    /// Clear positive differences in both blank rows. The first stops the addition
    /// carry, the second sends zero horizontal bits into the following pattern.
    template<Size Registers = flat_registers, Size N>
    void flat(std::span<const Word, N> batch, Triangle result) const {
        if constexpr (Registers > 1)
            if (pitch < Registers * native_width) return flat<Registers - 1>(batch, result);
        using V = alpaka::Simd<Bits, native_width>;
        std::array<V, Registers> live;
        for (Size k = 0; k < Registers; ++k)
            live[k] = load<V>(full.data() + k * native_width);
        std::array<std::array<Changes<V>, Registers>, N> state;
        for (auto& columns : state) columns.fill(Changes<V>::ascending());
        for (Size i = 0; i < batch.front().size(); ++i) {
            each_index<N>([&](Size j) ALPAKA_LAMBDA_INLINE {
                const Bits* row = full.data() + std::uint8_t(batch[j].bytes[i]) * pitch;
                each_index<Registers>([&](Size k) ALPAKA_LAMBDA_INLINE {
                    advance(state[j][k], load<V>(row + k * native_width), {}, live[k]);
                });
            });
        }
        for (Size j = 0; j < N; ++j) {
            for (const Word& p : members) {
                if (&p >= &batch[j]) break;
                const auto col = state[j][p.slot / native_width].lane(p.slot % native_width);
                const int sum = alpaka::popcount(col.positive & p.live()) - alpaka::popcount(col.negative & p.live());
                result.put(batch[j].index, p.index, batch[j].size() + sum);
            }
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
        const Size lane = !wide && window() ? 0 : start;
        const std::array input{Stream{full.data() + lane, text.bytes}};
        const auto& state = scan<Height, Width>(input, pitch, members.front().size(), members.back().size());
        store(state, 0, start, n, text, result);
    }

    /// Two texts of this band of equal length. Each uses half the lanes for its own set of patterns.
    template<Size Height>
    void paired(Size rank, Triangle result) const noexcept {
        const auto& first = members[rank];
        const auto& second = members[rank + 1];
        const Size a = rank + 1, b = (rank + 2) % members.size();
        const std::array input{Stream{full.data() + (window() ? 0 : a), first.bytes},
                               Stream{full.data() + (window() ? 1 : b), second.bytes}};
        const auto& state = scan<Height, native_width>(input, pitch, first.size(), first.size());
        store(state, 0, a, following(rank), first, result);
        store(state, native_width / 2, b, following(rank + 1), second, result);
    }

    /// Above max_height, the loop over the blocks stays a loop and no bound limits the matrix.
    void tall(Size start, Size n, const Word& text, Triangle result) const {
        using V = alpaka::Simd<Bits, native_width>;
        std::vector<Changes<V>> state(height, Changes<V>::ascending());
        for (std::uint8_t c : text.bytes) {
            const Bits* row = full.data() + c * height * pitch + start;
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
            for (Size h = 0; h < pattern.height(); ++h)
                score += state[h].lane(offset + i).sum(std::min(block_bits, pattern.size() - h * block_bits));
            result.put(pattern.index, text.index, score);
        }
    }

    /// Compare a text with `count` members from `start` in circular order, one pack at a time.
    template<Size Height>
    void compare(const Word& text, Size start, Size count, Triangle result) const {
        if constexpr (wide && Height >= bounded_height && Height <= max_height) {
            // Two adjacent texts of this band share a register if each circular range fits in half of it.
            // The text of even rank scans for both.
            if (text.height() == Height && pairable(members)) {
                const Size rank = &text - members.data();
                if (rank + 1 < members.size()) return paired<Height>(rank, result);
            }
        }
        while (count != 0) {
            const Size n = std::min(capacity(Height), count);
            if constexpr (Height > max_height) tall(start, n, text, result);
            else packed<Height>(start, n, text, result);
            start += n;
            if (start >= members.size()) start -= members.size();
            count -= n;
        }
    }

    /// Scan a prefix of a multiblock band, or the circular range when the text
    /// belongs to the band. The caller skips odd ranks covered by paired scans.
    void evaluate(const Word& text, Triangle result, Size count) const {
        Size start = 0;
        if (&text >= members.data() && &text <= &members.back()) {
            const Size rank = &text - members.data();
            start = rank + 1 == count ? 0 : rank + 1;
            count = following(rank);
        }
        if (high < text.low || low > text.high) {
            for (const Word& pattern : members.first(count))
                result.put(pattern.index, text.index, std::max(text.size(), pattern.size()));
            return;
        }
        // The table turns the block count of the band into a template argument.
        using Compare = void (Band::*)(const Word&, Size, Size, Triangle) const;
        static constexpr auto by_height = []<Size... H>(std::index_sequence<H...>) {
            return std::array<Compare, sizeof...(H)>{&Band::compare<H + 2>...};
        }(std::make_index_sequence<max_height>{});
        (this->*by_height[std::min(height, max_height + 1) - 2])(text, start, count, result);
    }
};

/// Turn a single trailing lane into one scan in the opposite direction when
/// all the shorter multiblock patterns fit in one unbounded pack. Keep the
/// original bands if there are enough workers to split the rectangle by pack.
bool fold(Words deep, Size concurrency, std::vector<Words>& bands) {
    if (!wide || deep.size() <= native_width || concurrency > deep.size()) return false;
    const auto first = std::ranges::partition_point(deep, [&](const Word& w) {
        return w.height() < deep.back().height();
    });
    const Words rows{deep.begin(), first}, top{first, deep.end()};
    if (top.size() <= native_width || top.size() % native_width != 1
        || rows.size() < 2 || rows.size() > native_width || rows.back().height() >= bounded_height) return false;
    bands.push_back(rows);
    bands.push_back(top);
    return true;
}

/// Longest multiblock texts first. Keep each text’s scans together when there are plenty of
/// expensive texts per worker. Otherwise give the one-block scans their own jobs.
/// If there are more workers than multiblock texts, also expose separate packs of
/// the tallest band to shorter texts. Circular scans always use the whole band.
struct Work {
    Words words, texts;
    std::span<const Words> bands;
    Size alphabet; ///< One past the largest byte in any nonuniform word.
    Triangle result;
    Size concurrency, deep;
    bool folded;

    // In reverse length order the first top texts form the tallest band,
    // the first deep texts are multiblock. A rectangle has one row per remaining deep text.
    const Size separate = 2 * concurrency > deep ? deep : 0; // Extra jobs for multiblock scans.
    const Size top = deep ? bands.back().size() : 0;
    const Size width = deep ? capacity(bands.back().front().height()) : 1;
    const Size packs = concurrency > deep && top < deep && top > width ? divCeil(top, width) : 0;
    const Size rectangles = (deep - top) * packs;

    const Size runs = words.size() - texts.size();
    // Bound the number of passes over each text to the bytes in one SIMD comparison.
    const bool by_run = wide && concurrency > 1 && runs <= block_bits;
    static constexpr Size batch = 4;
    Size size() const {
        const Size uniform = runs ? divCeil(by_run ? runs : words.size(), batch) : 0;
        return separate + rectangles + texts.size() + uniform;
    }

    static Size occurrences(Text text, char c) {
        Size hits = 0;
        while (text.size() >= block_bits) {
            const auto bytes = load<Simd<Byte, block_bits>>(reinterpret_cast<const Byte*>(text.data()));
            hits += alpaka::popcount((bytes == static_cast<Byte>(c)).toBits());
            text.remove_prefix(block_bits);
        }
        return hits + std::ranges::count(text, c);
    }

    // The partition puts uniform words first. In either traversal the run owns
    // exactly its pairs with later words, regardless of original input order.
    void uniform_pairs(Size start) const {
        // When runs lead the input, each writer gets whole rows of the result.
        if (by_run) {
            for (Size i = start; i < std::min(start + batch, runs); ++i) {
                const Word& run = words[i];
                for (const Word& text : words.subspan(i + 1)) {
                    const Size hits = run.size() ? occurrences(text.bytes, run.bytes.front()) : 0;
                    result.put(run.index, text.index, std::max(run.size(), text.size()) - std::min(run.size(), hits));
                }
            }
            return;
        }
        // Otherwise one histogram serves all earlier uniform words.
        for (Size k = start; k < std::min(start + batch, words.size()); ++k) {
            const Word& text = words[k];
            std::array<Size, 256> count{};
            if (k < runs) {
                if (text.size()) count[std::uint8_t(text.bytes.front())] = text.size();
            } else {
                for (std::uint8_t c : text.bytes) ++count[c];
            }
            for (const Word& run : words.first(std::min(k, runs))) {
                const Size hits = run.size() ? std::min(run.size(), count[std::uint8_t(run.bytes.front())]) : 0;
                result.put(text.index, run.index, std::max(text.size(), run.size()) - hits);
            }
        }
    }

    void evaluate(Size i, std::span<Band> cache) const {
        // Queue the full rectangle packs by decreasing text length, then the partial pack.
        // Insert the longest flat scans halfway through the full rows. With more than one
        // flat band they are expensive enough to go first, just behind the circular jobs.
        if (packs && i >= top && i < separate + rectangles + top) {
            const bool many = bands.size() > 1 && bands[1].front().height() == 1;
            const Size first = top + (many ? 0 : (top / width) * ((deep - top) / 2));
            if (i >= first) i = i < first + top ? separate + rectangles + i - first : i - top;
        }
        if (i >= top && i < top + rectangles) {
            const Size full = top / width, slot = i - top, rows = deep - top;
            const bool last = slot >= full * rows;
            const Size pack = last ? full : slot % full;
            const Size rank = last ? slot - full * rows : slot / full;
            const Size start = pack * width;
            auto& table = cache[bands.size() + pack];
            if (table.members.empty()) {
                const Words slice = bands.back().subspan(start, std::min(width, top - start));
                // No circular reads. A narrow singleton uses a scalar load below the fallback limit.
                const bool scalar = !wide && slice.size() == 1 && slice.front().height() <= max_height;
                table.reset(slice, alphabet, slice.size() == width || scalar);
            }
            table.evaluate(texts[texts.size() - 1 - top - rank], result, table.members.size());
            return;
        }
        if (i >= top) i -= rectangles; // Back to one index per text in each pass.
        if (i >= separate + texts.size()) return uniform_pairs((i - separate - texts.size()) * batch);

        const bool multi = i < separate;
        const Word& text = texts[texts.size() - 1 - (multi ? i : i - separate)];
        for (Size k = 0; k < bands.size(); ++k) {
            const Words group = bands[k];
            const Size height = group.front().height();
            if (separate && (height >= 2) != multi) continue;
            if (packs && k + 1 == bands.size() && i >= top) continue; // Already assigned to rectangles.
            if (height == 1) {
                if (&text <= group.data()) continue;
                // Interleave equal-length texts in fused jobs. A folded rectangle
                // also leaves enough work for pairs of separate flat scans.
                const Size row = i - separate, peer = row ^ Size{1};
                const bool pair = wide && (!separate || folded) && row < deep && peer < deep
                    && text.size() == texts[texts.size() - 1 - peer].size();
                if (pair && row % 2) continue;
                if (cache[k].members.empty()) cache[k].reset(group, alphabet);
                if (pair) cache[k].flat(texts.subspan(texts.size() - row - 2).first<2>(), result);
                else cache[k].flat(std::span<const Word, 1>{&text, 1}, result);
                continue;
            }
            // A band owns the comparisons with shorter bands and its own triangle.
            if (text.height() < 2 || &text > &group.back()) continue;
            if (&text >= group.data()) {
                if (group.size() == 1) continue;
                const Size rank = &text - group.data();
                const bool paired = Band::pairable(group);
                if (paired && rank % 2) continue;
                // Build just one full circular window for a cold, separate job.
                // With narrow packs, keep the full table unless rectangle jobs
                // have their own masks: later rows can otherwise reuse it.
                const bool window = wide
                    ? separate && paired && group.size() == native_width + 1 && rank + 1 < group.size()
                    : packs && k + 1 == bands.size() && top == 2 * width + 1 && height <= max_height;
                if (window && cache[k].members.empty()) {
                    cache[k].reset(group, alphabet, false, rank + 1);
                    cache[k].evaluate(text, result, group.size());
                    cache[k].members = {};
                    continue;
                }
            }
            const bool cut = wide && folded && i >= top && k + 1 == bands.size();
            const Size count = group.size() - cut;
            // Circular jobs are claimed first. On a cold visit the remaining full
            // packs need neither the last pattern nor any wraparound lanes.
            if (cache[k].members.empty()) cache[k].reset(group.first(count), alphabet, cut);
            // Reuse the shortest multiblock job's medium masks for the omitted
            // lane. One scan with the last tall word as text covers every row.
            if (wide && folded && i == deep - 1 && k + 2 == bands.size())
                cache[k].evaluate(texts.back(), result, group.size());
            cache[k].evaluate(text, result, count);
        }
    }
};

/// Give each worker a first job without contention, then claim the rest in order.
struct Scan {
    ALPAKA_FN_ACC void operator()(Acc auto const& acc, const Work* work, Size* next) const {
        const Size count = work->size();
        // Retain storage, never the input views or the validity of any masks.
        static thread_local std::vector<Band> cache;
        cache.resize(work->bands.size() + work->packs);
        for (Size i = acc[layer::block].idx().x(); i < count; i = onAcc::atomicAdd(acc, next, Size{1}))
            work->evaluate(i, cache);
        for (auto& band : cache) band.members = {};
    }
};

void all_pairs(char** input, Size count, long* output) {
    const Triangle result{count, output};
    std::vector<Word> words;
    words.reserve(count);
    for (Size i = 0; i < count; ++i) words.push_back({input[i], i});
    const auto rest = std::ranges::partition(words, uniform, &Word::bytes);
    Byte high = 0;
    for (Word& word : rest) {
        Byte lo = 255, hi = 0;
        for (Byte c : word.bytes) {
            lo = std::min(lo, c);
            hi = std::max(hi, c);
        }
        word.low = lo;
        word.high = hi;
        high = std::max(high, hi);
    }
    const Size alphabet = Size{high} + 1;
    std::ranges::sort(rest, {}, &Word::size);
    std::vector<Words> bands;
    const auto first_long = std::ranges::partition_point(rest, [](const Word& p) { return p.size() <= block_bits; });
    place({rest.begin(), first_long}, bands);
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue(queueKind::blocking);
    const Size concurrency = device.getConcurrency(executor);
    const Words deep{first_long, rest.end()};
    const bool folded = fold(deep, concurrency, bands);
    if (!folded) {
        for (auto first = first_long; first != rest.end();) {
            const auto last = std::find_if(first, rest.end(), [&](const Word& w) { return w.height() != first->height(); });
            bands.emplace_back(first, last);
            first = last;
        }
    }
    const Work work{words, rest, bands, alphabet, result, concurrency, deep.size(), folded};
    const Size workers = std::min(work.size(), work.concurrency);
    alignas(getCachelineSize(api::host, deviceKind::cpu)) Size next = workers;
    queue.enqueue(onHost::ThreadSpec{Vec{workers}, Vec{Size{1}}, executor}, KernelBundle{Scan{}, &work, &next});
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
    all_pairs(words, static_cast<Size>(count), result->distances);
    return result;
}
