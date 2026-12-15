# Reproduce

Run the commands in Bash from the root of the repository.

## Requirements

| Tool | Version | Use |
| --- | --- | --- |
| Git, curl, sha256sum | any | `bench/fetch.sh` |
| CMake | 3.25 or later | The library of `levenshtein.cpp` |
| Clang, as `clang-22` and `clang++-22` | 22, with libstdc++ 15 | The CPU race and the GPU race |
| hwloc development files, objcopy | any | The CPU race and the GPU race |
| rustc, as `RUSTC` (default `rustc-1.97`) | 1.97 or later | The CPU race |
| Python 3 | any | The eliancode kernels on x86-64, the tables and the animations |
| CUDA toolkit, as `CUDA_HOME` | 13 | The GPU race |
| GCC, as `gcc-15` and `g++-15` | 15 | The host compiler of NVCC |
| GCC, as `gcc-15`, `g++-15` and `gfortran-15` | 15 | The two-row race |
| `cargo` (as `CARGO`, default `cargo-1.97`), `zig`, `javac` with `java`, `dotnet` | Zig 0.13. The results have cargo 1.97, OpenJDK 25 and .NET 10. | One entry each of the two-row race |
| Pycairo, FFmpeg with libx264, rsvg-convert | any | The animations |

`CUDA_ARCH` names the target of the GPU, for example `sm_121` for the GB10, `sm_89` for the RTX 2000E Ada and `sm_75` for the TITAN RTX.

## Fetch the sources

```bash
bench/fetch.sh
```

The script fetches each source at its pinned revision into `third_party/` and checks the sums in [`bench/sources.sha256`](../bench/sources.sha256).
`bench/fetch.sh` names the revisions. Git ignores `third_party/`.

