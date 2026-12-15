/**
 * Two-row Wagner–Fischer for https://github.com/bddicken/languages/tree/main/levenshtein
 * One thread computes one pair at a time. Each pair allocates two rows of its own.
 *
 * Headers: https://github.com/electric-sheeple/alpaka/tree/integration/levenshtein (516a0d29b)
 * g++-15 -march=native -std=c++23 -O3 -Ofast -DNDEBUG -Ialpaka/include -c two_rows.cpp
 * The race against the programs of that benchmark: https://github.com/electric-sheeple/levenshtein-bouncy-balls
 */
#include <alpaka/Simd.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <numeric>
#include <string_view>
#include <vector>

namespace {

// A pack holds four cells. The serial insertion limits the time of a row.
// A wider pack is slower on the x86 CPUs of the race.
constexpr std::size_t lanes = 4;
using Costs = alpaka::Simd<int, lanes>;

Costs load(const int* cells) {
    Costs costs;
    costs.copyFrom(cells, alpaka::AutoAligned{});
    return costs;
}

int distance(std::string_view columns, std::string_view rows) {
    if (columns.size() > rows.size()) std::swap(columns, rows);
    const std::size_t m = columns.size();
    std::vector<int> previous(m + 1), current(m + 1);
    std::iota(previous.begin(), previous.end(), 0);
    for (char c : rows) {
        current[0] = previous[0] + 1;
        std::size_t j = 0;
        // A deletion and a substitution read only the previous row. One pack computes them for all its lanes.
        // An insertion reads the cell on the left. The inner loop applies it in column order.
        for (; j + lanes <= m; j += lanes) {
            const Costs substitution([&](auto k) { return int(columns[j + k] != c); });
            const auto& above = (load(&previous[j + 1]) + 1).min(load(&previous[j]) + substitution);
            for (std::size_t k = 0; k < lanes; ++k)
                current[j + k + 1] = std::min(current[j + k] + 1, above[k]);
        }
        for (; j < m; ++j)
            current[j + 1] = std::min({current[j] + 1, previous[j + 1] + 1, previous[j] + (columns[j] != c)});
        previous.swap(current);
    }
    return previous[m];
}

} // namespace

extern "C" int levenshtein_distance(const char* a, const char* b) noexcept { return distance(a, b); }

// The result of bddicken/languages. The caller frees the distance array first, then the result.
struct distances_result_t {
    long* distances;
    int count;
};

extern "C" distances_result_t* distances(char** words, int count) noexcept {
    const int pairs = count * (count - 1) / 2;
    auto* result = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    *result = {static_cast<long*>(std::malloc(sizeof(long) * pairs)), pairs};
    long* next = result->distances;
    for (int i = 0; i < count; ++i)
        for (int j = i + 1; j < count; ++j) *next++ = levenshtein_distance(words[i], words[j]);
    return result;
}
