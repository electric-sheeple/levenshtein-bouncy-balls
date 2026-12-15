# Build the static library `levenshtein` and the program `check` that checks its distances.
# `levenshtein.cpp` and `levenshtein_tiled.cpp` build one shared library for each CMake-enabled
# Alpaka API and select a backend at runtime. The launch options enable the backends.
#
#   CUDA + CPU:          cmake -S . -B build/cuda -DCMAKE_BUILD_TYPE=Release -DCMAKE_CUDA_ARCHITECTURES=<for example 80>
#                              -Dalpaka_DEP_CUDA=ON -Dalpaka_DEP_OMP=OFF
#   CPU, OpenMP blocks:  cmake -S . -B build/omp -DCMAKE_BUILD_TYPE=Release
#   CPU, one thread:     cmake -S . -B build/serial -DCMAKE_BUILD_TYPE=Release -Dalpaka_DEP_OMP=OFF
cmake_minimum_required(VERSION 3.25)
project(levenshtein LANGUAGES CXX)

set(LEV_ALPAKA "${CMAKE_CURRENT_LIST_DIR}/third_party/alpaka" CACHE PATH "The alpaka checkout")
set(LEV_WARPS_PER_BLOCK 1 CACHE STRING "The most warps of a thread block on a GPU")
set(LEV_SOURCE levenshtein.cpp CACHE STRING "The source of the library: levenshtein.cpp, levenshtein_tiled.cpp, multicore.cpp or a file in forms/")
add_subdirectory("${LEV_ALPAKA}" alpaka)
get_filename_component(LEV_SOURCE_NAME "${LEV_SOURCE}" NAME)

set(LEV_RUNTIME_SOURCES levenshtein.cpp levenshtein_tiled.cpp)

if(LEV_SOURCE_NAME IN_LIST LEV_RUNTIME_SOURCES)
    set(LEV_ALPAKA_LIB_TARGETS "")
    set(LEV_ALPAKA_BUILT_APIS "")
    set(ALPAKA_API_LIST Host Cuda Hip OneApi)
    foreach(api IN LISTS ALPAKA_API_LIST)
        string(TOLOWER "${api}" api_lower)
        if(TARGET alpaka::${api_lower})
            set(lib_target "levenshtein_alpaka_${api_lower}")
            add_library(${lib_target} SHARED "${LEV_SOURCE}")
            target_include_directories(${lib_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
            target_compile_definitions(${lib_target} PRIVATE
                ALPAKA_USE_API=${api}
                LEV_WARPS_PER_BLOCK=${LEV_WARPS_PER_BLOCK})
            target_link_libraries(${lib_target} PRIVATE alpaka::${api_lower})
            target_compile_options(${lib_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-march=native>)
            alpaka_finalize(${lib_target})
            set_target_properties(${lib_target} PROPERTIES LINKER_LANGUAGE CXX)
            list(APPEND LEV_ALPAKA_LIB_TARGETS "${lib_target}")
            list(APPEND LEV_ALPAKA_BUILT_APIS "${api_lower}")
        endif()
    endforeach()
    if(NOT LEV_ALPAKA_LIB_TARGETS)
        message(FATAL_ERROR "No Alpaka API target is available")
    endif()
    string(REPLACE ";" "," LEV_ALPAKA_BUILT_APIS "${LEV_ALPAKA_BUILT_APIS}")

    add_library(levenshtein STATIC dispatcher.cpp)
    target_compile_features(levenshtein PUBLIC cxx_std_20)
    target_compile_definitions(levenshtein PRIVATE LEV_ALPAKA_BUILT_APIS="${LEV_ALPAKA_BUILT_APIS}")
    target_link_libraries(levenshtein PUBLIC ${CMAKE_DL_LIBS})
    add_dependencies(levenshtein ${LEV_ALPAKA_LIB_TARGETS})
else()
    add_library(levenshtein STATIC ${LEV_SOURCE})
    target_link_libraries(levenshtein PRIVATE alpaka::alpaka)
    target_compile_definitions(levenshtein PRIVATE LEV_WARPS_PER_BLOCK=${LEV_WARPS_PER_BLOCK})
    target_compile_options(levenshtein PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-march=native>)
    alpaka_finalize(levenshtein)
endif()

add_executable(check check.cpp)
target_compile_features(check PRIVATE cxx_std_20)
target_link_libraries(check PRIVATE levenshtein)
if(LEV_SOURCE_NAME IN_LIST LEV_RUNTIME_SOURCES)
    target_compile_definitions(check PRIVATE LEV_RUNTIME_BACKEND)
    add_dependencies(check ${LEV_ALPAKA_LIB_TARGETS})
endif()
