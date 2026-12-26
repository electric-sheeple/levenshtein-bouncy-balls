#!/bin/bash
# From the repository root. Compile one logical SIMD width at a time.
set -euo pipefail
mkdir -p build
work=$(mktemp -d build/edge-test.XXXXXXXX)
trap 'rm -rf "$work"' EXIT
here=$(dirname "$0")
cxx=${TEST_CXX:-clang++-22}
flags=(-std=c++20 -O1 -march=native -I"$work" -isystem third_party/alpaka/include
       -DALPAKA_DISABLE_EXEC_CpuTbbBlocks -DALPAKA_DISABLE_HWLOC -DALPAKA_DISABLE_TBB)

# Test the production walker with device-sized indices, without allocating giant lists.
sed -n '/^struct Cut {/,/^\/\/ Mask construction/p' levenshtein.cpp > "$work/geometry.inc"
"$cxx" "${flags[@]}" "$here/panels.cpp" -o "$work/panels"
"$work/panels"

git show b6aa6b2:levenshtein.cpp > "$work/cut.cpp"
cp levenshtein.cpp "$work/walk.cpp"
"$cxx" "${flags[@]}" -c check.cpp -o "$work/check.o"
for width in 2 4 8; do
    for name in cut walk; do
        sed -e "s/^constexpr unsigned cpu_width = .*;/constexpr unsigned cpu_width = $width;/" \
            -e '/visit(cut, n, live, previous);/i\
            std::fprintf(stderr, "%zu %zu %zu %zu %zu %zu\\n", cut.first, cut.remaining, n, live.first, live.end, previous);
' "$work/$name.cpp" > "$work/traced.cpp"
        "$cxx" "${flags[@]}" -include cstdio "$work/traced.cpp" "$work/check.o" -o "$work/check"
        "$work/check" third_party/languages/levenshtein/levenshtein-words.txt > "$work/$name.out" 2> "$work/$name.trace"
    done
    cmp "$work/cut.out" "$work/walk.out"
    test -s "$work/cut.trace"
    cmp "$work/cut.trace" "$work/walk.trace"
    echo "width $width: $(wc -l < "$work/walk.trace") identical visits"
done
