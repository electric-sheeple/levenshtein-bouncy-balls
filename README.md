# levenshtein-bouncy-balls

![The CPU race: one thread](media/cpu-race.gif)

![The multicore CPU race: 16 threads on 16 physical cores](media/multicore-race.gif)

![The GPU race: one GPU](media/gpu-race.gif)

![The two-row race: the rules of bddicken/languages, one thread](media/rows-race.gif)

- Task: the exact byte Levenshtein distances of all 2,556 pairs of 72 words.
- Input: [`levenshtein/levenshtein-words.txt`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/levenshtein-words.txt) of bddicken/languages.
- Interface: one call of `distances(char** words, int count)` for each list, the C interface of that benchmark.
- Program: [`levenshtein.cpp`](levenshtein.cpp) with [alpaka](https://github.com/electric-sheeple/alpaka/tree/516a0d29be5adca20d86003ec2adaa97cecacaca). It joins two placements of the algorithm in one file. Each CMake-enabled Alpaka API is built as its own shared library, and the backend is selected at runtime with `check --backend api:deviceKind:executor` or `LEV_ALPAKA_BACKEND`. It is the entry of the CPU race and of the GPU race.
- Algorithms: `LEV_ALGORITHMS` selects any combination of `Myers` ([`levenshtein.cpp`](levenshtein.cpp)), `WagnerFischer` ([`two_rows/two_rows.cpp`](two_rows/two_rows.cpp)) and `WagnerFischerTiled` ([`levenshtein_tiled.cpp`](levenshtein_tiled.cpp)). The default is `Myers;WagnerFischer;WagnerFischerTiled`. For example, `-DLEV_ALGORITHMS=Myers` or `-DLEV_ALGORITHMS="WagnerFischer;WagnerFischerTiled"`. At runtime `check --list-algorithms` lists the enabled algorithms and `check --algorithm NAME` selects one; `LEV_ALGORITHM` is the environment fallback.
- Size: 627 lines of code. 91 lines serve both placements, 158 the GPU placement and 378 the CPU placement.
- [`forms/`](forms) holds each placement alone. The GPU placement runs on a CPU, 14 to 32 times slower than the CPU placement. The CPU placement does not run on a GPU. [forms.md](docs/forms.md) has the times.
- The two placements follow two other entries: can1357 on a CPU (329 lines) and SandSnip3r on a GPU (773 lines). [algorithm.md](docs/algorithm.md#sources-of-the-design) states what the program takes and what it adds.
- CPU race: each entry runs on one thread of one core.
- Multicore CPU race: one thread per physical core. The animation shows 16 cores. [multicore.md](docs/multicore.md) covers the other worker counts.
- GPU race: each entry runs on one GPU with one host thread.
- Timer of these three races: from the call to the return of a new result. It includes all preparation, transfers, kernels and synchronization.
- The timer excludes file input, the check of the distances and the release of the result.
- Time: µs for one list, the median of three run medians. A run has 51 timed passes. Each timed pass follows a warm-up pass.
- Check: each distance of each pass is equal to the distance of the C reference of the benchmark.
- Two-row race: the rules of bddicken/languages. Each entry uses the Wagner–Fischer algorithm with two rows, for one pair at a time, on one thread.
- Its entry: [`two_rows/two_rows.cpp`](two_rows/two_rows.cpp), 50 lines of code. An alpaka pack computes the deletion and the substitution of four cells. The insertion stays in column order, as in the other entries.
- Its other entries: the programs of that benchmark, each with the build command and the runner of the benchmark. C, Fortran and Rust have a second build for the CPU of the machine. The animation shows the faster build.
- Its time: ms for one list, the median of three runs. A run gives the mean time of the list calls in 10 s. [two_rows.md](docs/two_rows.md) gives the method.

<!-- bench/tables.py writes the lines between this marker and the next one. -->
| Race | Machine | alpaka | Fastest other entry |
| --- | --- | ---: | --- |
| CPU race, 1 thread | Ryzen 9 9950X3D | 93.8 µs | bitemyapp, 111.7 µs |
| CPU race, 1 thread | Core i9-10980XE | 223.5 µs | eliancode, 238.7 µs |
| CPU race, 1 thread | Cortex-X925 | 259.6 µs | can1357, 574.3 µs |
| Multicore CPU race, 16 threads | Ryzen 9 9950X3D | 11.7 µs | eliancode, 21.6 µs |
| GPU race, 1 GPU | GB10 | 44.4 µs | SandSnip3r, 49.2 µs |
| GPU race, 1 GPU | TITAN RTX | 65.6 µs | SandSnip3r, 66.5 µs |
| GPU race, 1 GPU | RTX 2000E Ada | 68.2 µs | SandSnip3r, 79.8 µs |
| Two-row race, 1 thread | Ryzen 9 9950X3D | 26.9 ms | Rust, 36.6 ms |
| Two-row race, 1 thread | Core i9-10980XE | 25.9 ms | C++, 47.9 ms |
| Two-row race, 1 thread | Cortex-X925 | 23.3 ms | C, `-march=native`, 30.0 ms |

- CPU race animation: `results/cpu-ryzen-9950x3d.tsv`. AMD Ryzen 9 9950X3D, one core.
- Multicore CPU race animation: `results/multicore/a2c70f1/ryzen-9950x3d/16.tsv`. AMD Ryzen 9 9950X3D, 16 physical cores.
- GPU race animation: `results/gpu-gb10.tsv`. NVIDIA GB10 GPU, host thread on one Cortex-A725 core of the GB10.
- Two-row race animation: `results/rows-ryzen-9950x3d.tsv`. AMD Ryzen 9 9950X3D, one core.
<!-- The lines of bench/tables.py end here. -->

Multicore CPU experiment: [`multicore.cpp`](multicore.cpp) took **11.7 µs** per list on
16 Ryzen 9 9950X3D cores, **25.9 µs** on 16 Core i9-10980XE cores and **35.0 µs** on the
20 CPU cores of the GB10 with the Cortex-X925 cores first.
[Algorithm, worker placement and results](docs/multicore.md).

Documents: [method](docs/method.md) · [results](docs/results.md) · [algorithm](docs/algorithm.md) · [tuning](docs/tuning.md) · [forms](docs/forms.md) · [two rows](docs/two_rows.md) · [reproduce](docs/reproduce.md)
