#!/usr/bin/env bash
# Build the driver of one race into build/<race>/compare. Each build starts from an empty directory.
#
# Usage: bench/build.sh cpu|multicore|gpu [CMake options, for example -DLEV_SOURCE=experiments/multicore.cpp]
#
# Requirements of all races:
#   - Clang 22 as clang-22 and clang++-22, with libstdc++ 15.
#   - CMake 3.25 or later, objcopy and the hwloc development files.
#   - The sources of bench/fetch.sh in third_party/, or in the directory that LEV_THIRD_PARTY names.
# Requirements of the CPU race:
#   - rustc 1.97 or later. RUSTC names the compiler. The default is rustc-1.97.
# Requirements of the multicore race:
#   - OpenMP. Set LEV_ALPAKA_ONLY=1 to build just the candidate and its control.
#   - LEV_COMPARE_ROUTES=1 compares A1, the original CPU form and Route B.
#     Set it to serial for the same entries with the serial executor (use one thread).
#   - LEV_COMPARE_ROUTES=a2 compares A2, A1 and Route B. Use a2-serial for the serial executor.
#   - LEV_COMPARE_ROUTES=a2-width compares both A2 mask feeds at one and two scans.
#     LEV_A2_BUILD selects the target below; a2-width-reverse reverses link order and the candidate list.
# Requirements of both CPU races:
#   - On x86-64, Python 3 for the eliancode kernels.
# Requirements of the GPU race:
#   - CUDA_HOME names the CUDA toolkit. CUDA_ARCH names the GPU target, for example sm_121.
#   - GCC 15 as gcc-15 and g++-15. It is the host compiler of NVCC.
#   - Set LEV_ALPAKA_ONLY=1 to build just the candidate and its control.
#   - LEV_COMPARE_ROUTES=a2 compares A2 and the original GPU form.
#
# The host decides three entries. The script names each entry that it leaves out.
#   - eliancode in the CPU race needs x86-64 with AVX2.
#   - JuliaScript needs x86-64 with AVX-512 F and VL.
#   - The StringZilla warp adapter needs sm_80 or later. Its lane sum uses the redux instruction.
set -euo pipefail

race=${1:?Supply the race: cpu, multicore or gpu.}
shift
if [[ $race != cpu && $race != multicore && $race != gpu ]]; then
    echo "Unknown race: $race. Supply cpu, multicore or gpu." >&2
    exit 1
fi
root=$(cd "$(dirname "$0")/.." && pwd)
bench=$root/bench
out=$root/build/$race
sources=${LEV_THIRD_PARTY:-$root/third_party}
if [[ ! -d $sources ]]; then
    echo "$sources does not exist. Run bench/fetch.sh first." >&2
    exit 1
fi
cd "$sources"
sha256sum --quiet --ignore-missing -c "$bench/sources.sha256"
rm -rf "$out"
mkdir -p "$out"

oracle_arch=native
flags=(-std=c++23 -O3 -march=native -DNDEBUG -isystem "$PWD/languages/levenshtein/c")
objects=()
driver=("$bench/compare.cpp")
race_flags=("-DRACE_${race^^}")
toolchain="Clang $(clang++-22 -dumpversion)"

# The CMake options select the source and backend of each library.
library() {
    local name=$1 cc=$2 cxx=$3
    shift 3
    if ! { CC=$cc CXX=$cxx cmake -S "$root" -B "$out/$name" -DCMAKE_BUILD_TYPE=Release \
               -DLEV_ALPAKA="$PWD/alpaka" "$@" &&
           cmake --build "$out/$name" --target levenshtein; } > "$out/$name.log" 2>&1; then
        tail -n 40 "$out/$name.log" >&2
        echo "The build of $name failed. The log is $out/$name.log." >&2
        exit 1
    fi
    local archive=$out/$name/liblevenshtein.a
    if [[ $name == levenshtein ]]; then
        # The runtime experiment finds its plugins beside the executable.
        local plugin
        for plugin in "$out/$name"/liblevenshtein_alpaka_*.so; do
            if [[ -f $plugin ]]; then cp "$plugin" "$out/"; fi
        done
    else
        objcopy --redefine-sym distances="${name}_list" "$archive" "$out/$name.a"
        archive=$out/$name.a
    fi
    objects+=("$archive" -lhwloc -ldl)
}

