#!/bin/bash
# Linux, Clang 22, Unix Makefiles. Run from repository root.
# Usage: bash .../replay.sh primary|transfer|team|team64|paired|simplify machine cpu-list
set -euo pipefail
study=$1
machine=$2
cpus=$3
mode=serial
sources=(base)
lists=(train-short256-1 standard)
case $study in
    simplify)
        sources=(base readable simple cut skip)
        plans=(stock) ;;
    primary)
        plans=(stock f32 f64 l32 l64)
        if [[ $(uname -m) == x86_64 ]]; then plans+=(jcc jl64); fi ;;
    paired)
        sources=(base readable)
        plans=(stock f64)
        if [[ $machine == i9 ]]; then plans=(stock jcc); fi ;;
    transfer)
        sources=(readable)
        lists=(train-short256-2 standard)
        plans=(stock f64 jcc jl64)
        if [[ $(uname -m) == aarch64 ]]; then plans=(stock f64 l32); fi ;;
    team|team64)
        mode=omp
        lists=(standard train-short256-2)
        plans=(stock jcc)
        if [[ $study == team64 || $(uname -m) == aarch64 ]]; then plans=(stock f64); fi ;;
    *) echo "Unknown study: $study" >&2; exit 1 ;;
esac
export CC=${TEST_CC:-clang-22} CXX=${TEST_CXX:-clang++-22}
third=${THIRD:-"$PWD/third_party"}
here=$(realpath "$(dirname "$0")")
mkdir -p build
work=$(mktemp -d build/alignment.XXXXXXXX)
echo "Work directory: $work"
cp -r --parents CMakeLists.txt bench/{compare.cmake,compare.cpp,list.hpp} experiments/entries.cmake "$work/"
echo 'set(lev_base base.cpp)' >> "$work/experiments/entries.cmake"
declare -A revision=([base]=7503daf [readable]=21294b0 [simple]=57e82dc [cut]=a2c4020 [skip]=8a2ffb0)
for source in base "${sources[@]}"; do
    if [[ ! -e $work/$source.cpp ]]; then git show "${revision[$source]}:levenshtein.cpp" > "$work/$source.cpp"; fi
done
python3 bench/scan/workloads.py --split train "$work/inputs"
cp "$third/languages/levenshtein/levenshtein-words.txt" "$work/inputs/standard.txt"
cd "$work"
cmake -G 'Unix Makefiles' -S . -B "$mode" -DCMAKE_BUILD_TYPE=Release -DLEV_BACKEND="$mode" -DLEV_COMPARE=base \
    -DLEV_ALPAKA="$third/alpaka" -DLEV_REFERENCE="$third/languages/levenshtein/c"
cmake --build "$mode" -j2
# Reuse the stock comparison driver. Apply extra flags to the solver only.
read -r -a flags <<<"$(awk '/^CXX_(DEFINES|INCLUDES|FLAGS) = /{sub(/^[^=]+=[ ]*/, ""); printf "%s ", $0}' "$mode/CMakeFiles/entry_base.dir/flags.make")"
for source in "${sources[@]}"; do
    out=$mode/$source
    mkdir -p "$out"
    for id in "${plans[@]}"; do
        case $id in
            stock) extra=() ;;
            f32|f64) extra=(-falign-functions=${id:1}) ;;
            l32|l64) extra=(-falign-loops=${id:1}) ;;
            jcc) extra=(-mbranches-within-32B-boundaries) ;;
            jl64) extra=(-falign-loops=64 -mbranches-within-32B-boundaries) ;;
        esac
        "$CXX" "${flags[@]}" "${extra[@]}" -c "$source.cpp" -o "$out/$id.raw"
        objcopy --redefine-sym distances=entry_base "$out/$id.raw" "$out/$id.o"
    done
done
python3 "$here/link.py" "$mode" "${sources[*]}" "${plans[@]}" > manifest.tsv
prefix() { awk -v study="$study" -v machine="$machine" 'BEGIN{OFS="\t"} NR==1 {print "study","machine",$0;next} {print study,machine,$0}'; }
prefix < manifest.tsv > builds.tsv
python3 "$here/measure.py" manifest.tsv "$cpus" 3 "${lists[@]}" | prefix > timings.tsv
python3 "$here/report.py" . > summary.tsv
