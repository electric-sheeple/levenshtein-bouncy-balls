# Build and compare experiments

Run these commands from the repository root after [fetching the sources](../docs/reproduce.md#fetch-the-sources).
The default target stays [the standalone program](../levenshtein.cpp). Use the same names
for a single checker (`LEV_EXPERIMENT`) or a list of competitors (`LEV_COMPARE`).

| Name | Implementation | Where it runs |
| --- | --- | --- |
| [`final`](../levenshtein.cpp) | Standalone entry, CPU packs or GPU warps | CPU, GPU |
| [`gpu-*`](#single-source-tuning) | Fixed profiles of the same standalone entry | CUDA |
| [`patterns`](forms/patterns_across_lanes.cpp) | Original patterns across lanes | CPU |
| [`blocks`](forms/blocks_across_lanes.cpp) | Original blocks across lanes | CPU, GPU |
| [`multicore`](multicore.cpp) | Route B: independent pair tiles | CPU |
| [`route-a1`](route_a1.cpp) | CPU scan adapted to teams | CPU |
| [`route-a2`](route_a2.cpp) | GPU wavefront adapted to CPU SIMD | CPU, GPU |
| [`route-c`](route_c.cpp) | [Numeric Wagner–Fischer tiles](../docs/forms.md#route-c-numeric-tiles) | CPU, CUDA |
| [`runtime-myers`](runtime/levenshtein.cpp) | Myers by [@psychocoderHPC] | CPU, GPU |
| [`runtime-tiled`](runtime/levenshtein_tiled.cpp) | Tiled Wagner–Fischer by [@psychocoderHPC] | CPU, GPU |
| [`bddicken-rules`](bddicken-rules/two_rows.cpp) | Two-row Wagner–Fischer | Serial CPU |

**For the closest comparison with bddicken/languages**, use
[`experiments/bddicken-rules/race.sh`](bddicken-rules/race.sh). It uses the
[original runner and timing rules](../docs/bddicken-rules.md). Putting the same code in
`LEV_COMPARE` instead measures it under this repository’s list-call rules.

## One implementation or a comparison

```bash
words=third_party/languages/levenshtein/levenshtein-words.txt
export CC=clang-22 CXX=clang++-22
cmake -S . -B build/a2 -DCMAKE_BUILD_TYPE=Release -DLEV_BACKEND=serial -DLEV_EXPERIMENT=route-a2
cmake --build build/a2
build/a2/check "$words"

cmake -S . -B build/team -DCMAKE_BUILD_TYPE=Release -DLEV_BACKEND=omp \
    -DLEV_COMPARE='final;multicore;route-a1;route-a2;route-c;runtime-myers;runtime-tiled'
cmake --build build/team -j
OMP_NUM_THREADS=4 OMP_DYNAMIC=false taskset -c 0-3 build/team/bin/compare "$words"

# Adapt 121 to your CUDA device. Use the same flags for a single checker.
CC=gcc-15 CXX=g++-15 cmake -S . -B build/device -DCMAKE_BUILD_TYPE=Release -DLEV_BACKEND=cuda \
    -DCMAKE_CUDA_COMPILER="$CUDA_HOME/bin/nvcc" -DCMAKE_CUDA_HOST_COMPILER=g++-15 \
    -DCMAKE_CUDA_ARCHITECTURES=121 -DLEV_COMPARE='final;blocks;route-a2;route-c;runtime-myers;runtime-tiled'
cmake --build build/device -j
build/device/bin/compare "$words"
```

Use a separate build directory per configuration. `LEV_BACKEND` selects `serial` or `omp`
on the host, or `cuda`, `hip` or `oneapi` on a device with the corresponding toolchain.
Without it, the standalone build accepts the low-level alpaka switches as before.

Without a word list, the [comparison driver](../bench/compare.cpp) checks the boundaries
of every entry. With a list it also checks each timed call against the C reference and
writes three medians per input as TSV. The first entry runs twice as a noise control.
Add single-file entries to [the catalog](entries.cmake); the driver needs no per-entry edits.

## Single-source tuning

These are compile-time choices in [one solver](../levenshtein.cpp), not
alternative source files. [Pending scans](../results/single-source/retest.tsv)
record the combinations to revisit on the final code.

### CPU tiles

| CMake option | Meaning | Default |
| --- | --- | --- |
| `LEV_CPU_PACKS` | SIMD packs per short tile, 1–8; 0 uses the width heuristic | 0 |
| `LEV_CPU_TEXTS` | Texts per job in a full short triangle on a team: 2–65536, 0 for byte budgets, `auto` for adaptive splitting, `bounded` to also cap mixed strips | auto |
| `LEV_CPU_SORT_SHORT` | Sort the short suffix on mixed lists only (`OFF`), always (`ON`), or never (`prefix`) | OFF |
| `LEV_CPU_TRIM` | Skip patterns already below the diagonal of a batch | ON |

For the [E7 scheduling choices](../results/single-source/e8/) use
`-DLEV_CPU_TEXTS=0 -DLEV_CPU_SORT_SHORT=ON -DLEV_CPU_TRIM=OFF`.
Capacity is **packs × logical lanes**, not a SIMD width override. To test
eight slots on the measured x86 machines use `-DLEV_CPU_PACKS=1`; on GB10
use `-DLEV_CPU_PACKS=2`. These settings also apply to hybrid's CPU half.
The long prefix stays sorted. [Prefix-only ranking](../results/single-source/g1/prefix/)
preserves the short order after peeling runs, before first-fit packing.
In a hybrid it can also change which words each device handles.
[Bounded jobs](../results/single-source/g1/bounded/) keep the byte budget
and apply the adaptive row limit when at least 32 short words remain.

### GPU traversal

In the CUDA example above, try
`-DLEV_COMPARE='gpu-e8;gpu-rev;gpu-solo;gpu-allshort;gpu-e9;final'`.
The first four entries cross traversal with pairing. Fixed entries do **not**
inherit overrides for `final`. Without a list this checks all selected plans.

Set `-DLEV_GPU_PROFILE=e8` for the length-sorted plan, `e9` (default) for
reversed short strips, or `e10` to also use a two-tick delay and active
padding. Other starting profiles: `rev`, `solo`, `allshort`, `guard`,
`prefix`. Override any of these axes independently; an empty value inherits
the profile. Use fresh build directories to avoid stale cache overrides.

| CMake option | Values | E8 | E9 |
| --- | --- | --- | --- |
| `LEV_GPU_ORDER` | `length` sorts all, `short_only` reverses only all-short lists, `reverse` reverses even the short suffix of mixed lists | length | reverse |
| `LEV_GPU_PAIRING` | Pair equal-length texts at warp stride: `off`, `mixed_only`, `equal_stride` | equal_stride | off |
| `LEV_GPU_SHORT_UNROLL` | Short-row loop, 1–64 | 2 | 4 |
| `LEV_GPU_WAVE_UNROLL` | Full cooperative group, 1–64 | 32 | 32 |
| `LEV_GPU_TAIL_UNROLL` | Predicated drain, 1–64 | 32 | 4 |
| `LEV_GPU_DELAY` | Ticks between successive warp stages, 1–4 | 1 | 1 |
| `LEV_GPU_PADDING` | Zero-filled gap between texts: `full` warp lag budget, `active` stage lag, or `wide` full budget with a two-tick minimum | full | full |

For example, `-DLEV_GPU_PROFILE=e8 -DLEV_GPU_PAIRING=off` isolates the
pairing change. Compare `-DLEV_COMPARE='gpu-e8;gpu-e9;gpu-e10;final'` and
`-DLEV_GPU_DELAY=2` to separate [E10's delay change from its padding change](../results/single-source/e10/).
Use `-DLEV_GPU_PADDING=wide` at both delays 1 and 2 to hold the leading
guard and each gap at 64 bytes on a 32-lane warp.
For hybrid, the CPU determines ownership and initial rank;
the GPU can reverse its own short band, not re-sort the CPU's records.
See the [measured choices and retest cases](../results/single-source/e9/#tuning-the-current-solver).

## One list on OpenMP and CUDA

The experimental `hybrid` backend builds [the same solver](../levenshtein.cpp) twice.
The [dispatcher](hybrid/hybrid.cpp) launches CUDA, runs the OpenMP team, then waits
and copies one mapped result array back to the caller. The two sides write disjoint
slots in original pair order. The three standalone builds need none of these files.

On the DGX Spark, with Clang 22, OpenMP and CUDA 13:

```bash
CC=clang-22 CXX=clang++-22 cmake -S . -B build/mixed -DCMAKE_BUILD_TYPE=Release \
    -DLEV_BACKEND=hybrid -DCMAKE_CUDA_ARCHITECTURES=121 \
    -DCMAKE_CUDA_COMPILER="$CUDA_HOME/bin/nvcc" -DCMAKE_CUDA_HOST_COMPILER=g++-15 \
    -DLEV_COMPARE='final;omp;cuda;sequential;runs-only;over-256;over-64'
cmake --build build/mixed -j4
OMP_NUM_THREADS=10 OMP_DYNAMIC=false OMP_PROC_BIND=close OMP_PLACES='{5},{6},{7},{8},{9},{15},{16},{17},{18},{19}' \
    taskset -c 5-9,15-19 build/mixed/bin/compare third_party/languages/levenshtein/levenshtein-words.txt
```

Here `final` gives the CPU every pair involving a uniform word and every pair
with **both** lengths above 320 bytes. CUDA takes the rest. `sequential` waits
for CUDA before starting the same CPU work. `runs-only`, `over-256` and `over-64`
give the CPU just the uniform pairs or lower the length threshold. `omp` and
`cuda` each solve the whole list. See [measurements and limitations](../results/hybrid/).
Omit `LEV_COMPARE` in a fresh build directory to build just the hybrid checker (`check`).

### Three-way GB10 comparison

Use the same configure command in a fresh `build/three-way` directory, replacing
the comparison list with `-DLEV_COMPARE='three-way;one-queue;final;omp;cuda'`.
Put the ten X925s first, then the ten A725s. The ordering matters for speed, not correctness.

```bash
cmake --build build/three-way -j4
python3 results/hybrid/inputs.py build/three-way/lists
export OMP_NUM_THREADS=20 OMP_DYNAMIC=false OMP_PROC_BIND=close
export OMP_PLACES='{15},{16},{17},{18},{19},{5},{6},{7},{8},{9},{10},{11},{12},{13},{14},{0},{1},{2},{3},{4}'
for list in third_party/languages/levenshtein/levenshtein-words.txt build/three-way/lists/*.txt; do
    taskset -c 0-19 build/three-way/bin/compare "$list"
done
```

`three-way` and `one-queue` give CUDA exactly the same pairs. Only `three-way`
separates the CPU work by core class. With a team other than 20 both use one
queue. [GB10 results](../results/hybrid/#three-way-partition).

By default, `final` and `check` use the original hybrid split. To try a crossover,
configure with e.g. `-DLEV_HYBRID_MIN_WORDS=128`: lists of **128 words or more**
use `three-way`. This does not change the OpenMP team or the fixed comparison
entries. Only the wrapper needs recompiling. Set the value to empty to reset it.

## Runtime selection

`-DLEV_EXPERIMENT=runtime` builds the [dispatcher](runtime/dispatcher.cpp) by [@psychocoderHPC] and all
applicable plugins beside `check`. Use `-DLEV_ALGORITHMS='Myers;WagnerFischerTiled'`
to narrow the set. For a mixed CPU/CUDA build, use a fresh `build/runtime` directory, replace `-DLEV_BACKEND=cuda` with
`-Dalpaka_DEP_CUDA=ON -Dalpaka_DEP_OMP=OFF` and replace `-DLEV_COMPARE=...` with
`-DLEV_EXPERIMENT=runtime`. Then use:

```bash
build/runtime/check --list-algorithms
build/runtime/check --algorithm WagnerFischerTiled --list
build/runtime/check --algorithm WagnerFischerTiled --backend cuda:nvidiaGpu:gpuCuda "$words"
```

`LEV_ALGORITHM` and `LEV_ALPAKA_BACKEND` are the environment alternatives. The comparison
driver selects each runtime entry before starting the timer.

[@psychocoderHPC]: https://github.com/psychocoderHPC