# The predefined macros of the native target decide the x86 entries.
native=$(clang++-22 -march=native -dM -E -x c++ /dev/null)
has() {
    grep -q "^#define $1 1$" <<< "$native"
}

eliancode() {
    if has __x86_64__ && has __AVX2__; then
        python3 eliancode/src/gen_cpu_kernels.py > "$out/eliancode_kernels.S"
        clang-22 -c "$out/eliancode_kernels.S" -o "$out/eliancode_kernels.o"
        clang++-22 "${flags[@]}" -DSHORTCUTS=1 -Ddistances=eliancode_list -c eliancode/src/lev_cpu.cpp \
            -o "$out/eliancode.o"
        objects+=("$out"/{eliancode.o,eliancode_kernels.o})
        driver+=(-DWITH_ELIANCODE)
    else
        echo "The $race race leaves out eliancode. It needs x86-64 with AVX2."
    fi
}

# Keep eight logical lanes. For the shared x86 builds, even the driver and C oracle must be portable.
a2_width() {
    local build=${LEV_A2_BUILD:-native} target=native extra= variant delay scans
    local order=(levenshtein g1 d2 g2)
    toolchain+=", A2 $build ($LEV_COMPARE_ROUTES)"
    case $build in
        native) ;;
        nosve) target=native+nosve ;;
        sve) extra=-msve-vector-bits=128 ;;
        avx2) extra="-mno-avx512f -mprefer-vector-width=256" ;;
        v2|v3|v4|v3-zen|v3-cascade|v4-128|v4-256|v4-256-r16|v4-256-r24|v4-256-r32|v4-r16)
            oracle_arch=x86-64-v2
            driver+=(-march="$oracle_arch")
            target=x86-64-${build%%-*}
            extra=-mtune=generic
            if [[ $build == v3-zen ]]; then extra="-mtune=znver5 -mprefer-vector-width=256"; fi
            if [[ $build == v3-cascade ]]; then extra="-mtune=cascadelake -mprefer-vector-width=256"; fi
            # Narrow the library's SIMD packs, not the backend's instruction set or register file.
            if [[ $build == v4-128 || $build == v4-256* ]]; then
                extra+=" $(clang++-22 -march="$target" -dM -E -x c++ /dev/null |
                    awk '/^#define __AVX512/ {printf "-U%s ", $2}')"
                if [[ $build == v4-128 ]]; then extra+="-U__AVX2__ -U__AVX__ "; fi
                extra+="-mprefer-vector-width=${build:3:3}"
            fi
            if [[ $build == *-r* ]]; then extra+=" -mllvm -stress-regalloc=${build##*-r}"; fi
            ;;
        *) echo "Unknown A2 build: $build" >&2; exit 1 ;;
    esac
    if [[ $LEV_COMPARE_ROUTES == a2-width-reverse ]]; then
        order=(g2 d2 g1 levenshtein)
        driver+=(-DREVERSE_A2)
    fi
    for variant in "${order[@]}"; do
        delay=true
        if [[ $variant == g* ]]; then delay=false; fi
        scans=1
        if [[ $variant == *2 ]]; then scans=2; fi
        library "$variant" clang-22 clang++-22 "$@" -DLEV_EXPERIMENT=route-a2 -DLEV_BACKEND=omp \
            -DLEV_CPU_ARCH="$target" -DCMAKE_CXX_FLAGS="$extra -DLEV_A2_DELAY=$delay -DLEV_A2_STREAMS=$scans"
    done
    driver+=(-DWITH_A2_WIDTH)
    objects+=(-fopenmp -pthread)
}

multicore() {
    local source=experiments/multicore.cpp backend=omp routes=${LEV_COMPARE_ROUTES:-0}
    case $routes in
        0) ;;
        a2-width|a2-width-reverse) a2_width "$@"; return ;;
        a2|a2-serial) source=experiments/route_a2.cpp ;;
        *) source=experiments/route_a1.cpp ;;
    esac
    if [[ $routes == serial || $routes == a2-serial ]]; then backend=serial; fi
    library levenshtein clang-22 clang++-22 -DLEV_SOURCE="$source" "$@" -DLEV_BACKEND="$backend"
    objects+=(-fopenmp -pthread)
    if [[ ${LEV_ALPAKA_ONLY:-0} != 1 ]]; then
        if [[ $routes == a2 || $routes == a2-serial ]]; then
            library route_a1 clang-22 clang++-22 "$@" -DLEV_EXPERIMENT=route-a1 -DLEV_BACKEND="$backend"
            driver+=(-DWITH_ROUTE_A1)
        else
            library patterns clang-22 clang++-22 "$@" -DLEV_EXPERIMENT=patterns -DLEV_BACKEND="$backend"
            driver+=(-DWITH_PATTERNS)
        fi
        if [[ $routes != 0 ]]; then
            library route_b clang-22 clang++-22 "$@" -DLEV_EXPERIMENT=multicore -DLEV_BACKEND="$backend"
            driver+=(-DWITH_ROUTE_B)
        else
            eliancode
        fi
    fi
}

