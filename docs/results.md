# Results

`bench/tables.py` writes this file from the files in `results/`.
Each time is for one list call on 72 words, which gives 2,556 distances.
The input `words` is the word list of bddicken/languages.
The input `letters` keeps each length and replaces each byte with a random lowercase letter.
A dash marks an entry that the build of the machine leaves out.
Bold marks the smallest time in a column. The control does not count.

- CPU and GPU races: times in µs. See [method.md](method.md) and [multicore.md](multicore.md).
  Each time is the median of three run medians. A run has 51 timed passes of each entry.
  The entry `alpaka control` times the alpaka function a second time.
- [Original benchmark rules](bddicken-rules.md): times in ms.
  Each time is the median of three runs. A run gives the mean time of the list calls in 10 s.

## Machines

| Result | Machine | Toolchain |
| --- | --- | --- |
| `results/cpu-ryzen-9950x3d.tsv` | AMD Ryzen 9 9950X3D, one core | Clang 22.1.2, rustc 1.97.1 |
| `results/cpu-i9-10980xe.tsv` | Intel Core i9-10980XE, one core | Clang 22.1.8, rustc 1.97.1 |
| `results/cpu-cortex-x925.tsv` | NVIDIA GB10, one Cortex-X925 core | Clang 22.1.8, rustc 1.97.1 |
| `results/multicore/a2c70f1/ryzen-9950x3d/16.tsv` | AMD Ryzen 9 9950X3D, 16 physical cores | Clang 22.1.2 |
| `results/gpu-gb10.tsv` | NVIDIA GB10 GPU, host thread on one Cortex-A725 core of the GB10 | Clang 22.1.8, NVCC 13.0.48 with GCC 15.2.0, sm_121 |
| `results/gpu-titan-rtx.tsv` | NVIDIA TITAN RTX, host thread on one core of an Intel Core i9-10980XE | Clang 22.1.8, NVCC 13.0.88 with GCC 15.2.0, sm_75 |
| `results/gpu-rtx-2000e-ada.tsv` | NVIDIA RTX 2000E Ada Generation, host thread on one core of an AMD Ryzen 9 9950X3D | Clang 22.1.2, NVCC 13.5.79 with GCC 15.2.0, sm_89 |
| `results/rows-ryzen-9950x3d.tsv` | AMD Ryzen 9 9950X3D, one core | GCC 15.2.0, cargo 1.97.1, Zig 0.13.0, OpenJDK 25.0.5.1, .NET 10.0.116, CPython 3.14.4 |
| `results/rows-i9-10980xe.tsv` | Intel Core i9-10980XE, one core | GCC 15.2.0, cargo 1.97.1, Zig 0.13.0, CPython 3.12.3 |
| `results/rows-cortex-x925.tsv` | NVIDIA GB10, one Cortex-X925 core | GCC 15.2.0, cargo 1.97.1, Zig 0.13.0, OpenJDK 25.0.5.1, .NET 10.0.116, CPython 3.12.3 |

## First entry on each machine

| Race | Machine | Input | First entry | Time | alpaka |
| --- | --- | --- | --- | ---: | ---: |
| CPU race | Ryzen 9 9950X3D | `words` | alpaka | 93.8 µs | 93.8 µs |
| CPU race | Ryzen 9 9950X3D | `letters` | alpaka | 104.3 µs | 104.3 µs |
| CPU race | Core i9-10980XE | `words` | alpaka | 223.5 µs | 223.5 µs |
| CPU race | Core i9-10980XE | `letters` | alpaka | 266.8 µs | 266.8 µs |
| CPU race | Cortex-X925 | `words` | alpaka | 259.6 µs | 259.6 µs |
| CPU race | Cortex-X925 | `letters` | alpaka | 317.9 µs | 317.9 µs |
| Multicore CPU race | Ryzen 9 9950X3D | `words` | alpaka | 11.7 µs | 11.7 µs |
| Multicore CPU race | Ryzen 9 9950X3D | `letters` | alpaka | 15.8 µs | 15.8 µs |
| GPU race | GB10 | `words` | alpaka | 44.4 µs | 44.4 µs |
| GPU race | GB10 | `letters` | alpaka | 44.4 µs | 44.4 µs |
| GPU race | TITAN RTX | `words` | alpaka | 65.6 µs | 65.6 µs |
| GPU race | TITAN RTX | `letters` | alpaka | 65.0 µs | 65.0 µs |
| GPU race | RTX 2000E Ada | `words` | alpaka | 68.2 µs | 68.2 µs |
| GPU race | RTX 2000E Ada | `letters` | alpaka | 68.1 µs | 68.1 µs |
| Original benchmark rules | Ryzen 9 9950X3D | `words` | C++ with alpaka | 26.9 ms | 26.9 ms |
| Original benchmark rules | Core i9-10980XE | `words` | C++ with alpaka | 25.9 ms | 25.9 ms |
| Original benchmark rules | Cortex-X925 | `words` | C++ with alpaka | 23.3 ms | 23.3 ms |

