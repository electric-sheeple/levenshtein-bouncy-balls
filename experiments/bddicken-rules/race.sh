#!/usr/bin/env bash
# Time two_rows.cpp and the programs of bddicken/languages. Each entry runs in the runner of that benchmark.
#
# Usage: experiments/bddicken-rules/race.sh <CPU> [run ms] [warm-up ms] > results/rows-<machine>.tsv
# The defaults are the defaults of run.sh of the benchmark: runs of 10,000 ms after a warm-up of 2,000 ms.
#
# Requirements:
#   - GCC 15 as gcc-15, g++-15 and gfortran-15. languages.sh of the benchmark builds C, C++ and Fortran with GCC.
#   - The sources of bench/fetch.sh in third_party/, or in the directory that LEV_THIRD_PARTY names.
# The other entries need cargo (CARGO names it, the default is cargo-1.97), zig 0.13, javac with java, dotnet
# and python3. The script names each entry that it leaves out.
#
# Each build command is the command of languages.sh. The compilers have their versioned names, and the outputs
# go to build/rows/. The entry has the options of the C++ reference and the runner of the C reference.
# LEV_CXX names the compiler of the entry. The default is g++-15, the compiler of the C++ reference.
#
# languages.sh builds C, Fortran and Rust for a generic CPU. Each of the three has a second build with the
# option for the CPU of the machine, which the entry, the C++ reference and the Zig reference have.
set -euo pipefail

core=${1:?Supply the CPU that runs the entries, for example 14.}
run_ms=${2:-10000}
warmup_ms=${3:-2000}
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
sources=${LEV_THIRD_PARTY:-$root/third_party}
list=$sources/languages/levenshtein
lib=$sources/languages/lib
words=$list/levenshtein-words.txt
out=$root/build/rows
rm -rf "$out"
mkdir -p "$out"
cd "$out"

names=()
declare -A runner
toolchain="GCC $(g++-15 -dumpfullversion)"

# Add an entry: its name, then the command of its runner. The runner of each language has the same arguments.
# The words of a command have no spaces: each path is relative to build/rows/.
entry() {
    names+=("$1")
    runner[$1]=${*:2}
}

# Test for a tool. Name the entry that the race leaves out without it.
has() {
    command -v "$1" > /dev/null && return
    echo "The race leaves out $2. It needs $1." >&2
    return 1
}

gcc-15 -O3 -I"$lib/c" -c "$lib/c/benchmark.c" -o benchmark.o
gcc-15 -O3 -I"$lib/c" -I"$list/c" -c "$list/c/run.c" -o run.o
cxx=${LEV_CXX:-g++-15}
"$cxx" -march=native -std=c++23 -O3 -Ofast -DNDEBUG -I"$sources/alpaka/include" -c "$here/two_rows.cpp"
"$cxx" two_rows.o benchmark.o run.o -o alpaka -lm
entry alpaka ./alpaka
# Check every distance of the entry against the scalar recurrence before the race.
"$cxx" -std=c++23 -O3 "$root/check.cpp" two_rows.o -o check
./check "$words" > check.log
[[ $cxx == g++-15 ]] || toolchain+=", $("$cxx" --version | head -n 1) for the entry"

gcc-15 -O3 -I"$lib/c" benchmark.o "$list"/c/*.c -o c -lm
entry c ./c
gcc-15 -O3 -march=native -I"$lib/c" benchmark.o "$list"/c/*.c -o c-native -lm
entry c-native ./c-native
g++-15 -march=native -std=c++23 -O3 -Ofast -I"$lib/cpp" "$list/cpp/run.cpp" -o cpp
entry cpp ./cpp
gfortran-15 -O3 -J. "$lib/fortran/benchmark.f90" "$list"/fortran/*.f90 -o fortran
entry fortran ./fortran
gfortran-15 -O3 -march=native -J. "$lib/fortran/benchmark.f90" "$list"/fortran/*.f90 -o fortran-native
entry fortran-native ./fortran-native

cargo=${CARGO:-cargo-1.97}
if has "$cargo" Rust; then
    CARGO_TARGET_DIR=$out/rust "$cargo" build --quiet --manifest-path "$list/rust/Cargo.toml" --release
    entry rust rust/release/run
    RUSTFLAGS='-C target-cpu=native' CARGO_TARGET_DIR=$out/rust-native \
        "$cargo" build --quiet --manifest-path "$list/rust/Cargo.toml" --release
    entry rust-native rust-native/release/run
    toolchain+=", $("$cargo" --version | cut -d ' ' -f 1,2)"
fi
if has zig Zig; then
    zig build --build-file "$list/zig/build.zig" --prefix "$out/zig" --cache-dir "$out/zig-cache" --release=fast
    entry zig zig/bin/run
    toolchain+=", Zig $(zig version)"
fi
if has javac Java && has java Java; then
    javac -cp "$lib/java" -d java "$list"/jvm/*.java
    entry java java -cp java jvm.run
    toolchain+=", OpenJDK $(javac --version | cut -d ' ' -f 2)"
fi
if has dotnet 'C#'; then
    dotnet publish "$list/csharp/in-process" -o csharp --artifacts-path csharp-build > csharp.log
    # The project names .NET 9. A later runtime runs the program with this setting.
    entry csharp env DOTNET_ROLL_FORWARD=Major csharp/code
    toolchain+=", .NET $(dotnet --version)"
fi
if has python3 Python; then
    ln -s "$list/py" python
    entry python python3 python/run.py
    toolchain+=", C$(python3 --version)"
fi

echo "# The runner of each entry reports the mean time of the list calls of one run."
echo "# Toolchain: $toolchain"
printf 'input\trun\timplementation\tmean_us\n'
echo "# words: $(grep -c '' "$words") words, sum 554324"
for round in 1 2 3; do
    for name in "${names[@]}"; do
        # The output of a runner: mean_ms,std_dev_ms,min_ms,max_ms,runs,result
        IFS=, read -r mean _ _ _ _ sum < <(taskset -c "$core" ${runner[$name]} "$run_ms" "$warmup_ms" "$words" 2> /dev/null)
        if [[ $sum != 554324 ]]; then
            echo "The entry $name gives the sum $sum." >&2
            exit 1
        fi
        printf 'words\t%d\t%s\t%s\n' "$round" "$name" "$(awk "BEGIN { printf \"%.1f\", 1000 * $mean }")"
    done
done
