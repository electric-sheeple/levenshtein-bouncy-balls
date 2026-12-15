// The dispatcher and the C oracle each declare distances_result_t. Keep their headers in separate TUs.
#include "../experiments/runtime/backend.hpp"

#include <stdexcept>

void select_runtime(std::string_view algorithm) {
    if (!lev::selectAlgorithm(algorithm))
        throw std::runtime_error("Cannot load " + std::string(algorithm) + ": " + lev::loadError());
    const auto& names = lev::backendNames();
    if (names.empty()) throw std::runtime_error("No backend for " + std::string(algorithm));

    // The OpenMP build also exposes the serial executor. Device builds enable just one API.
    constexpr std::string_view backend = LEV_BACKEND;
    const std::string_view name = backend == "omp" ? "host:cpu:cpuOmpBlocks"
                                : backend == "serial" ? "host:cpu:cpuSerial" : std::string_view(names.front());
    if (!lev::selectBackend(name)) throw std::runtime_error("Cannot select " + std::string(name));
}
