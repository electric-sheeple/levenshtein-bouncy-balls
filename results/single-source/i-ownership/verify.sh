#!/bin/bash
# From the repository root, with the reviewed solver in $1.
set -euo pipefail
mkdir -p build
tmp=$(mktemp -d build/ownership-test.XXXXXXXX)
trap 'rm -rf "$tmp"' EXIT
python3 - "$1" >"$tmp/counted.inc" <<'PY'
from pathlib import Path
import sys
src = Path(sys.argv[1]).read_text()
store = 'distances[i * (2 * count - 1 - i) / 2 + j - i - 1] = distance;'
size = 'constexpr unsigned cpu_width = getArchSimdWidth<Wide>(api::host, deviceKind::cpu);'
assert src.count(store) == src.count(size) == 1
print(src.replace(store, 'if (i >= j || j >= count) std::abort(); ++distances[j * count + i];')
         .replace(size, 'constexpr unsigned cpu_width = TEST_WIDTH;'))
PY
for width in 2 4 8; do
    opts=()
    if [ "$width" = 4 ]; then
        opts=(-DLEV_CPU_PACKS=1 -DLEV_CPU_SORT_SHORT=2 -DLEV_CPU_TEXTS=-2 -DLEV_CPU_TRIM=0)
    fi
    "${TEST_CXX:-clang++-22}" -std=c++20 -O1 -march=native -I"$tmp" -isystem third_party/alpaka/include \
        -DALPAKA_DISABLE_EXEC_CpuTbbBlocks -DALPAKA_DISABLE_HWLOC -DALPAKA_DISABLE_TBB \
        -DTEST_WIDTH="$width" "${opts[@]}" "$(dirname "$0")/ownership.cpp" -o "$tmp/test"
    "$tmp/test"
done
