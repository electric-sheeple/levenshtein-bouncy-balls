#!/usr/bin/env bash
# SYSTEM and the directory containing the comparison batch's CMakeCache.txt.
set -euo pipefail
: "${OMP_NUM_THREADS:?set team size}"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/levenshtein-jobs.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
printf 'system\tconfig_id\tinput\tworkers\tjobs\tblocks\tstrip_jobs\tmax_rows\tstrip_pairs\tpack_bytes\tpeak_pack_bytes\n'
for key in e21219b8fafa7c65 60997706438d0e4f 29721fcfd5fa35ba 4e2f7c63af4cde56; do
    entry=v$key
    source=$2/$entry.cpp
    if [[ $key == e21219b8fafa7c65 ]]; then entry=final; source=levenshtein.cpp; fi
    flags=$2/CMakeFiles/entry_$entry.dir/flags.make
    sed -n 's/^CXX_[A-Z]* = //p' "$flags" > "$tmp/flags"
    libs=()
    grep -q ALPAKA_DISABLE_HWLOC "$flags" || libs+=(-lhwloc)
    sed '/^\/\/ The caller frees/,$d' "$source" > "$tmp/jobs.cpp"
    cat jobs.inc >> "$tmp/jobs.cpp"
    clang++-22 "@$tmp/flags" -O1 "$tmp/jobs.cpp" "${libs[@]}" -o "$tmp/jobs"
    "$tmp/jobs" "$1" "$key" inputs/*.txt
done
