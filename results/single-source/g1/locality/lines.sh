#!/usr/bin/env bash
# From the probe lab with OMP_NUM_THREADS set: bash lines.sh SYSTEM > lines.tsv
set -euo pipefail
: "${1:?supply system name}" "${OMP_NUM_THREADS:?set team size}"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/levenshtein-lines.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
sed '/^\/\/ The caller frees/,$d' solver.cpp > "$tmp/lines.cpp"
cat lines.inc >> "$tmp/lines.cpp"
printf 'system\tworkers\tsort\tinput\tlayout\tpairs\tjobs\tblocks\tshared_min\tshared_max\tfraction_min\tfraction_max\n'
for sort in OFF ON; do
    flags=b-$sort/CMakeFiles/entry_final.dir/flags.make
    sed -n 's/^CXX_[A-Z]* = //p' "$flags" > "$tmp/flags"
    libs=()
    grep -q ALPAKA_DISABLE_HWLOC "$flags" || libs+=(-lhwloc)
    clang++-22 "@$tmp/flags" "$tmp/lines.cpp" "${libs[@]}" -o "$tmp/lines"
    "$tmp/lines" "$1"
done
