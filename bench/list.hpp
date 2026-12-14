/** The result of one list call in the C interface of bddicken/languages, for the adapters of the competitors. */
#pragma once

#include <algorithm>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>

extern "C" {
#include "levenshtein.h"
}

namespace lev {

/// The upper triangle stores the distances in the original input order.
struct Triangle {
    std::size_t count;
    long* output;

    void put(std::size_t a, std::size_t b, std::size_t distance) const noexcept {
        const auto [i, j] = std::minmax(a, b);
        assert(i < j && j < count);
        output[i * (2 * count - 1 - i) / 2 + j - i - 1] = static_cast<long>(distance);
    }
};

/// The C caller owns both allocations. Return a non-null array for an empty triangle.
inline distances_result_t* make_list(char** input, int count, std::invocable<char**, Triangle> auto solve) noexcept {
    if (count < 0 || (count != 0 && !input)) return nullptr;
    const auto pairs = std::int64_t{count} * (count - 1LL) / 2;
    if (!std::in_range<int>(pairs)) return nullptr;
    auto* out = static_cast<distances_result_t*>(std::malloc(sizeof(distances_result_t)));
    if (!out) return nullptr;
    out->count = static_cast<int>(pairs);
    out->distances = static_cast<long*>(std::malloc(sizeof(long) * std::max(1, out->count)));
    if (out->distances) {
        try {
            if (count > 1) solve(input, Triangle{static_cast<std::size_t>(count), out->distances});
            return out;
        } catch (...) {
            std::free(out->distances);
        }
    }
    std::free(out);
    return nullptr;
}

} // namespace lev
