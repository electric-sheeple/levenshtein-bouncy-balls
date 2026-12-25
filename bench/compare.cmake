# Build any subset of the experiments against the same oracle and checked timing loop.
if(NOT LEV_BACKEND OR LEV_EXPERIMENT)
    message(FATAL_ERROR "Use LEV_COMPARE with an explicit LEV_BACKEND and no LEV_EXPERIMENT")
endif()
# Never put the executable named "compare" on the compiler search path for <compare>.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
enable_language(C)
set(LEV_REFERENCE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/languages/levenshtein/c" CACHE PATH
    "Directory containing the bddicken/languages C reference")
add_library(oracle STATIC "${LEV_REFERENCE}/levenshtein.c")
# The original-rules entry exports both names too. Keep the oracle independent.
target_compile_definitions(oracle PUBLIC levenshtein_distance=reference_distance PRIVATE distances=c_distances)
target_compile_options(oracle PRIVATE $<$<C_COMPILER_ID:Clang>:-Wno-header-guard>)
option(LEV_RAW_TRIALS "Print individual trial times before each comparison median" OFF)
add_executable(compare bench/compare.cpp)
target_include_directories(compare PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_include_directories(compare SYSTEM PRIVATE "${LEV_REFERENCE}")
target_compile_features(compare PRIVATE cxx_std_23)
target_compile_definitions(compare PRIVATE LEV_EXPERIMENTS
    $<$<BOOL:${LEV_RAW_TRIALS}>:LEV_RAW_TRIALS>
    LEV_TOOLCHAIN="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}, ${LEV_BACKEND}")
target_link_libraries(compare PRIVATE oracle)
if(LEV_BACKEND STREQUAL "omp")
    find_package(OpenMP REQUIRED COMPONENTS CXX)
    target_link_libraries(compare PRIVATE OpenMP::OpenMP_CXX)
    target_compile_definitions(compare PRIVATE RACE_MULTICORE)
elseif(NOT LEV_BACKEND STREQUAL "serial")
    target_compile_definitions(compare PRIVATE WARM_UP_DEVICE)
endif()

set(declarations "")
set(entries "")
set(algorithms "")
set(seen "")
list(GET LEV_COMPARE 0 first)
foreach(name IN LISTS LEV_COMPARE)
    if(name IN_LIST seen)
        message(FATAL_ERROR "Duplicate experiment: ${name}")
    endif()
    list(APPEND seen "${name}")
    set(algorithm "")
    if(LEV_BACKEND STREQUAL "hybrid")
        if(NOT DEFINED hybrid_${name})
            message(FATAL_ERROR "Unknown hybrid entry: ${name}")
        endif()
        set(symbol "${hybrid_${name}}")
    elseif(DEFINED algorithm_${name})
        # A single dispatcher owns both plugins. Select the algorithm outside the timed call.
        set(algorithm "${algorithm_${name}}")
        list(APPEND algorithms "${algorithm}")
        set(symbol distances)
    else()
        lev_source("${name}" source)
        string(MAKE_C_IDENTIFIER "entry_${name}" symbol)
        lev_library(${symbol} "${source}" "${plan_${name}}")
        # As in build.sh, rename only the exported function, not the struct member of the same name.
        add_custom_command(TARGET ${symbol} POST_BUILD
            COMMAND "${CMAKE_OBJCOPY}" --redefine-sym "distances=${symbol}" "$<TARGET_FILE:${symbol}>" VERBATIM)
        target_link_libraries(compare PRIVATE ${symbol})
    endif()
    if(NOT symbol STREQUAL "distances")
        string(APPEND declarations "extern \"C\" decltype(distances) ${symbol};\n")
    endif()
    string(APPEND entries "    {\"${name}\", ${symbol}, \"${algorithm}\"},\n")
    if(name STREQUAL "${first}")
        # The control is the same function and selection as the first entry.
        string(APPEND entries "    {\"${name}-control\", ${symbol}, \"${algorithm}\"},\n")
    endif()
endforeach()

if(LEV_BACKEND STREQUAL "hybrid")
    target_link_libraries(compare PRIVATE levenshtein)
elseif(algorithms)
    set(LEV_ALGORITHMS "${algorithms}")
    add_subdirectory(experiments/runtime)
    target_sources(compare PRIVATE bench/runtime.cpp)
    target_compile_definitions(compare PRIVATE LEV_COMPARE_RUNTIME LEV_BACKEND="${LEV_BACKEND}")
    target_link_libraries(compare PRIVATE levenshtein)
endif()
file(CONFIGURE OUTPUT generated/experiment_entries.hpp CONTENT
"@declarations@
const std::vector<Candidate> experiments{
@entries@};
" @ONLY)
