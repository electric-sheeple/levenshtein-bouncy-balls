# Build the static library `levenshtein` from levenshtein.cpp and the program `check` that checks its distances.
# The alpaka options of the build enable the backends. The library uses the first enabled backend.
#
#   CUDA:                cmake -S . -B build/cuda -DCMAKE_BUILD_TYPE=Release -DCMAKE_CUDA_ARCHITECTURES=<for example 121>
#                              -Dalpaka_DEP_CUDA=ON -Dalpaka_DEP_OMP=OFF -Dalpaka_HOST_Cpu=OFF -Dalpaka_HOST_NumaCpu=OFF
#   CPU, OpenMP blocks:  cmake -S . -B build/omp -DCMAKE_BUILD_TYPE=Release
#   CPU, one thread:     cmake -S . -B build/serial -DCMAKE_BUILD_TYPE=Release -Dalpaka_DEP_OMP=OFF
cmake_minimum_required(VERSION 3.25)
project(levenshtein LANGUAGES CXX)

set(LEV_ALPAKA "${CMAKE_CURRENT_LIST_DIR}/third_party/alpaka" CACHE PATH "The alpaka checkout")
set(LEV_CPU_ARCH native CACHE STRING "CPU target passed to -march")
set(LEV_WARPS_PER_BLOCK 1 CACHE STRING "The most warps of a thread block on a GPU")
set(LEV_SOURCE levenshtein.cpp CACHE STRING "The source of the library: levenshtein.cpp, multicore.cpp or a file in forms/")
add_subdirectory("${LEV_ALPAKA}" alpaka)

add_library(levenshtein STATIC ${LEV_SOURCE})
# A static library passes alpaka on to the link of its users only. check.cpp needs no alpaka header.
target_link_libraries(levenshtein PRIVATE alpaka::alpaka)
target_compile_definitions(levenshtein PRIVATE LEV_WARPS_PER_BLOCK=${LEV_WARPS_PER_BLOCK})
target_compile_options(levenshtein PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-march=${LEV_CPU_ARCH}>)
alpaka_finalize(levenshtein)

add_executable(check check.cpp)
target_compile_features(check PRIVATE cxx_std_20)
target_link_libraries(check PRIVATE levenshtein)
