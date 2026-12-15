# The two forms alone

[`levenshtein.cpp`](../levenshtein.cpp) joins two placements of the algorithm in one file and selects one at runtime from the enabled backends.
It is a point of integration: 174 of its 704 lines of code serve both placements.
`forms/` holds each placement alone, as `levenshtein.cpp` has it. The two files are the starting points of further work.

- `forms/blocks_across_lanes.cpp` is a GPU program written with alpaka. It runs on a CPU, and it is slow there.
- `forms/patterns_across_lanes.cpp` is a CPU program written with alpaka. It does not run on a GPU.

| File | Placement | Lines of code |
| --- | --- | ---: |
| [`forms/blocks_across_lanes.cpp`](../forms/blocks_across_lanes.cpp) | The blocks of a pattern across the lanes of a warp. `levenshtein.cpp` uses it on a GPU. | 237 |
| [`forms/patterns_across_lanes.cpp`](../forms/patterns_across_lanes.cpp) | The patterns of a text across the lanes of a SIMD pack. `levenshtein.cpp` uses it on a CPU. | 450 |

The CMake variable `LEV_SOURCE` names the source of the library. Each file can be the alpaka entry of a race:

```bash
bench/build.sh cpu -DLEV_SOURCE=forms/blocks_across_lanes.cpp
bench/build.sh gpu -DLEV_SOURCE=forms/blocks_across_lanes.cpp
bench/build.sh cpu -DLEV_SOURCE=forms/patterns_across_lanes.cpp
```

## Each form on a CPU and on a GPU

Times are µs for one list, for `words` and for `letters`, with the method of the races.
[`results/forms/`](../results/forms) holds the result files.

| Machine | Blocks across lanes | Patterns across lanes |
| --- | ---: | ---: |
| CPU, Ryzen 9 9950X3D, 1 thread | 3,017.6 / 3,009.6 | 93.4 / 104.0 |
| CPU, Core i9-10980XE, 1 thread | 5,446.7 / 5,450.0 | 224.3 / 270.1 |
| CPU, Cortex-X925, 1 thread | 3,545.1 / 3,526.5 | 259.7 / 318.3 |
| GPU, GB10 | 44.5 / 44.4 | does not run |
| GPU, TITAN RTX | 65.0 / 64.8 | does not run |
| GPU, RTX 2000E Ada | 68.2 / 68.1 | does not run |

- Blocks across lanes on a CPU: a warp of a CPU backend of alpaka has one lane.
  A panel then holds 32 pattern bytes, and a pair runs its panels one after the other.
- Patterns across lanes on a GPU: the build for CUDA ends with a warning. The kernel calls a function that exists for the host only.
  The device code then has no scan, and the check of the distances fails.
  The scans read tables in containers of the host, and they select their instances through tables of function pointers.

## The open question

The two placements use different concepts: one puts the blocks of a pattern across the lanes, the other the patterns of a text.
One program for both devices needs one algorithm that serves both, or one statement that expresses both placements.