cpu() {
    # The serial executor gives the alpaka entry one thread.
    library levenshtein clang-22 clang++-22 -DLEV_BACKEND=serial "$@"
    local rustc=${RUSTC:-rustc-1.97}
    local rust=("$rustc" --edition=2021 -C target-cpu=native -C opt-level=3 -C codegen-units=1)
    toolchain+=", rustc $("$rustc" --version | cut -d ' ' -f 2)"

    "${rust[@]}" --crate-type staticlib fast-levenshtein/src/lib.rs -o "$out/bitemyapp.a"
    objcopy --redefine-sym distances=bitemyapp_list "$out/bitemyapp.a"

    clang++-22 "${flags[@]}" -c can1357.cpp -o "$out/can1357.o"
    objcopy --redefine-sym distances=can1357_list "$out/can1357.o"

    # The gist uses the unstable feature portable_simd. RUSTC_BOOTSTRAP permits it for the crate `unchecked` only.
    RUSTC_BOOTSTRAP=unchecked "${rust[@]}" -C panic=abort --out-dir "$out" \
        --crate-type rlib --crate-name unchecked nekrolm-unsafe.rs
    "${rust[@]}" -C panic=abort --out-dir "$out" --crate-type staticlib "$bench/nekrolm.rs" \
        --extern unchecked="$out/libunchecked.rlib"

    clang++-22 "${flags[@]}" -Iedlib/edlib/include -c edlib/edlib/src/edlib.cpp -o "$out/edlib.o"
    clang++-22 "${flags[@]}" -isystem edlib/edlib/include -isystem rapidfuzz-cpp -DSTRINGZILLA_HEADER_ONLY=1 \
        -isystem StringZilla/c -isystem StringZilla/include -c "$bench/cpu_adapters.cpp" -o "$out/cpu_adapters.o"
    objects+=("$out"/{bitemyapp.a,can1357.o,libnekrolm.a,edlib.o,cpu_adapters.o})

    eliancode
    if has __x86_64__ && has __AVX512F__ && has __AVX512VL__; then
        clang-22 -O3 -march=native -c juliascript.ll -o "$out/juliascript.o"
        objcopy --redefine-sym levenshtein=juliascript_pair "$out/juliascript.o"
        objects+=("$out/juliascript.o")
        driver+=(-DWITH_JULIASCRIPT)
    else
        echo "The CPU race leaves out JuliaScript. It needs x86-64 with AVX-512 F and VL."
    fi
    # The Rust libraries need the dynamic loader and the thread library.
    objects+=(-ldl -pthread)
}