## CPU race, 1 thread, times in µs

### `words`

| Entry | Ryzen 9 9950X3D | Core i9-10980XE | Cortex-X925 |
| --- | ---: | ---: | ---: |
| [alpaka](../levenshtein.cpp) | **93.8** | **223.5** | **259.6** |
| [alpaka control](../levenshtein.cpp) | 94.1 | 223.2 | 259.5 |
| [bitemyapp](https://github.com/bitemyapp/fast-levenshtein/tree/28cfc1ea3b31ac939de82478198a16d855f65a53) | 111.7 | 375.8 | 1,703.6 |
| [eliancode](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_cpu.cpp) | 155.3 | 238.7 | — |
| [can1357](https://gist.github.com/can1357/e3ed79b1e56221e1588f693117c8c3c9/e0ee2081299ee3ba486e0239f078d4aa9ae0a866) | 167.6 | 341.0 | 574.3 |
| [JuliaScript](https://gist.github.com/julia-script/8b600f17e5d745cd982b7a8b9b596b25/54e6019929822779cf7dceed67efa25c21069a57) | 561.2 | 816.1 | — |
| [Nekrolm](https://gist.github.com/Nekrolm/1186cc82c8dadb43bfa54c796246dc61/cd6464e507aea87868cfe41e56b9833ee7398917) | 658.0 | 809.2 | 1,771.6 |
| [StringZilla](https://github.com/ashvardanian/StringZilla/tree/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla/levenshtein) | 550.0 | 823.2 | 1,297.4 |
| [RapidFuzz](https://github.com/rapidfuzz/rapidfuzz-cpp/tree/a8127f1acfd8815b0c8f618bfbd35bacbb1ed9ae) | 1,982.3 | 2,920.7 | 2,430.0 |
| [Edlib](https://github.com/Martinsos/edlib/tree/ec2310eda1841ab48c14cd3d866778a4f5eb1491) | 5,993.5 | 13,444.6 | 7,481.7 |

### `letters`

| Entry | Ryzen 9 9950X3D | Core i9-10980XE | Cortex-X925 |
| --- | ---: | ---: | ---: |
| [alpaka](../levenshtein.cpp) | **104.3** | **266.8** | **317.9** |
| [alpaka control](../levenshtein.cpp) | 104.7 | 269.0 | 318.0 |
| [bitemyapp](https://github.com/bitemyapp/fast-levenshtein/tree/28cfc1ea3b31ac939de82478198a16d855f65a53) | 109.3 | 364.3 | 1,702.7 |
| [eliancode](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_cpu.cpp) | 191.2 | 297.1 | — |
| [can1357](https://gist.github.com/can1357/e3ed79b1e56221e1588f693117c8c3c9/e0ee2081299ee3ba486e0239f078d4aa9ae0a866) | 166.0 | 336.2 | 572.8 |
| [JuliaScript](https://gist.github.com/julia-script/8b600f17e5d745cd982b7a8b9b596b25/54e6019929822779cf7dceed67efa25c21069a57) | 780.1 | 1,085.7 | — |
| [Nekrolm](https://gist.github.com/Nekrolm/1186cc82c8dadb43bfa54c796246dc61/cd6464e507aea87868cfe41e56b9833ee7398917) | 917.6 | 1,086.3 | 2,251.5 |
| [StringZilla](https://github.com/ashvardanian/StringZilla/tree/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla/levenshtein) | 551.8 | 825.3 | 1,296.8 |
| [RapidFuzz](https://github.com/rapidfuzz/rapidfuzz-cpp/tree/a8127f1acfd8815b0c8f618bfbd35bacbb1ed9ae) | 1,979.6 | 2,939.4 | 2,429.6 |
| [Edlib](https://github.com/Martinsos/edlib/tree/ec2310eda1841ab48c14cd3d866778a4f5eb1491) | 6,033.3 | 13,419.2 | 7,524.7 |

## Multicore CPU race, 16 threads, times in µs

### `words`

| Entry | Ryzen 9 9950X3D |
| --- | ---: |
| [alpaka](../experiments/multicore.cpp) | **11.7** |
| [alpaka control](../experiments/multicore.cpp) | 11.6 |
| [eliancode](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_cpu.cpp) | 21.6 |
| [alpaka patterns](../experiments/forms/patterns_across_lanes.cpp) | 47.1 |

### `letters`

| Entry | Ryzen 9 9950X3D |
| --- | ---: |
| [alpaka](../experiments/multicore.cpp) | **15.8** |
| [alpaka control](../experiments/multicore.cpp) | 15.5 |
| [eliancode](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_cpu.cpp) | 21.9 |
| [alpaka patterns](../experiments/forms/patterns_across_lanes.cpp) | 40.4 |

## GPU race, 1 GPU, times in µs

### `words`

| Entry | GB10 | TITAN RTX | RTX 2000E Ada |
| --- | ---: | ---: | ---: |
| [alpaka](../levenshtein.cpp) | **44.4** | **65.6** | **68.2** |
| [alpaka control](../levenshtein.cpp) | 44.5 | 65.5 | 68.3 |
| [SandSnip3r](https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/948186dbcb12ef287ee56af678b3cc6cd3ad4813) | 49.2 | 66.5 | 79.8 |
| [StringZilla warp](https://github.com/ashvardanian/StringZilla/blob/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla/levenshtein/simt.cuh) | 162.8 | — | 164.4 |
| [SeqBlaze](https://github.com/astding/seqblaze/blob/9da79632109bf28d515e9849141d25cbd3516cb6/crates/seqblaze-cuda/kernels/levenshtein.cuh) | 227.2 | 311.3 | 272.8 |
| [karims](https://github.com/karims/editdist-bench/blob/a785d0744539d4f7227a158a2602ae84fdb9b7bd/csrc/gpu_myers.cuh) | 571.1 | 662.7 | 588.8 |
| [eliancode packed](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu.cu) | 201.1 | 247.9 | 212.5 |
| [eliancode striped](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu_shortcuts.cu) | 184.5 | 240.6 | 215.7 |
| [jacobgeisen](https://github.com/jacobgeisen/cuda-edit-distance-wavefront/blob/03399dd0c8efac01a8348c159c4136e6aaafbb69/competing_baselines.cu) | 2,014.3 | 2,407.1 | 1,956.7 |

### `letters`

| Entry | GB10 | TITAN RTX | RTX 2000E Ada |
| --- | ---: | ---: | ---: |
| [alpaka](../levenshtein.cpp) | **44.4** | **65.0** | **68.1** |
| [alpaka control](../levenshtein.cpp) | 44.3 | 64.9 | 68.1 |
| [SandSnip3r](https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/948186dbcb12ef287ee56af678b3cc6cd3ad4813) | 48.9 | 65.2 | 79.5 |
| [StringZilla warp](https://github.com/ashvardanian/StringZilla/blob/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla/levenshtein/simt.cuh) | 162.8 | — | 164.2 |
| [SeqBlaze](https://github.com/astding/seqblaze/blob/9da79632109bf28d515e9849141d25cbd3516cb6/crates/seqblaze-cuda/kernels/levenshtein.cuh) | 226.1 | 315.1 | 270.9 |
| [karims](https://github.com/karims/editdist-bench/blob/a785d0744539d4f7227a158a2602ae84fdb9b7bd/csrc/gpu_myers.cuh) | 571.2 | 660.5 | 589.2 |
| [eliancode packed](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu.cu) | 201.1 | 247.9 | 212.8 |
| [eliancode striped](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu_shortcuts.cu) | 192.9 | 249.4 | 223.7 |
| [jacobgeisen](https://github.com/jacobgeisen/cuda-edit-distance-wavefront/blob/03399dd0c8efac01a8348c159c4136e6aaafbb69/competing_baselines.cu) | 2,011.0 | 2,403.3 | 1,955.9 |

## Original benchmark rules, 1 thread, times in ms

### `words`

| Entry | Ryzen 9 9950X3D | Core i9-10980XE | Cortex-X925 |
| --- | ---: | ---: | ---: |
| [C++ with alpaka](../experiments/bddicken-rules/two_rows.cpp) | **26.9** | **25.9** | **23.3** |
| [Rust](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/rust/src/levenshtein.rs) | 36.6 | 83.5 | 42.6 |
| [Rust, `-C target-cpu=native`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/rust/src/levenshtein.rs) | 49.7 | 83.7 | 40.4 |
| [Zig](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/zig/levenshtein.zig) | 39.1 | 83.7 | 42.5 |
| [Fortran](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/fortran/levenshtein.f90) | 47.0 | 50.0 | 41.3 |
| [Fortran, `-march=native`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/fortran/levenshtein.f90) | 47.0 | 50.4 | 32.7 |
| [C++](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/cpp/run.cpp) | 47.5 | 47.9 | 32.7 |
| [C](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/c/levenshtein.c) | 57.1 | 55.6 | 38.3 |
| [C, `-march=native`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/c/levenshtein.c) | 56.9 | 55.6 | 30.0 |
| [Java](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/jvm/levenshtein.java) | 60.6 | — | 77.1 |
| [C#](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/csharp/in-process/code.cs) | 72.1 | — | 72.7 |
| [Python](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/py/levenshtein.py) | 3,310.4 | 14,411.4 | 7,050.1 |

## Runs

Each cell is the time of one run, in the unit of its race.

### `results/cpu-ryzen-9950x3d.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 93.9 | 93.8 | 93.7 | 104.5 | 104.3 | 104.3 |
| alpaka control | 94.1 | 94.3 | 93.9 | 104.7 | 104.7 | 104.8 |
| bitemyapp | 111.5 | 111.7 | 111.8 | 109.3 | 109.2 | 109.3 |
| eliancode | 155.3 | 155.1 | 155.4 | 191.2 | 191.4 | 191.1 |
| can1357 | 167.3 | 167.6 | 167.6 | 165.8 | 166.0 | 166.0 |
| JuliaScript | 561.2 | 560.7 | 561.2 | 780.5 | 780.0 | 780.1 |
| Nekrolm | 657.0 | 658.1 | 658.0 | 917.1 | 917.7 | 917.6 |
| StringZilla | 549.9 | 550.0 | 550.9 | 551.8 | 551.8 | 552.3 |
| RapidFuzz | 1,982.5 | 1,980.9 | 1,982.3 | 1,979.6 | 1,981.2 | 1,978.9 |
| Edlib | 5,993.5 | 5,993.3 | 5,995.6 | 6,027.3 | 6,033.3 | 6,035.9 |

### `results/cpu-i9-10980xe.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 223.7 | 223.2 | 223.5 | 266.5 | 266.9 | 266.8 |
| alpaka control | 223.5 | 223.1 | 223.2 | 267.0 | 269.6 | 269.0 |
| bitemyapp | 378.4 | 373.9 | 375.8 | 364.3 | 364.2 | 365.7 |
| eliancode | 239.8 | 238.7 | 238.5 | 297.6 | 296.8 | 297.1 |
| can1357 | 341.0 | 341.1 | 339.5 | 336.2 | 335.8 | 337.9 |
| JuliaScript | 819.6 | 816.1 | 815.0 | 1,085.7 | 1,085.7 | 1,090.6 |
| Nekrolm | 806.8 | 812.8 | 809.2 | 1,084.7 | 1,086.3 | 1,088.4 |
| StringZilla | 826.7 | 819.8 | 823.2 | 825.3 | 825.4 | 823.8 |
| RapidFuzz | 2,920.7 | 2,931.9 | 2,916.1 | 2,939.4 | 2,937.2 | 2,939.4 |
| Edlib | 13,444.6 | 13,429.2 | 13,460.5 | 13,431.8 | 13,419.2 | 13,403.5 |

### `results/cpu-cortex-x925.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 259.6 | 259.3 | 259.6 | 317.9 | 317.6 | 318.0 |
| alpaka control | 259.7 | 259.5 | 259.3 | 318.0 | 317.9 | 318.0 |
| bitemyapp | 1,703.8 | 1,703.6 | 1,703.6 | 1,702.7 | 1,703.2 | 1,702.4 |
| can1357 | 574.3 | 574.8 | 574.3 | 572.9 | 572.8 | 572.7 |
| Nekrolm | 1,772.4 | 1,771.6 | 1,770.8 | 2,253.4 | 2,251.5 | 2,250.3 |
| StringZilla | 1,297.8 | 1,297.4 | 1,297.3 | 1,297.5 | 1,296.8 | 1,296.8 |
| RapidFuzz | 2,429.6 | 2,430.0 | 2,430.7 | 2,429.6 | 2,429.1 | 2,430.2 |
| Edlib | 7,481.7 | 7,479.7 | 7,483.0 | 7,526.4 | 7,524.7 | 7,523.8 |

### `results/multicore/a2c70f1/ryzen-9950x3d/16.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 10.6 | 11.7 | 12.7 | 15.8 | 16.0 | 15.7 |
| alpaka control | 11.6 | 11.6 | 12.3 | 15.5 | 15.7 | 15.5 |
| eliancode | 21.6 | 27.5 | 21.0 | 21.9 | 22.1 | 21.8 |
| alpaka patterns | 46.1 | 47.1 | 47.2 | 40.4 | 40.6 | 39.5 |

### `results/gpu-gb10.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 44.5 | 44.4 | 44.4 | 44.4 | 44.5 | 44.3 |
| alpaka control | 44.7 | 44.5 | 44.5 | 44.5 | 44.3 | 44.3 |
| SandSnip3r | 49.2 | 49.2 | 49.0 | 48.9 | 48.9 | 48.8 |
| StringZilla warp | 162.9 | 162.7 | 162.8 | 162.8 | 162.8 | 162.6 |
| SeqBlaze | 227.2 | 226.7 | 228.0 | 225.4 | 226.8 | 226.1 |
| karims | 571.1 | 571.0 | 571.1 | 571.1 | 571.2 | 571.2 |
| eliancode packed | 201.1 | 201.0 | 201.1 | 201.1 | 201.1 | 201.1 |
| eliancode striped | 184.8 | 184.5 | 184.4 | 192.9 | 192.9 | 192.8 |
| jacobgeisen | 2,014.3 | 2,014.6 | 2,014.2 | 2,011.3 | 2,011.0 | 2,010.9 |

### `results/gpu-titan-rtx.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 66.6 | 65.6 | 64.7 | 65.0 | 64.8 | 65.0 |
| alpaka control | 67.4 | 65.5 | 64.9 | 64.9 | 64.9 | 65.2 |
| SandSnip3r | 66.9 | 66.5 | 66.2 | 65.2 | 65.2 | 65.2 |
| SeqBlaze | 315.5 | 311.3 | 308.1 | 315.1 | 320.1 | 313.3 |
| karims | 669.7 | 662.7 | 659.9 | 664.4 | 660.3 | 660.5 |
| eliancode packed | 250.9 | 247.6 | 247.9 | 247.9 | 247.9 | 248.0 |
| eliancode striped | 241.8 | 240.6 | 240.0 | 249.5 | 249.1 | 249.4 |
| jacobgeisen | 2,430.2 | 2,407.1 | 2,405.1 | 2,403.3 | 2,403.2 | 2,409.1 |

### `results/gpu-rtx-2000e-ada.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 68.8 | 68.2 | 68.0 | 68.2 | 68.1 | 68.1 |
| alpaka control | 68.8 | 68.3 | 68.2 | 68.1 | 68.1 | 68.1 |
| SandSnip3r | 79.9 | 79.8 | 79.8 | 79.5 | 79.5 | 79.4 |
| StringZilla warp | 165.1 | 163.9 | 164.4 | 164.0 | 164.4 | 164.2 |
| SeqBlaze | 283.3 | 272.8 | 272.0 | 272.8 | 270.9 | 266.9 |
| karims | 589.0 | 588.8 | 588.7 | 589.2 | 589.2 | 589.1 |
| eliancode packed | 213.2 | 212.5 | 212.5 | 212.6 | 213.0 | 212.8 |
| eliancode striped | 215.8 | 215.7 | 215.7 | 223.8 | 223.7 | 223.7 |
| jacobgeisen | 2,048.7 | 1,956.7 | 1,953.2 | 1,955.9 | 1,959.3 | 1,953.1 |

### `results/rows-ryzen-9950x3d.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 |
| --- | ---: | ---: | ---: |
| C++ with alpaka | 26.7 | 26.9 | 27.0 |
| Rust | 36.4 | 36.6 | 36.6 |
| Rust, `-C target-cpu=native` | 49.6 | 49.7 | 49.7 |
| Zig | 38.9 | 39.1 | 39.2 |
| Fortran | 46.7 | 47.0 | 47.1 |
| Fortran, `-march=native` | 46.8 | 47.0 | 47.1 |
| C++ | 47.1 | 47.5 | 47.6 |
| C | 56.8 | 57.1 | 57.4 |
| C, `-march=native` | 56.5 | 56.9 | 57.0 |
| Java | 60.2 | 60.6 | 60.6 |
| C# | 72.1 | 71.3 | 72.1 |
| Python | 3,284.6 | 3,310.8 | 3,310.4 |

### `results/rows-i9-10980xe.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 |
| --- | ---: | ---: | ---: |
| C++ with alpaka | 25.7 | 25.9 | 25.9 |
| Rust | 83.5 | 84.0 | 81.9 |
| Rust, `-C target-cpu=native` | 83.8 | 83.7 | 81.4 |
| Zig | 83.7 | 84.0 | 81.9 |
| Fortran | 50.0 | 50.2 | 48.8 |
| Fortran, `-march=native` | 50.4 | 50.7 | 49.4 |
| C++ | 48.1 | 47.9 | 46.9 |
| C | 56.1 | 55.6 | 55.4 |
| C, `-march=native` | 56.9 | 55.6 | 54.5 |
| Python | 14,609.1 | 14,411.4 | 14,188.7 |

### `results/rows-cortex-x925.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 |
| --- | ---: | ---: | ---: |
| C++ with alpaka | 23.3 | 23.3 | 23.3 |
| Rust | 42.6 | 42.6 | 42.6 |
| Rust, `-C target-cpu=native` | 40.4 | 40.4 | 40.4 |
| Zig | 42.5 | 42.5 | 42.5 |
| Fortran | 41.1 | 41.3 | 41.3 |
| Fortran, `-march=native` | 32.7 | 32.7 | 32.7 |
| C++ | 32.7 | 32.7 | 32.7 |
| C | 38.3 | 38.3 | 38.3 |
| C, `-march=native` | 30.0 | 30.0 | 30.0 |
| Java | 77.2 | 77.1 | 77.1 |
| C# | 72.7 | 72.7 | 72.6 |
| Python | 7,050.1 | 7,034.3 | 7,051.6 |
