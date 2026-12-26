# levenshtein-bouncy-balls

![The CPU race: one thread](media/cpu-race.gif)

![The multicore CPU race: 16 threads on 16 physical cores](media/multicore-race.gif)

![The GPU race: one GPU](media/gpu-race.gif)

![Original benchmark rules: one thread, two-row Wagner–Fischer](media/rows-race.gif)

## One source, three execution modes

[`levenshtein.cpp`](levenshtein.cpp) computes all 2,556 byte Levenshtein distances of the 72-word list.
Build it with [alpaka](https://github.com/electric-sheeple/alpaka/tree/516a0d29be5adca20d86003ec2adaa97cecacaca)
and `-DLEV_BACKEND=serial`, `omp` or `cuda`. Serial and OpenMP run the same CPU tiles.
The [tuning controls](experiments/README.md#single-source-tuning) select different
paths in this file. For example, compare `gpu-e8` and `gpu-e9` to see how
[traversal and pairing interact](results/single-source/e9/) on three GPUs.
The [timings are TSVs](results/single-source/e9/#import-the-measurements)
with PostgreSQL and SQLite loaders.

Every Myers scan uses `Stripe::sweep`. A CPU worker holds a whole SIMD pack; each GPU
thread holds an `alpaka::Simd` of width one. `Group` maps both to logical positions.
`Stripe` uses those coordinates to select a mask, route the carry and read the final column.
All placements look up masks by **text byte, pattern block and owner**.
`MatchRows::scratch` takes the same (blocks, owners) extent on both targets.
A short row builds its masks once for all its texts; a staged stripe rebuilds
them once per panel. Both use an alpaka `CVec` for the fixed extent.
CPU columns can also use a runtime `Vec` and reuse a whole group's masks
across overlapping windows. Only buffer capacity survives a call.
`MatchRows::filled` and byte counting use the same strided alpaka index map:
a CPU worker takes the whole range, while a warp divides it among its lanes.
For long words, `Band::row` gives each word its next partners around a circle.
The CPU groups at most `2 × pack width + 1` words of similar height and takes
a whole row in one pack. The GPU uses one circle for all long words and
decodes one pair per warp with `Band::at`, without uploading a list of pairs.
For patterns of at most 64 bytes, the same `short_row` loop can advance several
patterns per CPU worker or several texts per warp. The CPU also uses this loop
for short × long pairs; the GPU keeps those pairs on its cooperative wavefront.
For staged patterns, `Stripe::forward` finds the preceding stage of the same
owner. That means selecting a SIMD element on CPU and shuffling between threads
on GPU. Across GPU panels, the last stage sends its edge back to lane zero,
which can reuse one boundary buffer because its writes trail its reads.

| Source lines | Shared algorithm | Shared setup | CPU only | GPU only | Total |
| --- | ---: | ---: | ---: | ---: | ---: |
| First shared stripe (`54b8b32`) | 100 | 80 | 490 | 141 | 811 |
| Shared sweep (`6190cb4`) | 137 | 81 | 448 | 126 | 792 |
| Factored lane map (`d7393d7`) | 183 | 81 | 446 | 125 | 835 |
| Lean lane map (`6780d40`) | 191 | 81 | 384 | 119 | 775 |
| Compact lane map (`5c56e2d`) | 171 | 84 | 365 | 112 | 732 |
| Stripe scheduling (`78f8ac7`) | 171 | 84 | 343 | 112 | 710 |

One CPU loop now handles full columns, pruned sections and leftover bytes. Together with
a common tile queue this removes 22 CPU-only lines. On the 72 words, i9 serial took 2.8%
less time than the compact map; Ryzen with 8 and 16 workers took 1.0% and 1.9% more.
The GPU code is unchanged. [Matched timings on all three systems](results/single-source/#stripe-scheduling).

**First shared stripe (`54b8b32`) versus the experiments.**
µs per list, standalone / fastest matched experiment (lower is better).
The CPU comparison is against the faster of A1 and B for that worker count; the GPU comparison is against A2.

| CPU + GPU | Serial | OpenMP, 1 | OpenMP, full team | CUDA |
| --- | ---: | ---: | ---: | ---: |
| Ryzen 9 9950X3D + RTX 2000E Ada | 72.81 / 72.95 | 73.11 / 73.99 | 11.92 / 11.71 (16) | 43.64 / 43.88 |
| Core i9-10980XE + TITAN RTX | 176.58 / 177.45 | 175.64 / 177.72 | 24.46 / 24.66 (16) | 44.29 / 45.42 |
| DGX Spark GB10 | 240.90 / 238.85 | 241.01 / 239.18 | 28.51 / 31.33 (20) | 36.82 / 37.23 |

On this list the largest deficit was 1.8% on 16 Ryzen cores. With random letters of the same
lengths, the 20-core GB10 took 41.34 µs against A1’s 38.10 µs.
[Measurements, counting method and reproduction](results/single-source/).

The [GB10 hybrid experiment](experiments/README.md#one-list-on-openmp-and-cuda)
uses both placements concurrently on different pairs of **one** list.

## Original races

The animations above and race table below use the original entries, not the new timings above.

- Task: the exact byte Levenshtein distances of all 2,556 pairs of 72 words.
- Input: [`levenshtein/levenshtein-words.txt`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/levenshtein-words.txt) of bddicken/languages.
- Interface: one call of `distances(char** words, int count)` for each list, the C interface of that benchmark.
- CPU and GPU race entry: the [original `levenshtein.cpp`](https://github.com/electric-sheeple/levenshtein-bouncy-balls/blob/f734c9c45f0a8e79ac87d361942d6bf30ef1427d/levenshtein.cpp). The backend of the build selects one of two placements.
- Size: 620 lines of code. 94 lines serve both placements, 156 the GPU placement and 370 the CPU placement.
- [`experiments/forms/`](experiments/forms) holds each placement alone. The GPU placement runs on a CPU, 14 to 32 times slower than the CPU placement. The CPU placement does not run on a GPU. [forms.md](docs/forms.md) has the times.
- The two placements follow two other entries: can1357 on a CPU (329 lines) and SandSnip3r on a GPU (773 lines). [algorithm.md](docs/algorithm.md#sources-of-the-design) states what the program takes and what it adds.
- CPU race: each entry runs on one thread of one core.
- Multicore CPU race: one thread per physical core. The animation shows 16 cores. [multicore.md](docs/multicore.md) covers the other worker counts.
- GPU race: each entry runs on one GPU with one host thread.
- Timer of these three races: from the call to the return of a new result. It includes all preparation, transfers, kernels and synchronization.
- The timer excludes file input, the check of the distances and the release of the result.
- Time: µs for one list, the median of three run medians. A run has 51 timed passes. Each timed pass follows a warm-up pass.
- Check: each distance of each pass is equal to the distance of the C reference of the benchmark.
- **Original benchmark rules:** the closest comparison with bddicken/languages. Each entry uses the Wagner–Fischer algorithm with two rows, for one pair at a time, on one thread.
- Its entry: [`two_rows.cpp`](experiments/bddicken-rules/two_rows.cpp), 50 lines of code. An alpaka pack computes the deletion and the substitution of four cells. The insertion stays in column order, as in the other entries.
- Its other entries: the programs of that benchmark, each with the build command and the runner of the benchmark. C, Fortran and Rust have a second build for the CPU of the machine. The animation shows the faster build.
- Its time: ms for one list, the median of three runs. A run gives the mean time of the list calls in 10 s. See the [original benchmark rules](docs/bddicken-rules.md).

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
| Original benchmark rules, 1 thread | Ryzen 9 9950X3D | 26.9 ms | Rust, 36.6 ms |
| Original benchmark rules, 1 thread | Core i9-10980XE | 25.9 ms | C++, 47.9 ms |
| Original benchmark rules, 1 thread | Cortex-X925 | 23.3 ms | C, `-march=native`, 30.0 ms |

- CPU race animation: `results/cpu-ryzen-9950x3d.tsv`. AMD Ryzen 9 9950X3D, one core.
- Multicore CPU race animation: `results/multicore/a2c70f1/ryzen-9950x3d/16.tsv`. AMD Ryzen 9 9950X3D, 16 physical cores.
- GPU race animation: `results/gpu-gb10.tsv`. NVIDIA GB10 GPU, host thread on one Cortex-A725 core of the GB10.
- Original benchmark rules animation: `results/rows-ryzen-9950x3d.tsv`. AMD Ryzen 9 9950X3D, one core.
<!-- The lines of bench/tables.py end here. -->

[Build and compare the experiments](experiments/README.md).

Multicore CPU experiment: [`multicore.cpp`](experiments/multicore.cpp) took **11.7 µs** per list on
16 Ryzen 9 9950X3D cores, **25.9 µs** on 16 Core i9-10980XE cores and **35.0 µs** on the
20 CPU cores of the GB10 with the Cortex-X925 cores first.
[Algorithm, worker placement and results](docs/multicore.md).

Documents: [method](docs/method.md) · [results](docs/results.md) · [algorithm](docs/algorithm.md) · [tuning](docs/tuning.md) · [forms](docs/forms.md) · [original benchmark rules](docs/bddicken-rules.md) · [reproduce](docs/reproduce.md)
