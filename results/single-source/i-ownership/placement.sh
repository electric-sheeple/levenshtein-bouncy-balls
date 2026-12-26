#!/bin/bash
# Linux/ELF, serial Clang. Build one checked driver per link placement.
# Run from the repository root with solver source files as arguments.
set -euo pipefail
export CC=${TEST_CC:-clang-22} CXX=${TEST_CXX:-clang++-22}
third=${THIRD:-"$PWD/third_party"}
mkdir -p build
work=$(mktemp -d build/placement.XXXXXXXX)
cp -r --parents CMakeLists.txt bench/{compare.cmake,compare.cpp,list.hpp} experiments/entries.cmake "$work/"
cp "$1" "$work/base.cpp"
echo 'set(lev_base base.cpp)' >> "$work/experiments/entries.cmake"
cmake -G "Unix Makefiles" -S "$work" -B "$work/out" -DCMAKE_BUILD_TYPE=Release -DLEV_BACKEND=serial -DLEV_COMPARE=base \
    -DLEV_ALPAKA="$third/alpaka" -DLEV_REFERENCE="$third/languages/levenshtein/c"
for src in "$@"; do
    cp "$src" "$work/base.cpp"
    cmake --build "$work/out" -j2
    (
        cd "$work/out"
        name=$(basename "$src" .cpp)
        for pad in 0 16 32 48; do
            exe="bin/$name-$pad"
            stub=""
            if [ "$pad" != 0 ]; then
                stub=pad.o
                printf '.text\n.space %s\n.section .note.GNU-stack,"",@progbits\n' "$pad" |
                    "$CC" -x assembler -c - -o "$stub"
            fi
            # Keep the driver, oracle and solver objects fixed. Only insert
            # unexecuted space before the archive. Report actual placement.
            sed "s@-o bin/compare@-o $exe@; s@ libentry_base.a@ $stub libentry_base.a@" \
                CMakeFiles/compare.dir/link.txt >place.txt
            cmake -E cmake_link_script place.txt
            addr=$(nm -S --size-sort "$exe" | awk '/packs4Tile4scan/ {a=$1} END {print a}')
            printf '%s\t%s\t%s\n' "$exe" "$addr" "$((16#$addr % 64))"
            "$exe"
        done
    )
done
echo "Supply a word list to each driver under $work/out/bin/."
