# Single-source comparison

[Run medians](compare.tsv) for the **baseline** (`git show 54b8b32:levenshtein.cpp`), SHA-256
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

In the [shared sweep](../../levenshtein.cpp), placement supplies `read(tick, block)` and, for
cooperating lanes, the carry transport. `Stripe::sweep` advances the columns; `delta` reads
only the live rows. Serial and OpenMP use the same CPU code.

| Placement | What a lane owns | Carry between blocks |
| --- | --- | --- |
| Packed CPU | Several short patterns with guard bits | Reset at each independent register |
| Full CPU column | One pattern for one text | Local, including the runtime-height fallback |
| Split CPU column | Half a column | Across SIMD halves after two ticks |
| GPU panel | Up to 32 pattern bytes | Shuffle to the next lane after one tick; store at panel boundaries |

The CPU queue, packing and pruning remain in `packs`; the GPU pair mapping, panel buffers
and transfers remain in `warps`. Count nonblank, non-comment lines including braces, charging
private branches and helpers outside those namespaces to their respective targets too.

**Shared sweep** (SHA-256 `721b6252dff077004afae1cf6bbe979f5d06a3a84560182109019def68711aad`):

- CPU: lines 41, 56–57, 59–60, 80–81, 104, 111, 151, 168–169, 178, 214, 220, 226–227, 257–262, 268–272, 291–800, 945, 962, 969.
- GPU: lines 27, 101–103, 110, 152, 166, 232–237, 245, 252–253, 273, 802–933, 946, 955–956, 970.
- Of the rest, lines 64–289 are the shared algorithm; the remainder is common infrastructure.

**Baseline** (`54b8b32`):

- CPU: lines 40, 55–56, 58–59, 79–80, 103, 110, 127–129, 156, 215–782, 949, 966, 973.
- GPU: lines 16, 26, 100–102, 109, 157, 203–208, 784–937, 950, 959–960, 974.
- Of the rest, lines 63–213 are the shared algorithm; the remainder is common infrastructure.

The baseline shared its diagonal loop only between the split CPU scan and the GPU warp.
The shared sweep reduces private code from 631 to 574 lines, still above the original
620-line solver’s 526. These are source counts, not a measure of execution time.
