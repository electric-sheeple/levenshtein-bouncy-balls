/**
 * All-pairs byte Levenshtein on a multicore CPU. Build with -DLEV_SOURCE=multicore.cpp.
 *
 * Each alpaka block takes tiles of the pair triangle, including their match masks. No worker
 * waits for another worker's masks. SIMD lanes hold independent pairs or successive stripes
 * of the same pairs. The bit update is that of forms/patterns_across_lanes.cpp (Myers, 1999;
 * the representation of horizontal differences follows can1357, see docs/algorithm.md).
 */
#include <alpaka/alpaka.hpp>
#include <alpaka/intrinsic.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <ranges>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
using namespace alpaka;
using Size = std::size_t;
using Byte = unsigned char;
using Bits = std::uint64_t;
using Text = std::span<const Byte>;
constexpr unsigned lanes = getArchSimdWidth<Bits>(api::host, deviceKind::cpu);
constexpr unsigned flat_registers = 8;
constexpr Size bits = 64;
constexpr Size max_height = 16;
constexpr Size blocks(Size length) { return divCeil(length, bits); }
constexpr Bits low_bits(Size rows) { return ~Bits{} >> (bits - rows); }

struct Word {
    Text bytes;
    unsigned index;
    unsigned short slot = 0; // For short patterns: lane and first row within the lane.
    Byte offset = 0;

    Size size() const { return bytes.size(); }
    Bits live() const { return low_bits(size()) << offset; }
    bool uniform() const {
        return size() < 2 || std::memcmp(bytes.data(), bytes.data() + 1, size() - 1) == 0;
    }
};
using Words = std::span<const Word>;

struct Triangle {
    Size count;
    long* distances;

    void put(const Word& a, const Word& b, Size distance) const {
        const auto [i, j] = std::minmax(a.index, b.index);
        distances[i * (2 * count - 1 - i) / 2 + j - i - 1] = static_cast<long>(distance);
    }
};

using Pack = Simd<Bits, lanes>;
struct Carry {
    Pack nonpositive, negative;
};

/// One bit per row: the vertical differences of one column of the edit matrix.
struct Column {
    Pack up = Pack::fill(~Bits{}), down{};

    ALPAKA_FN_INLINE Carry step(Pack match, Carry in, Pack live = Pack::fill(~Bits{})) {
        const Pack free = match | down;
        // Match bits are already zero outside live; mask both operands in parallel.
        const Pack active = up & live;
        const Pack sum = ((match & up) + active) + in.negative;
        const Pack nonpositive = (active | match | sum) & (down ^ ~Bits{});
        const Pack negative = active & (match | (sum ^ ~Bits{}));
        const Pack above = (nonpositive << Bits{1}) | in.nonpositive;
        up = (((negative << Bits{1}) | in.negative) & free) | (above & (free ^ ~Bits{}));
        down = free & (above ^ ~Bits{});
        return {nonpositive >> Bits{63}, negative >> Bits{63}};
    }

    int sum(Size lane, Bits live) const {
        return alpaka::popcount(up[lane] & live) - alpaka::popcount(down[lane] & live);
    }
};

