# levenshtein-bouncy-balls

![The CPU race: one thread](media/cpu-race.gif)

![The GPU race: one GPU](media/gpu-race.gif)

- Task: the exact byte Levenshtein distances of all 2,556 pairs of 72 words.
- Input: [`levenshtein/levenshtein-words.txt`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/levenshtein-words.txt) of bddicken/languages.
- Interface: one call of `distances(char** words, int count)` for each list, the C interface of that benchmark.
- Program: [`levenshtein.cpp`](levenshtein.cpp) with [alpaka](https://github.com/electric-sheeple/alpaka/tree/9f3669b224c132b6a12b7beac14e83178ac1ef8d). It joins two placements of the algorithm in one file, and the backend of the build selects one. It is the entry of both races.
- Size: 620 lines of code. 94 lines serve both placements, 156 the GPU placement and 370 the CPU placement.
- [`forms/`](forms) holds each placement alone. The GPU placement runs on a CPU, 14 to 32 times slower than the CPU placement. The CPU placement does not run on a GPU. [forms.md](docs/forms.md) has the times.
- The two placements follow two other entries: can1357 on a CPU (329 lines) and SandSnip3r on a GPU (773 lines). [algorithm.md](docs/algorithm.md#sources-of-the-design) states what the program takes and what it adds.
- CPU race: each entry runs on one thread of one core.
- GPU race: each entry runs on one GPU with one host thread.
- Timer: from the call to the return of a new result. It includes all preparation, transfers, kernels and synchronization.
- The timer excludes file input, the check of the distances and the release of the result.
- Time: µs for one list, the median of three run medians. A run has 51 timed passes. Each timed pass follows a warm-up pass.
- Check: each distance of each pass is equal to the distance of the C reference of the benchmark.

<!-- bench/tables.py writes the lines between this marker and the next one. -->
| Race | Machine | alpaka | Fastest other entry |
| --- | --- | ---: | --- |
| CPU race, 1 thread | Ryzen 9 9950X3D | 93.8 µs | bitemyapp, 111.7 µs |
| CPU race, 1 thread | Core i9-10980XE | 223.5 µs | eliancode, 238.7 µs |
| CPU race, 1 thread | Cortex-X925 | 259.6 µs | can1357, 574.3 µs |
| GPU race, 1 GPU | GB10 | 44.4 µs | SandSnip3r, 49.2 µs |
| GPU race, 1 GPU | TITAN RTX | 65.6 µs | SandSnip3r, 66.5 µs |
| GPU race, 1 GPU | RTX 2000E Ada | 68.2 µs | SandSnip3r, 79.8 µs |

The CPU race animation shows `results/cpu-ryzen-9950x3d.tsv`: AMD Ryzen 9 9950X3D, one core.
The GPU race animation shows `results/gpu-gb10.tsv`: NVIDIA GB10 GPU, host thread on one Cortex-A725 core of the GB10.
<!-- The lines of bench/tables.py end here. -->

Documents: [method](docs/method.md) · [results](docs/results.md) · [algorithm](docs/algorithm.md) · [tuning](docs/tuning.md) · [forms](docs/forms.md) · [reproduce](docs/reproduce.md)
