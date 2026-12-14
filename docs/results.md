# Results

`bench/tables.py` writes this file from the files in `results/`.
Each time is in µs for one list call on 72 words, which gives 2,556 distances.
Each time is the median of three run medians. A run has 51 timed passes of each entry.
The input `words` is the word list of bddicken/languages.
The input `letters` keeps each length and replaces each byte with a random lowercase letter.
The entry `alpaka control` times the alpaka function a second time.
A dash marks an entry that the machine cannot build. [method.md](method.md) gives the conditions.
Bold marks the smallest time in a column. The control does not count.

## Machines

| Result | Machine | Toolchain |
| --- | --- | --- |
| `results/cpu-ryzen-9950x3d.tsv` | AMD Ryzen 9 9950X3D, one core | Clang 22.1.2, rustc 1.97.1 |
| `results/cpu-i9-10980xe.tsv` | Intel Core i9-10980XE, one core | Clang 22.1.8, rustc 1.97.1 |
| `results/cpu-cortex-x925.tsv` | NVIDIA GB10, one Cortex-X925 core | Clang 22.1.8, rustc 1.97.1 |
| `results/gpu-gb10.tsv` | NVIDIA GB10 GPU, host thread on one Cortex-A725 core of the GB10 | Clang 22.1.8, NVCC 13.0.48 with GCC 15.2.0, sm_121 |
| `results/gpu-titan-rtx.tsv` | NVIDIA TITAN RTX, host thread on one core of an Intel Core i9-10980XE | Clang 22.1.8, NVCC 13.0.88 with GCC 15.2.0, sm_75 |
| `results/gpu-rtx-2000e-ada.tsv` | NVIDIA RTX 2000E Ada Generation, host thread on one core of an AMD Ryzen 9 9950X3D | Clang 22.1.2, NVCC 13.5.79 with GCC 15.2.0, sm_89 |

## First entry on each machine

| Race | Machine | Input | First entry | Time | alpaka |
| --- | --- | --- | --- | ---: | ---: |
| CPU race | Ryzen 9 9950X3D | `words` | alpaka | 93.8 | 93.8 |
| CPU race | Ryzen 9 9950X3D | `letters` | alpaka | 104.3 | 104.3 |
| CPU race | Core i9-10980XE | `words` | alpaka | 223.5 | 223.5 |
| CPU race | Core i9-10980XE | `letters` | alpaka | 266.8 | 266.8 |
| CPU race | Cortex-X925 | `words` | alpaka | 259.6 | 259.6 |
| CPU race | Cortex-X925 | `letters` | alpaka | 317.9 | 317.9 |
| GPU race | GB10 | `words` | alpaka | 45.2 | 45.2 |
| GPU race | GB10 | `letters` | alpaka | 44.9 | 44.9 |
| GPU race | TITAN RTX | `words` | SandSnip3r | 66.1 | 72.5 |
| GPU race | TITAN RTX | `letters` | SandSnip3r | 65.0 | 72.0 |
| GPU race | RTX 2000E Ada | `words` | alpaka | 74.3 | 74.3 |
| GPU race | RTX 2000E Ada | `letters` | alpaka | 74.3 | 74.3 |

## CPU race, 1 thread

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

## GPU race, 1 GPU

### `words`