| Path in `third_party/` | Source | Race |
| --- | --- | --- |
| `alpaka` | [electric-sheeple/alpaka](https://github.com/electric-sheeple/alpaka/tree/516a0d29be5adca20d86003ec2adaa97cecacaca), branch `integration/levenshtein` | All |
| `languages` | [bddicken/languages](https://github.com/bddicken/languages/tree/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein): the word list, the C reference and the programs of the two-row race | All |
| `fast-levenshtein` | bitemyapp/fast-levenshtein | CPU |
| `eliancode` | eliancode/levenshtein | Both |
| `StringZilla` | ashvardanian/StringZilla | Both |
| `rapidfuzz-cpp` | rapidfuzz/rapidfuzz-cpp | CPU |
| `edlib` | Martinsos/edlib | CPU |
| `can1357.cpp` | The gist of can1357, `levenshtein_vec.cpp` | CPU |
| `nekrolm-unsafe.rs` | The gist of Nekrolm, `unsafe.rs` | CPU |
| `juliascript.ll` | The gist of julia-script, `levenshtein.ll` | CPU |
| `sandsnip3r.cu` | The gist of SandSnip3r, `levenshtein_cuda.cu` | GPU |
| `seqblaze` | astding/seqblaze | GPU |
| `editdist-bench` | karims/editdist-bench | GPU |
| `cuda-edit-distance-wavefront` | jacobgeisen/cuda-edit-distance-wavefront | GPU |

To use sources in another directory, give that directory in `LEV_THIRD_PARTY`, or link each path of the table into `third_party/`.
`bench/build.sh` checks the sums of the files that exist.

## Check the program

[`CMakeLists.txt`](../CMakeLists.txt) builds the runtime dispatcher library `levenshtein`, one shared library for each enabled algorithm and CMake-enabled Alpaka API, and the program `check`.
`LEV_ALGORITHMS` selects any combination of `Myers`, `WagnerFischer` and `WagnerFischerTiled`; its default is `Myers;WagnerFischer;WagnerFischerTiled`. For example, `-DLEV_ALGORITHMS=Myers` builds only Myers, while `-DLEV_ALGORITHMS="WagnerFischer;WagnerFischerTiled"` builds the two Wagner–Fischer implementations.
`check --list-algorithms` prints the enabled algorithm names, and `check --algorithm NAME --list` prints the compiled backend triples for that algorithm. `check --algorithm NAME --backend api:deviceKind:executor [word list]` selects algorithm and backend. Without `--algorithm`, `LEV_ALGORITHM` or the first enabled algorithm is used; without `--backend`, `LEV_ALPAKA_BACKEND` or the first compiled backend is used.
`check` compares every distance with the scalar Wagner–Fischer recurrence.
State the compilers. The CUDA build needs a GCC 15 host compiler.

```bash
words=third_party/languages/levenshtein/levenshtein-words.txt
CC=clang-22 CXX=clang++-22 cmake -S . -B build/serial -DCMAKE_BUILD_TYPE=Release -Dalpaka_DEP_OMP=OFF
cmake --build build/serial
build/serial/check --algorithm Myers --backend host:cpu:cpuSerial "$words"
build/serial/check --algorithm WagnerFischer --backend host:cpu:cpuSerial "$words"
build/serial/check --algorithm WagnerFischerTiled --backend host:cpu:cpuSerial "$words"

CC=gcc-15 CXX=g++-15 cmake -S . -B build/cuda -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CUDA_COMPILER="$CUDA_HOME/bin/nvcc" -DCMAKE_CUDA_HOST_COMPILER=g++-15 -DCMAKE_CUDA_ARCHITECTURES=121 \
    -Dalpaka_DEP_CUDA=ON -Dalpaka_DEP_OMP=OFF
cmake --build build/cuda
build/cuda/check --list-algorithms
build/cuda/check --algorithm Myers --list
build/cuda/check --algorithm Myers --backend cuda:nvidiaGpu:gpuCuda "$words"
build/cuda/check --algorithm WagnerFischerTiled --backend cuda:nvidiaGpu:gpuCuda "$words"
```

Without `-Dalpaka_DEP_OMP=OFF`, the CPU build uses the OpenMP executor of alpaka.

## Run the races

For the separate multicore CPU experiment, see [multicore.md](multicore.md#reproduce).

```bash
words=third_party/languages/levenshtein/levenshtein-words.txt
bench/build.sh cpu
taskset -c 19 build/cpu/compare "$words" > results/cpu-cortex-x925.tsv

export CUDA_HOME=/usr/local/cuda CUDA_ARCH=sm_121
bench/build.sh gpu
taskset -c 14 build/gpu/compare "$words" > results/gpu-gb10.tsv
```

- `taskset` pins the driver to one core. Select a core that no other work uses.
- Each build states the entries that the machine cannot build.
- One run of the driver writes one result file. The file holds the three runs of both inputs. Do not join the output of two runs: `bench/tables.py` refuses a repeated run.
- Without a word list, the driver runs the boundary checks only.
- The name of a result file starts with `cpu-` or `gpu-`. A new machine needs a row in [`results/machines.tsv`](../results/machines.tsv).

## Run the two-row race

```bash
two_rows/race.sh 19 > results/rows-cortex-x925.tsv
```

- The argument is the core that runs the entries.
- The script builds each entry in `build/rows/` and checks the entry of this repository. It names each entry that it leaves out.
- `CARGO` names cargo. The default is `cargo-1.97`. `LEV_CXX` names the compiler of the entry. The default is `g++-15`.
- The race takes 36 s for each entry, and more for Python.

## Write the tables and the animations

```bash
bench/render.sh cpu-ryzen-9950x3d multicore/a2c70f1/ryzen-9950x3d/16 gpu-gb10 rows-ryzen-9950x3d
```

The arguments name the result files of the animations. The prefix of a name selects the race.
The script writes `docs/results.md`, the table of `README.md` and `media/<race>-race` as MP4 and GIF for each argument.
The tables use every file in `results/`.
On the first run, `bench/icons.sh` fetches the marks and the fonts into `build/icons/`.
`bench/tables.py` alone writes the tables. It needs no Pycairo and no FFmpeg.
