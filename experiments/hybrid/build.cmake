# The same solver goes through the native compiler for OpenMP and through
# NVCC for CUDA. Keep -fopenmp and its runtime off the CUDA host compiler.
find_package(OpenMP REQUIRED COMPONENTS CXX)
foreach(api IN ITEMS host cuda)
    add_library(${api}_part STATIC experiments/hybrid/hybrid.cpp)
    target_link_libraries(${api}_part PRIVATE alpaka::${api})
    target_include_directories(${api}_part PRIVATE "${PROJECT_SOURCE_DIR}")
    if(api STREQUAL "cuda")
        lev_gpu_plan(cuda_part "")
        target_compile_definitions(cuda_part PRIVATE LEV_CUDA_PART ALPAKA_DISABLE_Host_Cpu)
    else()
        lev_cpu_plan(host_part)
        target_compile_options(host_part PRIVATE -march=${LEV_CPU_ARCH})
        target_link_libraries(host_part PRIVATE OpenMP::OpenMP_CXX)
    endif()
    alpaka_finalize(${api}_part)
    # As in the comparison driver, rename only the exported function.
    add_custom_command(TARGET ${api}_part POST_BUILD
        COMMAND "${CMAKE_OBJCOPY}" --redefine-sym "distances=${api}_distances" "$<TARGET_FILE:${api}_part>" VERBATIM)
endforeach()
add_library(levenshtein STATIC experiments/hybrid/entries.cpp)
target_link_libraries(levenshtein PRIVATE host_part cuda_part)

# Only the wrapper needs rebuilding when a tuner changes the crossover.
set(LEV_HYBRID_MIN_WORDS "" CACHE STRING "Use the three-way split from this list size (empty: original split)")
if(NOT LEV_HYBRID_MIN_WORDS STREQUAL "")
    if(NOT LEV_HYBRID_MIN_WORDS MATCHES "^(0|[1-9][0-9]*)$" OR LEV_HYBRID_MIN_WORDS GREATER 65536)
        message(FATAL_ERROR "LEV_HYBRID_MIN_WORDS must be empty or an integer from 0 to 65536")
    endif()
    target_compile_definitions(levenshtein PRIVATE LEV_HYBRID_MIN_WORDS=${LEV_HYBRID_MIN_WORDS})
endif()

# One binary compares the split with each individual backend and the same
# split run without overlap. Every entry uses the same two solver objects.
set(hybrid_final distances)
set(hybrid_omp host_distances)
set(hybrid_cuda cuda_distances)
set(hybrid_sequential sequential)
set(hybrid_runs-only runs_only)
set(hybrid_over-256 over_256)
set(hybrid_over-64 over_64)
set(hybrid_one-queue one_queue)
set(hybrid_three-way three_way)
