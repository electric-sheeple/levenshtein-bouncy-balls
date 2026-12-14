/** Give each eliancode CUDA implementation one host list and return a new array of long values. */
#include "list.hpp"

#include <lev_gpu.h>

template<auto run>
distances_result_t* eliancode(char** input, int count) {
    return lev::make_list(input, count, [](char** words, lev::Triangle result) {
        const auto* scores = run(words, result.count, 1);
        std::copy_n(scores, result.count * (result.count - 1) / 2, result.output);
    });
}

/// lev_gpu_shortcuts.cu: striped columns with shortcuts.
distances_result_t* eliancode_striped_list(char** input, int count) {
    return eliancode<lev_gpu_run>(input, count);
}

/// lev_gpu.cu: packed columns. The build puts this source in the namespace `packed`.
namespace packed {
decltype(::lev_gpu_run) lev_gpu_run;
}

distances_result_t* eliancode_packed_list(char** input, int count) {
    return eliancode<packed::lev_gpu_run>(input, count);
}
