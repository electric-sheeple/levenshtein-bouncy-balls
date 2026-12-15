# Original benchmark rules: two-row Wagner–Fischer

[`two_rows.cpp`](../experiments/bddicken-rules/two_rows.cpp) follows the rules of [bddicken/languages](https://github.com/bddicken/languages/tree/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein).
The other entries of its race are the programs of that benchmark.
[`levenshtein.cpp`](../levenshtein.cpp) uses another algorithm and is not an entry of this race.

## The rules of the benchmark

- The algorithm is Wagner–Fischer with two rows instead of the full matrix.
- The shorter word gives the columns.
- A pair function takes two words and returns their distance. It uses no memory that exists before the call.
- The pair function uses its two rows again for each row of the matrix.
- A list function takes the words and returns the distances of all pairs.

## The entry

- The pair function allocates two rows and computes every cell, row after row.
- A deletion and a substitution read only the previous row. An `alpaka::Simd` pack computes the minimum of both for four cells.
- An insertion reads the cell on the left. A scalar loop applies the insertions of a pack in column order, as the references do.
- The path from a cell to the next cell then has one addition and one minimum.
- The list function and the result type have the C interface of the benchmark.

## Method

[`experiments/bddicken-rules/race.sh`](../experiments/bddicken-rules/race.sh) builds all entries and times them on one core.

- Each reference has the build command of [`languages.sh`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/languages.sh) of the benchmark.
- Each reference runs in the runner that the benchmark has for its language.
  A runner reads the words, calls the list function for a set time, and prints the mean time of a call.
- The entry has the options of the C++ reference and the runner of the C reference.
- `languages.sh` names `gcc`, `g++` and `gfortran`. GCC 15 builds the entry and the C, C++ and Fortran references.
- `languages.sh` builds C, Fortran and Rust for a generic CPU. The entry, the C++ reference and the Zig reference have an option for the CPU of the machine.
  Each of C, Fortran and Rust has a second build with that option. The second build is an entry of its own.
- A run takes 10 s after a warm-up of 2 s. These are the defaults of `run.sh` of the benchmark.
- `taskset` pins each run to the same core.
- The script runs all entries in three rounds. The time of an entry is the median of its three runs.
- Before the race, [`check.cpp`](../check.cpp) compares every distance of the entry with the scalar recurrence.
- Each runner prints the sum of the distances of its last call. The script stops if a sum is not 554,324.

| Entry | Program | Build | Second build |
| --- | --- | --- | --- |
| C++ with alpaka | [`two_rows.cpp`](../experiments/bddicken-rules/two_rows.cpp) | `g++-15 -march=native -std=c++23 -O3 -Ofast -DNDEBUG` | |
| C | `c/levenshtein.c` | `gcc-15 -O3` | `-march=native` |
| C++ | `cpp/run.cpp` | `g++-15 -march=native -std=c++23 -O3 -Ofast` | |
| Fortran | `fortran/levenshtein.f90` | `gfortran-15 -O3` | `-march=native` |
| Rust | `rust/src/levenshtein.rs` | `cargo build --release` | `-C target-cpu=native` |
| Zig | `zig/levenshtein.zig` | `zig build --release=fast`, for the CPU of the machine | |
| Java | `jvm/levenshtein.java` | `javac`, and `java` for the run | |
| C# | `csharp/in-process/code.cs` | `dotnet publish` | |
| Python | `py/levenshtein.py` | None. `python3` runs it. | |

The script differs from `languages.sh` in these points:

- The compilers have their versioned names. The outputs go to `build/rows/`.
- `python3` replaces `python3.12`.
- Zig 0.13 builds the Zig reference. Zig 0.14 does not compile its runner.
- The C# project names .NET 9. `DOTNET_ROLL_FORWARD=Major` runs the program on a later runtime.

The benchmark has more languages. The race has the languages of the table.
A machine without the tool of an entry leaves that entry out.

## Results

[results.md](results.md#original-benchmark-rules-1-thread-times-in-ms) has the times of all entries on three CPUs.
The animation shows the faster build of each language.

## Size

A line of code is a line that is not blank and not a comment.

| Program | Content | Lines of code |
| --- | --- | ---: |
| [`two_rows.cpp`](../experiments/bddicken-rules/two_rows.cpp) | The pair function, the list function and the result type | 50 |
| C reference, `c/levenshtein.c` | The pair function and the list function | 48 |
| Fortran reference, `fortran/levenshtein.f90` | The pair function | 57 |

## The forms of the cell update

Times are ms for the list, in the runner of the C reference, with runs of 5 s.
[`results/two_rows/`](../results/two_rows) holds the result files. The row of the C++ reference comes from the race.

| Form | Ryzen 9 9950X3D | Core i9-10980XE | Cortex-X925 |
| --- | ---: | ---: | ---: |
| The entry: packs of 4 cells | 26.9 | 25.4 | 23.3 |
| Packs of 8 cells | 27.5 | 37.8 | 54.0 |
| Packs of 16 cells | 29.9 | 62.5 | 22.9 |
| No pack: the scalar loop below | 33.0 | 44.2 | 26.1 |
| The C++ reference: no pack, the insertion as the second of three costs | 47.5 | 47.9 | 32.7 |
| The entry, built with Clang 22 | 31.4 | 42.4 | 42.0 |

The scalar loop computes the two costs of the previous row first, as the pack does:

```cpp
for (std::size_t j = 0; j < m; ++j)
    current[j + 1] = std::min(current[j] + 1, std::min(previous[j + 1] + 1, previous[j] + (columns[j] != c)));
```

- The order of the minima gives a part of the gain. No pack is necessary for that part.
- The pack gives the other part. Its width changes the time, and the change differs between the CPUs.
- Clang 22 builds the entry with the same options: `LEV_CXX=clang++-22 experiments/bddicken-rules/race.sh <CPU>`.
  That build is not the first entry on the Cortex-X925.

## Faster forms outside the race

- A prefix minimum over the lanes of a pack computes the insertions without a serial loop.
  The entry does not use it, because the references apply the insertion in column order.
- [`levenshtein.cpp`](../levenshtein.cpp) replaces the cells with the bit vectors of Myers. The CPU race has its times.