template<class V>
ALPAKA_FN_INLINE V load(const typename V::value_type* address) {
    V v;
    v.copyFrom(address, AutoAligned{});
    return v;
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

    const Bits* masks(Size rows, Size width) const {
        // Only rows that a text can read need clearing. Reuse storage, never match information.
        static thread_local std::vector<Bits> table;
        const Size pitch = rows * width;
        if (table.size() < 256 * pitch) table.resize(256 * pitch);
        Byte lo = 255, hi = 0;
        for (const Word& text : texts)
            for (Byte c : text.bytes) {
                lo = std::min(lo, c);
                hi = std::max(hi, c);
            }
        if constexpr (lanes >= 8) {
            // A comparison produces a whole block of matches if the text alphabet is compact.
            if (hi - lo < 64 && rows > 1) {
                for (Size lane = 0; lane < count; ++lane) {
                    const Text bytes = pattern(lane).bytes;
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
                return table.data();
            }
        }
        std::fill_n(table.data() + lo * pitch, (hi - lo + 1) * pitch, Bits{});
        if (rows == 1) {
            for (const Word& p : group)
                for (Size i = 0; i < p.size(); ++i)
                    table[p.bytes[i] * pitch + p.slot] |= Bits{1} << (p.offset + i);
        } else {
            for (Size lane = 0; lane < count; ++lane) {
                const Text bytes = pattern(lane).bytes;
                for (Size i = 0; i < bytes.size(); ++i)
                    table[bytes[i] * pitch + (i / bits) * width + lane] |= Bits{1} << (i % bits);
            }
        }
        return table.data();
    }

    /// Two blank bits separate adjacent patterns. Clearing up in the first stops an
    /// addition carry. The second then sends zero horizontal bits into the next pattern.
    template<unsigned Registers>
    void flat(Triangle result) const {
        if constexpr (Registers > 1)
            if (count <= (Registers - 1) * lanes) return flat<Registers - 1>(result);
        constexpr Size pitch = Registers * lanes;
        const Bits* table = masks(1, pitch);
        std::array<Pack, Registers> live{};
        for (const Word& p : group) live[p.slot / lanes][p.slot % lanes] |= p.live();
        // A small number of registers leaves the next byte waiting on the preceding
        // column. Interleave a second text of the same length when there is one.
        auto scan = [&]<Size N>(std::span<const Word, N> batch) ALPAKA_LAMBDA_INLINE {
            std::array<std::array<Column, Registers>, N> state{};
            for (Size j = 0; j < batch.front().size(); ++j)
                for (Size t = 0; t < N; ++t) {
                    const Bits* row = table + batch[t].bytes[j] * pitch;
                    for (Size k = 0; k < Registers; ++k)
                        state[t][k].step(load<Pack>(row + k * lanes), {}, live[k]);
                }
            for (Size t = 0; t < N; ++t)
                for (const Word& p : group)
                    if (&p > &batch[t]) {
                        const auto& column = state[t][p.slot / lanes];
                        result.put(batch[t], p, batch[t].size() + column.sum(p.slot % lanes, p.live()));
                    }
        };
        if constexpr (Registers <= 2)
            if (texts.size() == 2 && texts[0].size() == texts[1].size()) return scan(texts.first<2>());
        for (const Word& text : texts) scan(std::span<const Word, 1>{&text, 1});
    }

    /// N adjacent text positions have independent carries. Give each block a constant
    /// index so the compiler can hold the active columns in registers for this section.
    template<Size Rows, Size N, bool Dual = false>
    static void section(Column* output, const Bits* table, Size pitch, const Byte* text, Size length,
                        const Byte* other = nullptr) {
        std::array<Column, Rows> state;
        std::copy_n(output, Rows, state.begin());
        for (Size j = 0; j < length; j += N) {
            std::array<Carry, N> carry{};
            std::array<const Bits*, N> row;
            for (Size k = 0; k < N; ++k)
                row[k] = table + text[j + k] * pitch;
            alpaka::apply([&](auto... h) ALPAKA_LAMBDA_INLINE {
                auto advance = [&](auto i) ALPAKA_LAMBDA_INLINE {
                    if constexpr (Dual) {
                        // The second text owns the same circular range shifted by one pattern.
                        static_assert(N == 1);
                        constexpr Size half = lanes / 2;
                        const Bits* a = row[0] + i * (half + 1);
                        const Bits* b = table + other[j] * pitch + i * (half + 1) + 1;
                        Pack match([&](Size lane) ALPAKA_LAMBDA_INLINE {
                            return lane < half ? a[lane] : b[lane - half];
                        });
                        carry[0] = state[i].step(match, carry[0]);
                    } else {
                        for (Size k = 0; k < N; ++k)
                            carry[k] = state[i].step(load<Pack>(row[k] + i * lanes), carry[k]);
                    }
                };
                (advance(h), ...);
            }, iotaCVec<Size, Rows>());
        }
        std::copy_n(state.begin(), Rows, output);
    }

    /// H = 0 selects a runtime loop for arbitrary heights.
    template<Size H>
    void scan(Triangle result) const {
        const Size rows = H ? H : height;
        const Bits* table = masks(rows, lanes);
        for (const Word& text : texts) scan_text<H>(text, table, rows, result);
    }

    template<bool Dual = false>
    Size bounded(const Word& text, const Bits* table, std::span<Column> state) const {
        const Size rows = state.size();
        constexpr Size width = Dual ? lanes / 2 + 1 : lanes;
        Size j = 0;
        // S(i,j) = i+j-distance(i,j). Passing through row i costs at least
        // max(m-n+2j, n-m+2i) - S. Compare with max(m,n) in every lane.
        const Size n = text.size();
        Size top = n, bottom = 0;
        for (Size i = 0; i < count; ++i) {
            const Size m = pattern(i).size();
            top = std::max(top, n + n - std::min(n, m));
            bottom = std::max(bottom, m + m - std::min(n, m));
        }
        constexpr Size steps = Dual ? 1 : 5, interval = Dual ? 48 : steps * 8;
        std::array<Size, lanes> saved{};
        Size first_block = 0, end = 0;
        // The narrow scan leaves its partial section for scan_text. In the
        // paired scan each step reads just one byte of each text, including the tail.
        while (n - j >= (Dual ? 1 : interval)) {
            const Size length = std::min(n - j, interval);
            auto edge = saved;
            for (Size h = first_block; h < end; ++h) {
                if (h != first_block && end == rows) break;
                for (Size i = 0; i < lanes; ++i)
                    edge[i] += bits - state[h].sum(i, ~Bits{});
                if (h == first_block && h + 1 < rows && 2 * j > top + std::ranges::max(edge)) {
                    saved = edge;
                    ++first_block;
                }
            }
            // During the next interval S can increase by at most two per byte.
            end = std::clamp(blocks(length + (bottom + std::ranges::max(edge)) / 2), end, rows);
            static constexpr auto by_height = []<Size... I>(std::index_sequence<I...>) {
                return std::array{&section<I + 1, steps, Dual>...};
            }(std::make_index_sequence<max_height>{});
            const auto run = by_height[end - first_block - 1];
            run(state.data() + first_block, table + first_block * width, rows * width, text.bytes.data() + j,
                length, Dual ? texts[1].bytes.data() + j : nullptr);
            j += length;
        }
        return j;
    }

    template<Size H>
    void scan_text(const Word& text, const Bits* table, Size rows, Triangle result) const {
        std::conditional_t<H == 0, std::vector<Column>, std::array<Column, H>> state;
        if constexpr (!H) state.resize(rows);
        Size j = 0;
        if constexpr (H >= 6 && lanes <= 2) j = bounded(text, table, state);
        if constexpr (H > 0) {
            constexpr Size stride = lanes > 2 ? 1 : H <= 3 ? 2 : 3;
            const Size length = (text.size() - j) / stride * stride;
            section<H, stride>(state.data(), table, rows * lanes, text.bytes.data() + j, length);
            j += length;
        }
        for (; j < text.size(); ++j) {
            Carry carry{};
            for (Size h = 0; h < rows; ++h)
                carry = state[h].step(load<Pack>(table + (text.bytes[j] * rows + h) * lanes), carry);
        }
        for (Size i = 0; i < count; ++i) {
            const Word& p = pattern(i);
            Size score = text.size();
            for (Size h = 0; h < blocks(p.size()); ++h)
                score += state[h].sum(i, low_bits(std::min(bits, p.size() - h * bits)));
            result.put(text, p, score);
        }
    }

    /// Two equal-length texts, with one full column per lane. Consecutive circular ranges
    /// share all but one pattern; the extra lane in each table row covers their union.
    void paired(Triangle result) const {
        Tile both = *this;
        ++both.count;
        const Bits* table = both.masks(height, lanes / 2 + 1);
        std::array<Column, max_height> state{};
        const Size n = texts.front().size();
        bounded<true>(texts.front(), table, std::span{state}.first(height));
        for (Size t = 0; t < 2; ++t) {
            for (Size i = 0; i < count; ++i) {
                Size score = n;
                for (Size h = 0; h < height; ++h)
                    score += state[h].sum(t * (lanes / 2) + i, low_bits(std::min(bits, n - h * bits)));
                result.put(texts[t], pattern(t + i), score);
            }
        }
    }

    /// Split each pattern in two. The upper half of the lanes advances the second stripe
    /// a few ticks later. Only the carry between stripes crosses lanes.
    template<Size Rows>
    void striped(Triangle result) const {
        // Groups span at most four consecutive heights >= 6, so the first stripe
        // is full even in the shortest live lane.
        constexpr Size width = lanes / 2;
        constexpr Size pitch = 2 * Rows * width;
        const Bits* table = masks(2 * Rows, width);
        const Word& text = texts.front();
        std::array<Column, Rows> state{};
        // A zero horizontal difference and no matches leave an ascending column unchanged.
        constexpr Size delay = 2;
        std::array<Carry, delay> history;
        history.fill({Pack::fill(1), {}});
        const std::array<Bits, Rows * width> empty{};
        std::array<const Bits*, delay> earlier;
        earlier.fill(empty.data());
        for (Size j = 0; j < text.size() + delay; ++j) {
            const Bits* previous = earlier.front();
            const auto last = history.front();
            const Bits* current = j < text.size() ? table + text.bytes[j] * pitch : empty.data();
            const auto across = [](Pack v) ALPAKA_LAMBDA_INLINE {
                return Pack([&](Size i) ALPAKA_LAMBDA_INLINE { return i < width ? Bits{} : Bits(v[i - width]); });
            };
            Carry carry{across(last.nonpositive), across(last.negative)};
            for (Size h = 0; h < Rows; ++h) {
                Pack match([&](Size i) ALPAKA_LAMBDA_INLINE {
                    return i < width ? current[h * width + i] : previous[h * width + i - width];
                });
                carry = state[h].step(match, carry);
            }
            for (Size i = 1; i < delay; ++i) {
                history[i - 1] = history[i];
                earlier[i - 1] = earlier[i];
            }
            history.back() = carry;
            earlier.back() = j < text.size() ? current + Rows * width : empty.data();
        }
        for (Size i = 0; i < count; ++i) {
            const Word& p = pattern(i);
            // Each dummy tick on the first stripe changed its sum by y - 1.
            Size score = text.size();
            for (const auto& y : history) score += y.nonpositive[i] + y.negative[i];
            for (Size h = 0; h < blocks(p.size()); ++h)
                score += state[h % Rows].sum(i + (h / Rows) * width, low_bits(std::min(bits, p.size() - h * bits)));
            result.put(text, p, score);
        }
    }

    /// A word x^k settles its pairs by the number of occurrences of x in the other word.
    void runs(Triangle result) const {
        if constexpr (lanes >= 8) {
            // Group writes by run. When the runs lead the input, each worker owns whole
            // result rows. One SIMD comparison counts matches in a block of bytes.
            for (const Word& run : group) {
                const Byte c = run.size() ? run.bytes.front() : 0;
                for (const auto& text : texts) {
                    if (&text <= &run) continue;
                    auto rest = text.bytes;
                    Size hits = 0;
                    while (rest.size() >= bits) {
                        const auto block = load<Simd<Byte, bits>>(rest.data());
                        hits += alpaka::popcount((block == c).toBits());
                        rest = rest.subspan(bits);
                    }
                    hits += std::count(rest.begin(), rest.end(), c);
                    result.put(run, text, std::max(run.size(), text.size()) - std::min(run.size(), hits));
                }
            }
            return;
        }
        for (const Word& text : texts) {
            std::array<Size, 256> hits{};
            for (Byte c : text.bytes) ++hits[c];
            for (const Word& run : group) {
                if (&run >= &text) break;
                const Size n = run.size() ? hits[run.bytes.front()] : 0;
                result.put(run, text, std::max(run.size(), text.size()) - std::min(run.size(), n));
            }
        }
    }

    void evaluate(Triangle result) const {
        if (height == 0) return runs(result);
        if (height == 1) return flat<flat_registers>(result);
        if constexpr (lanes >= 4 && lanes % 2 == 0) {
            if (height >= 6 && height <= max_height && count <= lanes / 2) {
                if constexpr (lanes >= 8)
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
        (this->*scans[height < scans.size() ? height : 0])(result);
    }
};

struct Solve {
    ALPAKA_FN_ACC void operator()(onAcc::concepts::Acc auto const& acc, const Tile* tiles, Size count,
                                 Size* next, Triangle result) const {
        // Take tiles in list order, even on runtimes that give each worker a local
        // range of dynamic blocks and steal only when that range is empty.
        for (Size i = acc[layer::block].idx().x(); i < count; i = onAcc::atomicAdd(acc, next, Size{1}))
            tiles[i].evaluate(result);
    }
};

/// A batch of short texts amortizes mask construction without tying up one worker for long.
Size batch_size(Words texts) {
    Size n = 1, bytes = texts.front().size();
    while (n < texts.size() && bytes + texts[n].size() <= 384) bytes += texts[n++].size();
    return n;
}

void rectangle(std::vector<Tile>& tiles, Words patterns, Words texts) {
    for (Size k = 0; k < patterns.size(); k += lanes) {
        const Size count = std::min<Size>(lanes, patterns.size() - k);
        for (Size j = 0; j < texts.size();) {
            // A partial pack can use both stripes for a single text.
            const Size n = count == lanes ? batch_size(texts.subspan(j)) : 1;
            tiles.push_back({texts.subspan(j, n), patterns, k, count, blocks(patterns[k].size())});
            j += n;
        }
    }
}

void solve(char** input, Triangle result) {
    std::vector<Word> words;
    words.reserve(result.count);
    for (unsigned i = 0; i < result.count; ++i)
        words.push_back({{reinterpret_cast<const Byte*>(input[i]), std::strlen(input[i])}, i});
    auto rest = std::ranges::partition(words, &Word::uniform);
    std::ranges::sort(rest, std::greater{}, &Word::size);
    const Words texts{rest};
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
            rectangle(tiles, longer.first(full), group);
            rectangle(tiles, group, longer.subspan(full));
        }
        groups.push_back(group);
        // For an odd group each owner has the same number of pairs. Two adjacent
        // half packs can advance together if all columns have the same height and length.
        const bool pair = lanes >= 8 && n % 2 != 0 && n <= lanes + 1 && height >= 6 && height <= max_height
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
    auto remaining = std::span{rest}.subspan(start);
    while (!remaining.empty()) {
        std::array<Byte, flat_registers * lanes> next{};
        Size used = 0, n = 0;
        for (Word& p : remaining) {
            Size k = 0;
            while (k < used && next[k] + p.size() > bits) ++k;
            if (k == next.size()) break;
            p.slot = k;
            p.offset = next[k];
            next[k] += p.size() + 2; // Two guard rows, unless this is the last pattern in the lane.
            used = std::max(used, k + 1);
            ++n;
        }
        const Words patterns = remaining.first(n);
        remaining = remaining.subspan(n);
        const Size end = texts.size() - remaining.size() - 1;
        for (Size i = 0; i < end;) {
            Size batch = i < start ? batch_size(texts.subspan(i, start - i)) : std::min<Size>(6, end - i);
            if (used <= 2 * lanes && batch == 1 && i + 1 < end && texts[i].size() == texts[i + 1].size())
                batch = 2;
            tiles.push_back({texts.subspan(i, batch), patterns, 0, used, 1});
            i += batch;
        }
    }
    const Words runs = Words{words}.first(words.size() - texts.size());
    if (!runs.empty()) {
        if constexpr (lanes >= 8) {
            for (Size i = 0; i < runs.size(); i += 3)
                tiles.push_back({words, runs.subspan(i, std::min<Size>(3, runs.size() - i)), 0, 0, 0});
        } else {
            for (Size i = 0; i < words.size(); i += 4)
                tiles.push_back({Words{words}.subspan(i, std::min<Size>(4, words.size() - i)), runs, 0, 0, 0});
        }
    }

    constexpr auto backend = std::get<0>(onHost::allBackends(onHost::enabledDeviceSpecs, exec::enabledExecutors));
    static auto device = onHost::makeDeviceSelector(backend).makeDevice(0);
    static auto queue = device.makeQueue(queueKind::blocking);
    constexpr auto executor = getExecutor(backend);
    const Size workers = std::min<Size>(tiles.size(), device.getConcurrency(executor));
    // A group of similar tiles can straddle two waves. Reverse alternate waves
    // to separate such tiles in the queue, without estimating or sorting their costs.
    for (Size i = workers; i < tiles.size(); i += 2 * workers)
        std::reverse(tiles.begin() + i, tiles.begin() + std::min(i + workers, tiles.size()));
    alignas(getCachelineSize(api::host, deviceKind::cpu)) Size next = workers;
    queue.enqueue(onHost::ThreadSpec{Vec{workers}, Vec{Size{1}}, executor},
                  KernelBundle{Solve{}, tiles.data(), tiles.size(), &next, result});
}
} // namespace

struct distances_result_t {
    long* distances;
    int count;
};

extern "C" distances_result_t* distances(char** words, int count) noexcept {
    const Size pairs = Size(count) * (count - 1) / 2;
    auto* out = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    *out = {static_cast<long*>(std::malloc(sizeof(long) * pairs)), static_cast<int>(pairs)};
    if (pairs) solve(words, {Size(count), out->distances});
    return out;
}
