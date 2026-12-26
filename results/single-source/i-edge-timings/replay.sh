#!/bin/bash
# From the repository root on Linux: bash .../replay.sh freyja|i9|GB10
set -euo pipefail
machine=${1:-}
case $machine in
    freyja) sm=89; cpu=0; gpu=0; team=0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15 ;;
    i9) sm=75; cpu=0; gpu=0; team=0,1,2,3,4,6,7,8,9,11,12,13,14,15,16,17 ;;
    GB10) sm=121; cpu=18; gpu=14; team=15,16,17,18,19,5,6,7,8,9
          : "${CUDA_HOME:=/opt/nvidia/hpc_sdk/Linux_aarch64/25.9/cuda/13.0}" ;;
    *) echo "Usage: bash $0 freyja|i9|GB10" >&2; exit 1 ;;
esac
here=$(realpath "$(dirname "$0")")
third=$(realpath "${THIRD:-third_party}")
mkdir -p build
work=$(mktemp -d build/edge-timings.XXXXXXXX)
echo "Work directory: $work"

# Apply the same stock compile definitions to the renamed snapshots.
cp --parents CMakeLists.txt bench/{compare.cmake,compare.cpp,list.hpp} experiments/entries.cmake "$work/"
sed -i '/if(lev_path STREQUAL/c\    if(LEV_COMPARE)' "$work/CMakeLists.txt"
sources=(cut score walk top)
declare -A revision=([cut]=a2c4020 [score]=9294493 [walk]=68b40fa [top]=9d76dc3)
for name in "${sources[@]}"; do
    git show "${revision[$name]}:levenshtein.cpp" > "$work/$name.cpp"
    echo "set(lev_$name $name.cpp)" >> "$work/experiments/entries.cmake"
done
cp "$work/cut.cpp" "$work/base.cpp"
echo 'set(lev_base base.cpp)' >> "$work/experiments/entries.cmake"
python3 bench/scan/workloads.py --split train "$work/inputs"
cp "$third/languages/levenshtein/levenshtein-words.txt" "$work/inputs/standard.txt"
python3 "$here/panels.py" > "$work/inputs/panels.txt"
cd "$work"

export CC=clang-22 CXX=clang++-22 OMP_NUM_THREADS=2 OMP_DYNAMIC=false
common=(-G 'Unix Makefiles' -S . -DCMAKE_BUILD_TYPE=Release -DLEV_ALPAKA="$third/alpaka"
        -DLEV_REFERENCE="$third/languages/levenshtein/c")
for mode in serial omp cuda; do (
    opts=()
    if [[ $mode == cuda ]]; then
        export CC=gcc-15 CXX=g++-15 CUDAHOSTCXX=g++-15 CUDACXX="${CUDA_HOME:-/usr/local/cuda}/bin/nvcc"
        opts=(-DCMAKE_CUDA_ARCHITECTURES="$sm")
    fi
    cmake "${common[@]}" -B "compare-$mode" -DLEV_BACKEND="$mode" "${opts[@]}" \
        -DLEV_COMPARE='cut;score;walk;top' -DLEV_RAW_TRIALS=ON
    cmake --build "compare-$mode" -j4
    "compare-$mode/bin/compare"
); done

# Relink each serial object at four addresses in the single-entry driver.
cmake "${common[@]}" -B serial -DLEV_BACKEND=serial -DLEV_COMPARE=base
cmake --build serial -j3
for name in "${sources[@]}"; do
    mkdir -p "serial/$name"
    objcopy --redefine-sym distances=entry_base "compare-serial/CMakeFiles/entry_$name.dir/$name.cpp.o" \
        "serial/$name/stock.o"
done
python3 "$here/../i-placement/link.py" serial "${sources[*]}" stock > locations.tsv

throttles() { awk '$1=="nr_throttled" {print $2}' /sys/fs/cgroup/cpu.stat; }
measure() (
    mode=$1 rep=$2 cpus=$3
    shift 3
    export OMP_PROC_BIND=close OMP_NUM_THREADS="$(awk -F, '{print NF}' <<< "$cpus")"
    export OMP_PLACES="$(sed -E 's/[0-9]+/{&}/g' <<< "$cpus")"
    for input in "$@"; do
        log=${prefix}${layout}-$mode-$rep-$input.log
        start=$(throttles)
        taskset -c "$cpus" "$layout-$mode/bin/compare" "inputs/$input.txt" > "$log"
        gap=$(($(throttles) - start))
        awk -v prefix="$machine\t$mode\t$input\t$rep" -v gap="$gap" \
            '/^(words|letters)\t/ {print prefix "\t" $0 "\t" gap}' "$log"
    done
)
prefix='' layout=compare
lists=(standard train-short256-1 train-mixed72-1)
printf 'machine\tbackend\tinput\tprocess\ttransform\trun\tentry\tus\tthrottles\n' > compare.tsv
for rep in 1 2 3; do
    measure cuda "$rep" "$gpu" "${lists[@]}" panels
    measure omp "$rep" "$team" "${lists[@]}" panels
    measure serial "$rep" "$cpu" "${lists[@]}" panels
done >> compare.tsv
python3 "$here/../i-placement/measure.py" locations.tsv "$cpu" 3 train-short256-1 standard > placements.tsv
head -1 compare.tsv > extra.tsv
for rep in {4..9}; do measure omp "$rep" "$team" "${lists[@]}"; done >> extra.tsv

# Address control: keep the registry and trial order fixed, change only library order.
if [[ $machine == i9 ]]; then
    for mode in serial omp; do
        mkdir -p "reverse-$mode/bin"
        (
            cd "compare-$mode"
            sed -e "s@-o bin/compare@-o ../reverse-$mode/bin/compare@" \
                -e 's/libentry_cut.a libentry_score.a libentry_walk.a libentry_top.a/libentry_score.a libentry_cut.a libentry_top.a libentry_walk.a/' \
                CMakeFiles/compare.dir/link.txt | bash
        )
    done
    python3 "$here/slots.py" > slots.tsv
    for layout in compare reverse; do head -1 compare.tsv > "swap-$layout.tsv"; done
    for rep in {1..6}; do
        layouts=(compare reverse)
        if ((rep % 2 == 0)); then layouts=(reverse compare); fi
        for layout in "${layouts[@]}"; do
            prefix=swap-
            measure serial "$rep" "$cpu" "${lists[@]:0:2}" >> "swap-$layout.tsv"
            measure omp "$rep" "$team" "${lists[@]:0:2}" >> "swap-$layout.tsv"
        done
    done
fi
