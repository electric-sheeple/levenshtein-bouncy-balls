#!/usr/bin/env bash
# One instrumented run per backend. Run from the repository root.
# Usage: bash bench/solver_trace/capture.sh OUTPUT-DIR CPU-THREADS CUDA-SM
set -euo pipefail
out=${1:?output directory}
team=${2:?OpenMP threads}
sm=${3:?CUDA SM, e.g. 89}
mkdir -p "$out"
python3 bench/solver_trace/instrument.py >"$out/probe.cpp"
node bench/solver_trace/collect.mjs cases >"$out/cases.txt"
(cd "$out"; sha256sum probe.cpp cases.txt >inputs.sha256)
common=(-O3 -DNDEBUG -DLEV_WARPS_PER_BLOCK=1 -isystem "${ALPAKA_ROOT:-third_party/alpaka}/include"
        -DALPAKA_DISABLE_EXEC_CpuTbbBlocks -DALPAKA_DISABLE_Host_NumaCpu -DALPAKA_DISABLE_TBB)
for target in ALPAKA HEADERS HOST; do
    common+=("-DALPAKA_CMAKE_TARGET_$target" "-DALPAKA_CMAKE_TARGET_${target}_FINALIZE_CALLED")
done

run() {
    local mode=$1
    shift
    "$@" "${common[@]}" "$out/probe.cpp" -lhwloc -o "$out/$mode"
    "$out/$mode" <"$out/cases.txt" >"$out/$mode.jsonl"
}
cpu=("${TRACE_CXX:-clang++-22}" -march=native -std=gnu++20)
run serial "${cpu[@]}"
export OMP_NUM_THREADS=$team OMP_DYNAMIC=false OMP_PLACES=${OMP_PLACES:-cores} OMP_PROC_BIND=close
run omp "${cpu[@]}" -fopenmp=libomp
cuda=("${NVCC:-nvcc}" -x cu -std=c++20 "-arch=sm_$sm" --expt-relaxed-constexpr --extended-lambda
      -DALPAKA_DISABLE_Host_Cpu -DALPAKA_CMAKE_TARGET_CUDA -DALPAKA_CMAKE_TARGET_CUDA_FINALIZE_CALLED)
if [[ -n ${CUDAHOSTCXX:-} ]]; then cuda+=(-ccbin "$CUDAHOSTCXX"); fi
run cuda "${cuda[@]}"
