/** Adapters for Edlib, RapidFuzz and StringZilla in the CPU race. Each list call pays for all of its own preparation. */
#include "list.hpp"

#include <edlib.h>
#include <rapidfuzz/distance/Levenshtein.hpp>
#include <stringzilla/levenshtein.h>

#include <functional>
#include <numeric>
#include <stdexcept>
#include <string_view>
#include <vector>

using Size = std::size_t;

/// Edlib takes one pair. The driver charges the list traversal to this function.
std::uint64_t edlib_pair(const char* a, Size m, const char* b, Size n) {
    if (!std::in_range<int>(m) || !std::in_range<int>(n)) throw std::length_error("The input exceeds the Edlib limit.");
    const auto result = edlibAlign(a, static_cast<int>(m), b, static_cast<int>(n), edlibDefaultAlignConfig());
    if (result.status != EDLIB_STATUS_OK) throw std::runtime_error("Edlib failed.");
    const int distance = result.editDistance;
    edlibFreeAlignResult(result);
    return distance;
}

/// RapidFuzz caches one pattern per row and scores only the upper triangle.
distances_result_t* rapidfuzz_list(char** input, int count) {
    return lev::make_list(input, count, [](char** words, lev::Triangle out) {
        const std::vector<std::string_view> views(words, words + out.count);
        for (Size i = 0; i + 1 < out.count; ++i) {
            const rapidfuzz::CachedLevenshtein scorer(views[i]);
            for (Size j = i + 1; j < out.count; ++j)
                out.put(i, j, scorer.distance(views[j]));
        }
    });
}

namespace {

// The generic header-only entry points return sz_missing_library_k. Select the CPU implementation explicitly.
#if STRINGZILLA_TARGET_NEON
constexpr auto prepare = sz_levenshtein_engine_init_neon;
constexpr auto compare = sz_levenshtein_distances_neon;
#elif STRINGZILLA_TARGET_ICELAKE
constexpr auto prepare = sz_levenshtein_engine_init_icelake;
constexpr auto compare = sz_levenshtein_distances_icelake;
#elif STRINGZILLA_TARGET_SKYLAKE
constexpr auto prepare = sz_levenshtein_engine_init_skylake;
constexpr auto compare = sz_levenshtein_distances_skylake;
#elif STRINGZILLA_TARGET_HASWELL
constexpr auto prepare = sz_levenshtein_engine_init_haswell;
constexpr auto compare = sz_levenshtein_distances_haswell;
#else
#error "The race needs a supported StringZilla SIMD implementation."
#endif

} // namespace

/// Give each engine one query and only the remaining candidates. This avoids computing the lower triangle.
distances_result_t* stringzilla_list(char** input, int count) {
    return lev::make_list(input, count, [](char** words, lev::Triangle out) {
        std::vector<Size> order(out.count);
        std::iota(order.begin(), order.end(), Size{0});
        std::vector<sz_string_view_t> views;
        for (auto i : order) views.push_back({words[i], std::string_view(words[i]).size()});
        std::ranges::sort(order, std::greater{}, [&](Size i) { return views[i].length; });
        std::vector<sz_string_view_t> sorted;
        for (auto i : order) sorted.push_back(views[i]);

        std::vector<sz_size_t> scores(out.count);
        for (Size i = 0; i + 1 < out.count; ++i) {
            sz_strings_view_t pattern, candidates;
            sz_strings_from_string_views(sorted.data() + i, 1, &pattern);
            sz_strings_from_string_views(sorted.data() + i + 1, out.count - i - 1, &candidates);
            sz_levenshtein_engine_t engine{};
            if (prepare(&engine, &pattern, sz_levenshtein_bytes_k, nullptr, nullptr) != sz_success_k)
                throw std::runtime_error("StringZilla cannot prepare the query.");
            // The candidates are no longer than the query. Substitutions and deletions cost at most its length.
            const auto status = compare(&engine, &candidates, nullptr, nullptr, sorted[i].length,
                                        scores.data(), sizeof(sz_size_t) * out.count, nullptr);
            sz_levenshtein_engine_free(&engine, nullptr);
            if (status != sz_success_k) throw std::runtime_error("StringZilla cannot score the candidates.");
            for (Size j = i + 1; j < out.count; ++j)
                out.put(order[i], order[j], scores[j - i - 1]);
        }
    });
}
