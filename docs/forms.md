# The two forms alone

[`levenshtein.cpp`](../levenshtein.cpp) holds two placements of the algorithm and selects one by the backend of the build.
`forms/` holds each placement alone, as `levenshtein.cpp` has it.

| File | Placement | Lines of code |
| --- | --- | ---: |
| [`forms/blocks_across_lanes.cpp`](../forms/blocks_across_lanes.cpp) | The blocks of a pattern across the lanes of a warp. `levenshtein.cpp` uses it on a GPU. | 228 |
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
| CPU, Ryzen 9 9950X3D, 1 thread | 2,970.6 / 2,972.6 | 93.4 / 104.0 |
| CPU, Core i9-10980XE, 1 thread | 5,359.1 / 5,352.4 | 224.3 / 270.1 |
| CPU, Cortex-X925, 1 thread | 3,514.1 / 3,496.1 | 259.7 / 318.3 |
| GPU, GB10 | 45.7 / 45.5 | does not run |
| GPU, TITAN RTX | 72.4 / 71.9 | does not run |
| GPU, RTX 2000E Ada | 73.9 / 74.0 | does not run |

- Blocks across lanes on a CPU: a warp of a CPU backend of alpaka has one lane.
  A panel then holds 32 pattern bytes, and a pair runs its panels one after the other.
- Patterns across lanes on a GPU: the build for CUDA ends with a warning. The kernel calls a function that exists for the host only.
  The device code then has no scan, and the check of the distances fails.
  The scans read tables in containers of the host, and they select their instances through tables of function pointers.
