# Single-source comparison

[Run medians](compare.tsv) for [`levenshtein.cpp`](../../levenshtein.cpp), SHA-256
`fc104686922af398f31b9de3f84284ae3c1946bf9966e07f565f744bf6f44047`.
Each number in the [summary](../../README.md#one-source-three-execution-modes) is the median of five rounds.
Each round takes the median of three runs of 51 checked, warmed list calls. Time includes preparation,
transfers, kernel execution and synchronization. Aggregate each variant before choosing the faster CPU
reference. `final-control` repeats the same function to show timing noise; it is not another competitor.

Use the [comparison build](../../experiments/README.md#one-implementation-or-a-comparison) with these settings:

| `LEV_BACKEND` | `LEV_COMPARE` | Release build |
| --- | --- | --- |
| `serial`, `omp` | `final;multicore;route-a1` | Clang 22.1.2 on Ryzen, 22.1.8 on i9 and GB10; `-march=native` |
| `cuda` | `final;route-a2` | CUDA 13, GCC 15.2 host; SM 89 (Ada), 75 (TITAN), 121 (GB10) |

Use the TSV’s ordered `cpus` list and `workers` count. For example, on the GB10:

```bash
cpus=15,16,17,18,19,5,6,7,8,9,10,11,12,13,14,0,1,2,3,4
OMP_NUM_THREADS=20 OMP_DYNAMIC=false OMP_PROC_BIND=close OMP_PLACES="{${cpus//,/\},\{}}" \
    taskset -c "$cpus" build/team/bin/compare third_party/languages/levenshtein/levenshtein-words.txt
```

Odd rounds ran OpenMP (1, 8/10, 16/20), CUDA, serial; even rounds reversed that order.
Repeat a process if the cgroup’s `nr_throttled` changes. The GB10 uses the ten X925s first.

## What is shared?

Count nonblank, non-comment lines, including braces. The CPU queue, packing, pruning and SIMD
transport are in `packs`; the GPU pair mapping, shuffles, panel buffers and transfers are in `warps`.
Charge private branches and helpers outside those namespaces to their respective targets too:

- CPU: lines 40, 55–56, 58–59, 79–80, 103, 110, 127–129, 156, 215–782, 949, 966, 973.
- GPU: lines 16, 26, 100–102, 109, 157, 203–208, 784–937, 950, 959–960, 974.
- Of the rest, lines 63–213 are the shared algorithm; the remainder is common infrastructure.

Compared with the original 620-line integration, shared code grew from 94 to 180 lines,
but private code also grew, from 526 to 631. The diagonal loop is shared by the two-stripe
CPU scan and the GPU warp, not by every tile. No separate serial solver is compiled into the team build.
