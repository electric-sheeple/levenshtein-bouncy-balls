#include "backend.hpp"

// two_rows.cpp is compiled with `distances=fisher_distances` so that this
// shared library does not export a conflicting `distances` symbol.
extern "C" distances_result_t* fisher_distances(char** words, int count) noexcept;

extern "C" int lev_alpaka_backend_count() noexcept {
    return 1;
}

extern "C" char const* lev_alpaka_backend_name(int index) noexcept {
    return index == 0 ? "host:cpu:cpuSerial" : nullptr;
}

extern "C" int lev_alpaka_backend_available(int index) noexcept {
    return index == 0 ? 1 : 0;
}

extern "C" distances_result_t* lev_alpaka_compute(int index, char** words, int count) noexcept {
    if (index != 0 || count < 0 || (count && !words)) return nullptr;
    return fisher_distances(words, count);
}