gpu() {
    local cuda=${CUDA_HOME:?Set CUDA_HOME to the CUDA toolkit.}
    local arch=${CUDA_ARCH:?Set CUDA_ARCH to the GPU target, for example sm_121.}
    local sm=${arch//[!0-9]/}
    # NVCC builds the library with the CUDA backend alone, because the library uses the first enabled backend.
    local backend=(gcc-15 g++-15 -DLEV_BACKEND=cuda
                   -DCMAKE_CUDA_COMPILER="$cuda/bin/nvcc" -DCMAKE_CUDA_HOST_COMPILER=g++-15 -DCMAKE_CUDA_ARCHITECTURES="$sm")
    local candidate=()
    if [[ ${LEV_COMPARE_ROUTES:-0} == a2 ]]; then candidate=(-DLEV_SOURCE=experiments/route_a2.cpp); fi
    library levenshtein "${backend[@]}" "${candidate[@]}" "$@"
    local nvcc=("$cuda/bin/nvcc" -std=c++20 -O3 -DNDEBUG -ccbin g++-15 -arch="$arch" -I"$PWD/languages/levenshtein/c")
    toolchain+=", NVCC $("$cuda/bin/nvcc" --version | sed -n 's/.*, V\([0-9.]*\)$/\1/p')"
    toolchain+=" with GCC $(g++-15 -dumpfullversion), $arch"
    local runtime=(-L"$cuda/lib64" -Wl,-rpath,"$cuda/lib64" -lcudart)
    if [[ ${LEV_ALPAKA_ONLY:-0} == 1 || ${LEV_COMPARE_ROUTES:-0} == a2 ]]; then
        # RACE_GPU also enables the third-party adapters and their input restrictions.
        race_flags=()
        if [[ ${LEV_ALPAKA_ONLY:-0} != 1 ]]; then
            library blocks "${backend[@]}" "$@" -DLEV_EXPERIMENT=blocks
            driver+=(-DWITH_BLOCKS)
        fi
        objects+=("${runtime[@]}")
        return
    fi

    "${nvcc[@]}" -Ddistances=sandsnip3r_list -c sandsnip3r.cu -o "$out/sandsnip3r.o"

    # The striped source includes the x86 intrinsic header but uses no x86 intrinsics.
    sed '/^#include <immintrin.h>/d' eliancode/src/lev_gpu_shortcuts.cu > "$out/eliancode_striped.cu"
    "${nvcc[@]}" -DSPLIT=1 -DLANES=384 -Ieliancode/src -c "$out/eliancode_striped.cu" -o "$out/eliancode_striped.o"
    # The two eliancode sources define different kernels and types with the same names.
    sed '/^#include "lev_gpu.h"/a namespace packed {
         $a }' eliancode/src/lev_gpu.cu > "$out/eliancode_packed.cu"
    "${nvcc[@]}" -DSPLIT=1 -Ieliancode/src -c "$out/eliancode_packed.cu" -o "$out/eliancode_packed.o"

    # Baseline B of jacobgeisen. Its protein alphabet aliases upper and lower case.
    # Use ASCII and size the column for 1024 bytes.
    mkdir -p "$out/headers"
    sed -n '/^constexpr int MAX_WORDS/p; /^__global__ void myers_bitparallel_kernel(/,/^}/p' \
        cuda-edit-distance-wavefront/competing_baselines.cu |
        sed 's/Peq\[32\]/Peq[128]/;s/c < 32/c < 128/;s/\& 31/\& 127/g; s/(MAX_SEQ_LEN + 63) \/ 64;.*/16;/' \
            > "$out/headers/myers_kernel.cuh"
    local adapters=(--expt-relaxed-constexpr -I"$out/headers" -Iseqblaze/crates/seqblaze-cuda/kernels
                    -Ieditdist-bench/csrc)
    if (( sm >= 80 )); then
        # Only the device uses StringZilla. Keep the host vector intrinsics out of the device pass.
        adapters+=(-DWITH_STRINGZILLA_WARP -DSTRINGZILLA_ARCH_ARM64_NEON_=0 -DSTRINGZILLA_ARCH_ARM64_SVE_=0
                   -IStringZilla/c -IStringZilla/include)
        driver+=(-DWITH_STRINGZILLA_WARP)
    else
        echo "The GPU race leaves out the StringZilla warp adapter. It needs sm_80 or later."
    fi
    "${nvcc[@]}" "${adapters[@]}" -c "$bench/gpu_adapters.cu" -o "$out/gpu_adapters.o"

    driver+=(-Ieliancode/src "$bench/eliancode_gpu.cpp")
    objects+=("$out"/{sandsnip3r.o,eliancode_striped.o,eliancode_packed.o,gpu_adapters.o}
              "${runtime[@]}")
}

"$race" "$@"

# The C reference gives the expected distances. Its own list function gets another name.
clang-22 -std=c17 -O3 -march="$oracle_arch" -Wno-header-guard -Ddistances=c_distances \
    -c languages/levenshtein/c/levenshtein.c -o "$out/oracle.o"
clang++-22 "${flags[@]}" "${race_flags[@]}" -DLEV_TOOLCHAIN="\"$toolchain\"" "${driver[@]}" "$out/oracle.o" \
    "${objects[@]}" -o "$out/compare"
echo "Built $out/compare. Toolchain: $toolchain."