| Entry | GB10 | TITAN RTX | RTX 2000E Ada |
| --- | ---: | ---: | ---: |
| [alpaka](../levenshtein.cpp) | **45.2** | 72.5 | **74.3** |
| [alpaka control](../levenshtein.cpp) | 45.2 | 72.7 | 74.3 |
| [SandSnip3r](https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/948186dbcb12ef287ee56af678b3cc6cd3ad4813) | 48.7 | **66.1** | 80.4 |
| [StringZilla warp](https://github.com/ashvardanian/StringZilla/blob/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla/levenshtein/simt.cuh) | 163.6 | — | 164.9 |
| [SeqBlaze](https://github.com/astding/seqblaze/blob/9da79632109bf28d515e9849141d25cbd3516cb6/crates/seqblaze-cuda/kernels/levenshtein.cuh) | 227.7 | 306.5 | 272.0 |
| [karims](https://github.com/karims/editdist-bench/blob/a785d0744539d4f7227a158a2602ae84fdb9b7bd/csrc/gpu_myers.cuh) | 571.0 | 660.0 | 591.6 |
| [eliancode packed](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu.cu) | 201.0 | 247.7 | 213.8 |
| [eliancode striped](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu_shortcuts.cu) | 184.6 | 240.0 | 216.6 |
| [jacobgeisen](https://github.com/jacobgeisen/cuda-edit-distance-wavefront/blob/03399dd0c8efac01a8348c159c4136e6aaafbb69/competing_baselines.cu) | 2,039.2 | 2,294.0 | 1,965.8 |

### `letters`

| Entry | GB10 | TITAN RTX | RTX 2000E Ada |
| --- | ---: | ---: | ---: |
| [alpaka](../levenshtein.cpp) | **44.9** | 72.0 | **74.3** |
| [alpaka control](../levenshtein.cpp) | 45.0 | 72.0 | 74.3 |
| [SandSnip3r](https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/948186dbcb12ef287ee56af678b3cc6cd3ad4813) | 48.6 | **65.0** | 79.8 |
| [StringZilla warp](https://github.com/ashvardanian/StringZilla/blob/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla/levenshtein/simt.cuh) | 163.6 | — | 165.3 |
| [SeqBlaze](https://github.com/astding/seqblaze/blob/9da79632109bf28d515e9849141d25cbd3516cb6/crates/seqblaze-cuda/kernels/levenshtein.cuh) | 227.6 | 316.5 | 271.7 |
| [karims](https://github.com/karims/editdist-bench/blob/a785d0744539d4f7227a158a2602ae84fdb9b7bd/csrc/gpu_myers.cuh) | 571.2 | 660.5 | 592.0 |
| [eliancode packed](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu.cu) | 201.0 | 247.9 | 214.0 |
| [eliancode striped](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu_shortcuts.cu) | 193.1 | 249.0 | 224.7 |
| [jacobgeisen](https://github.com/jacobgeisen/cuda-edit-distance-wavefront/blob/03399dd0c8efac01a8348c159c4136e6aaafbb69/competing_baselines.cu) | 2,036.2 | 2,289.3 | 1,962.0 |

## Run medians

Each cell is the median of the 51 timed passes of one run.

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

### `results/gpu-gb10.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 45.5 | 45.2 | 45.0 | 45.2 | 44.9 | 44.7 |
| alpaka control | 45.3 | 45.2 | 44.8 | 45.1 | 45.0 | 44.8 |
| SandSnip3r | 48.9 | 48.7 | 48.7 | 48.6 | 48.6 | 48.7 |
| StringZilla warp | 163.7 | 163.4 | 163.6 | 163.5 | 163.7 | 163.6 |
| SeqBlaze | 229.1 | 225.4 | 227.7 | 227.5 | 227.6 | 230.9 |
| karims | 571.0 | 571.0 | 571.1 | 571.1 | 571.2 | 571.2 |
| eliancode packed | 200.9 | 201.0 | 201.0 | 201.1 | 200.9 | 201.0 |
| eliancode striped | 184.7 | 184.6 | 184.6 | 193.1 | 193.1 | 193.0 |
| jacobgeisen | 2,040.6 | 2,039.2 | 2,039.1 | 2,035.3 | 2,036.2 | 2,036.7 |

### `results/gpu-titan-rtx.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 73.2 | 72.5 | 71.7 | 71.9 | 72.2 | 72.0 |
| alpaka control | 73.3 | 72.7 | 71.9 | 71.9 | 72.0 | 72.1 |
| SandSnip3r | 66.5 | 66.1 | 65.9 | 65.0 | 65.0 | 65.3 |
| SeqBlaze | 300.6 | 310.7 | 306.5 | 314.7 | 323.4 | 316.5 |
| karims | 659.9 | 660.4 | 660.0 | 660.5 | 660.4 | 664.2 |
| eliancode packed | 247.7 | 247.2 | 248.0 | 247.6 | 248.1 | 247.9 |
| eliancode striped | 240.0 | 239.5 | 240.0 | 249.0 | 248.9 | 249.8 |
| jacobgeisen | 2,293.8 | 2,294.0 | 2,327.8 | 2,285.2 | 2,289.3 | 2,306.2 |

### `results/gpu-rtx-2000e-ada.tsv`

| Entry | `words` 1 | `words` 2 | `words` 3 | `letters` 1 | `letters` 2 | `letters` 3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| alpaka | 74.4 | 74.3 | 74.1 | 74.2 | 74.3 | 74.3 |
| alpaka control | 74.5 | 74.3 | 74.3 | 74.3 | 74.3 | 74.3 |
| SandSnip3r | 80.4 | 80.4 | 80.3 | 79.8 | 79.8 | 79.8 |
| StringZilla warp | 164.9 | 164.9 | 165.2 | 165.1 | 165.3 | 165.3 |
| SeqBlaze | 272.8 | 272.0 | 270.9 | 272.6 | 270.7 | 271.7 |
| karims | 591.5 | 591.6 | 591.6 | 592.1 | 591.9 | 592.0 |
| eliancode packed | 213.7 | 213.8 | 213.8 | 214.0 | 214.0 | 213.6 |
| eliancode striped | 216.5 | 216.6 | 216.6 | 224.8 | 224.7 | 224.7 |
| jacobgeisen | 1,959.6 | 1,969.6 | 1,965.8 | 1,964.2 | 1,962.0 | 1,960.9 |
