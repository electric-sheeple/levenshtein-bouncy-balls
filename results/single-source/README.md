# Single-source comparison

[Plan, run and import scans](../../bench/scan/) with the ordinary checked driver.

[Pending retests](retest.tsv) are **not timings**. Within each `scan`, take
the Cartesian product of the comma-separated values, passing each
`-Dsetting=value` to a fresh [tuning build](../../experiments/README.md#single-source-tuning).
Keep unrelated settings at their defaults. The evidence column points to the
development measurements that motivated a scan, not coverage of every cell.
Include the standard list and independent short words, varying worker counts
on CPU. See [CPU interactions](e8/cross-device.md),
[GPU traversal](e9/), [GPU stage delay and padding](e10/) and
[GPU mixtures and grid size](e11/) and [the bounded repeat](e12/) for
the original observations and SQL import.
See [the post-sweep source audit](f/) and [decision inventory](f/decisions.tsv) for the next comparisons.
[G1](g1/) crosses CPU choices, tests launch binding and traces per-SM work.
Include a [one-byte transition](g1/prefix/) in the CPU scans, not just
pure short lists. [I preflight](i-preflight/) rehearses the specialist comparison.
[Training results](i-training/) test how well individual switches and pairs predict combinations on fresh lists.
[Scan reduction](i-reduction/) checks which subsets retain those minima and what transfers across machines.
[Ownership and scheduling](i-ownership/) separates the row and rank maps and checks a link placement effect.
[CPU placement controls](i-placement/) compare compiler settings across four linked addresses and two schedulers.
[Diagonal cuts](i-simplify/) use the same live suffix for job trimming and packed score extraction.
[Incoming edges](i-edges/) share score traversal and the next live interval across both sweep directions.

For `gpu-codegen`, also run E10's `long9` and `long16` lists. They cannot
execute short pairing. Keep compiler version and kernel fingerprints with
these [compiler-quirk contrasts](e10/#compiler-quirk-or-algorithmic-cost);
don't pool them with the runtime cost of pairing on short words.
For `gpu-fixed-layout`, vary the long-word count and include grid sizes
just below and above four times the SM count, not just powers of two.

[How much time does each device-specific optimization save?](frontier/) D3 tests 36 changes
and combinations against the same source, including inputs where the trade-off reverses.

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

## Stripe scheduling

[Matched run medians](stripe.tsv), in µs per list, **first stripe / compact / stripe scheduling**
(`54b8b32` / `5c56e2d` / `78f8ac7`, labelled `initial` / `baseline` / `final`).
Five rounds per configuration. The duplicate on i9/16 differed by 14.6% on words,
so we extended OpenMP on both x86 machines to eleven rounds, keeping all results.

| Target | 72 words | Random letters, same lengths |
| --- | ---: | ---: |
| Ryzen serial | 72.62 / 73.60 / 73.41 | 83.56 / 85.22 / 85.07 |
| Ryzen OpenMP 1 | 73.01 / 73.87 / 73.82 | 83.83 / 85.38 / 85.24 |
| Ryzen OpenMP 8 | 12.07 / 12.24 / 12.36 | 15.06 / 15.14 / 15.24 |
| Ryzen OpenMP 16 | 11.48 / 11.35 / 11.57 | 13.77 / 13.96 / 14.18 |
| RTX 2000E Ada | 43.48 / 44.00 / 43.84 | 61.18 / 61.94 / 62.02 |
| i9 serial | 178.17 / 179.29 / 174.35 | 205.48 / 208.26 / 204.77 |
| i9 OpenMP 1 | 176.30 / 176.76 / 176.44 | 203.26 / 206.19 / 205.26 |
| i9 OpenMP 8 | 33.90 / 33.63 / 34.06 | 42.91 / 42.67 / 43.12 |
| i9 OpenMP 16 | 24.21 / 23.81 / 23.72 | 25.88 / 26.00 / 26.11 |
| TITAN RTX | 44.28 / 44.87 / 44.84 | 49.20 / 49.85 / 49.52 |
| GB10 serial | 241.26 / 239.89 / 239.12 | 296.18 / 295.01 / 294.30 |
| GB10 OpenMP 1 | 241.10 / 240.00 / 239.34 | 296.01 / 295.02 / 294.27 |
| GB10 OpenMP 10 | 33.22 / 33.57 / 33.55 | 40.53 / 41.01 / 40.54 |
| GB10 OpenMP 20 | 28.37 / 28.98 / 29.25 | 41.36 / 42.70 / 42.94 |
| GB10 CUDA | 37.10 / 36.82 / 36.69 | 42.48 / 41.92 / 41.70 |

On words, i9 serial beat compact in all five rounds; Ryzen/8 trailed it in all eleven.
On Ryzen/16 the duplicate put the slowdown at 0.9% rather than 1.9%. Treat the i9 team
differences as inconclusive: at eight workers the median absolute gap between duplicates
was 2.9% on words and 2.4% on letters, and at sixteen several rounds had large outliers.

## Compact lane map

[Matched run medians](compact.tsv), in µs per list, **first stripe / lean / compact**
(`54b8b32` / `6780d40` / `5c56e2d`, labelled `initial` / `baseline` / `final`).
We started with five rounds per configuration. On random letters, the median absolute
gap between `final` and `final-control` was 2.5% on Ryzen/16 and 2.1% on i9/8. We added
six rounds for all OpenMP worker counts on both x86 machines and kept all eleven.

| Target | 72 words | Random letters, same lengths |
| --- | ---: | ---: |
| Ryzen serial | 72.31 / 72.17 / 73.22 | 83.12 / 83.90 / 84.71 |
| Ryzen OpenMP 1 | 72.75 / 72.61 / 73.70 | 83.45 / 84.30 / 85.10 |
| Ryzen OpenMP 8 | 11.99 / 12.15 / 12.19 | 14.91 / 15.36 / 15.10 |
| Ryzen OpenMP 16 | 11.76 / 11.38 / 11.50 | 13.84 / 14.44 / 14.02 |
| RTX 2000E Ada | 43.39 / 43.82 / 43.93 | 61.18 / 61.87 / 62.01 |
| i9 serial | 178.00 / 176.48 / 177.90 | 205.11 / 205.90 / 206.29 |
| i9 OpenMP 1 | 176.02 / 174.23 / 174.51 | 204.63 / 203.61 / 204.47 |
| i9 OpenMP 8 | 32.97 / 33.26 / 33.73 | 43.35 / 43.32 / 43.58 |
| i9 OpenMP 16 | 24.50 / 23.85 / 23.99 | 25.87 / 25.81 / 25.95 |
| TITAN RTX | 44.18 / 43.95 / 44.77 | 48.87 / 48.69 / 49.51 |
| GB10 serial | 240.82 / 240.56 / 239.78 | 295.55 / 297.49 / 294.90 |
| GB10 OpenMP 1 | 241.59 / 240.74 / 239.75 | 296.55 / 296.67 / 294.62 |
| GB10 OpenMP 10 | 33.18 / 33.70 / 33.50 | 40.51 / 41.07 / 40.75 |
| GB10 OpenMP 20 | 28.48 / 29.06 / 28.96 | 41.28 / 42.24 / 42.18 |
| GB10 CUDA | 37.22 / 37.42 / 36.69 | 42.43 / 42.77 / 41.66 |

On both inputs, compact beat lean on the GB10 GPU and trailed it on TITAN in every
round, despite using fewer registers on both. On the 72 words, the two compact medians
fell on opposite sides of lean with 16 Ryzen workers and with 8 or 16 i9 workers.
Those differences are inconclusive. On random letters, compact beat lean in all eleven
rounds with both 8 and 16 Ryzen workers.

## Lean lane map

[Matched run medians](lean.tsv), in µs per list, **first stripe / lane map / lean lane map**
(`initial` / `baseline` / `final`). The two references are `54b8b32` and `d7393d7`.
Five rounds per configuration, except eleven for i9 OpenMP: the duplicate control
differed by 2.3% at eight workers in the first five. All eleven rounds count.

| Target | 72 words | Random letters, same lengths |
| --- | ---: | ---: |
| Ryzen serial | 72.68 / 72.39 / 72.41 | 83.37 / 83.83 / 84.14 |
| Ryzen OpenMP 1 | 72.80 / 73.59 / 72.53 | 83.55 / 84.92 / 84.28 |
| Ryzen OpenMP 8 | 11.99 / 13.36 / 12.14 | 14.87 / 15.70 / 15.46 |
| Ryzen OpenMP 16 | 11.19 / 12.42 / 11.30 | 13.77 / 14.00 / 14.21 |
| RTX 2000E Ada | 43.53 / 43.74 / 43.80 | 61.24 / 61.82 / 61.88 |
| i9 serial | 177.51 / 178.41 / 175.67 | 204.52 / 205.50 / 204.83 |
| i9 OpenMP 1 | 176.01 / 176.44 / 176.30 | 203.78 / 203.29 / 205.47 |
| i9 OpenMP 8 | 33.83 / 35.22 / 34.24 | 43.13 / 43.19 / 44.11 |
| i9 OpenMP 16 | 24.28 / 23.70 / 23.93 | 25.81 / 25.91 / 26.18 |
| TITAN RTX | 44.36 / 43.79 / 43.77 | 48.99 / 48.82 / 48.52 |
| GB10 serial | 241.22 / 241.57 / 240.72 | 295.94 / 297.25 / 296.58 |
| GB10 OpenMP 1 | 241.15 / 241.22 / 240.78 | 296.29 / 296.86 / 296.69 |
| GB10 OpenMP 10 | 33.31 / 33.60 / 33.66 | 40.61 / 41.18 / 41.33 |
| GB10 OpenMP 20 | 28.48 / 28.80 / 29.09 | 41.25 / 41.90 / 42.14 |
| GB10 CUDA | 37.12 / 37.54 / 37.28 | 42.40 / 42.91 / 42.74 |

The CPU now uses one height dispatch and one mask reader for short, full and paired scans.
For repeated characters, workers count complete chunks and handle any SIMD suffix separately.
On the 72 words this version recovered most of the eight-worker gap to the first stripe.
On random letters the largest loss against the lane map was 2.1% (i9, eight workers).

Each GPU thread holds a one-element SIMD vector, so lane construction and local score
reduction no longer need scalar versions. CUDA register counts stayed at 39 (Ada),
43 (TITAN) and 40 (GB10), with zero stack bytes on all three.

## Lane map

[Matched run medians](lane-map.tsv), in µs per list, **first stripe / shared sweep / lane map**
(`initial` / `baseline` / `final`). Same protocol as above, with six extra OpenMP rounds
on the i9 because the duplicate control varied. All eleven rounds count. No new Ryzen/Ada run.

| Target | 72 words | Random letters, same lengths |
| --- | ---: | ---: |
| i9 serial | 177.96 / 178.73 / 177.90 | 204.46 / 205.97 / 204.75 |
| i9 OpenMP 1 | 177.59 / 177.71 / 176.01 | 204.07 / 206.22 / 204.29 |
| i9 OpenMP 8 | 33.08 / 35.99 / 35.58 | 42.68 / 43.08 / 44.58 |
| i9 OpenMP 16 | 24.39 / 23.84 / 24.29 | 25.82 / 26.25 / 26.38 |
| TITAN RTX | 44.44 / 44.07 / 43.91 | 49.44 / 48.98 / 48.92 |
| GB10 serial | 241.54 / 241.70 / 241.44 | 296.43 / 297.55 / 297.30 |
| GB10 OpenMP 1 | 241.03 / 241.04 / 240.58 | 295.90 / 296.32 / 295.33 |
| GB10 OpenMP 10 | 33.23 / 33.57 / 33.44 | 40.69 / 41.10 / 41.02 |
| GB10 OpenMP 20 | 28.48 / 28.88 / 28.82 | 41.39 / 42.00 / 41.92 |
| GB10 CUDA | 37.20 / 37.33 / 37.33 | 42.42 / 42.61 / 42.69 |

On i9/8 the map still trails the first stripe by 7.6% on words. On i9/16 the same
map function timed at 24.29 and 23.87 µs, so the difference from 23.84 µs is inconclusive.
Both GPUs retained the sweep's register counts (43 on TITAN, 40 on GB10) and zero stack bytes.

## Reproduce the map comparisons

Use the backend settings above and run these commands from a checkout of `78f8ac7`.
For the compact comparison, check out `5c56e2d` and use `6780d40` as the baseline.
For the lean comparison, check out `6780d40` and use `d7393d7` as the baseline.
For the earlier comparison, check out `d7393d7` and use `6190cb4` as the baseline.

```sh
mkdir -p build
git show 5c56e2d:levenshtein.cpp > build/baseline.cpp
git show 54b8b32:levenshtein.cpp > build/initial.cpp
cmake -S . -B build/team -DLEV_BACKEND=omp -DCMAKE_BUILD_TYPE=Release \
    -Dlev_baseline=build/baseline.cpp -Dlev_initial=build/initial.cpp \
    '-DLEV_COMPARE=final;baseline;initial'
cmake --build build/team
```

## What is shared?

`Group<N>` splits a position into quotient and remainder. In a pipeline with N independent
owners, lane `s*N+i` works on owner `i` at stage `s`. Its text column is `tick − s*delay`;
its predecessor is N lanes away. For short patterns the same split locates a pack and
a lane, with a guarded bit interval inside the lane. Serial and OpenMP use the same tiles.

| Placement | What a lane owns | Carry between blocks |
| --- | --- | --- |
| Packed CPU | Several short patterns with guard bits | Reset at each independent pack |
| Full CPU column | One pattern for one text | Local, including the runtime-height fallback |
| Paired CPU | One pattern for one of two texts | Local; the second stream shifts the pattern window by one |
| Split CPU column | One of two stages | Across SIMD halves after two ticks |
| GPU panel | Up to 32 pattern bytes | Shuffle to the next lane after one tick; store at panel boundaries |

The CPU queue, packing and pruning remain in `packs`; the GPU pair mapping, panel buffers
and transfers remain in `warps`. Count nonblank, non-comment lines including braces, charging
private branches and helpers outside those namespaces to their respective targets too.

**Stripe scheduling** (SHA-256 `7269236374192bb1a4d07118208cc381d180a5b4eb316eed023a8cdfae824bb8`):

- CPU: lines 60–61, 63, 65, 100, 111, 118, 171–172, 196, 215, 232–233, 243, 245–248, 267–271, 276–279, 283–284, 294–295, 317–318, 329–333, 350–351, 356–733, 875, 882.
- GPU: lines 108–110, 117, 169, 184–185, 216, 222, 257, 266, 285, 299–304, 735–848, 868–869, 883.
- Of the rest, lines 67–354 are the shared algorithm; the remainder is common infrastructure.

Only four- and five-block scans use the three-byte step, so its dispatch table stops
at five. Compared with compact, the OpenMP object’s text size fell by 8.2% on Ryzen,
8.3% on i9 and 2.1% on GB10. CUDA register and static instruction counts did not change.

**Compact lane map** (SHA-256 `f0446b644283ad66d446223bce1eb43e634f9ce822103bb8cd8008915e80f642`):

- CPU: lines 60–61, 63, 65, 100, 111, 118, 171–172, 196, 215, 232–233, 243, 245–248, 267–271, 276–279, 283–284, 294–295, 317–318, 329–333, 350–351, 356–749, 891, 898.
- GPU: lines 108–110, 117, 169, 184–185, 216, 222, 257, 266, 285, 299–304, 751–864, 884–885, 899.
- Of the rest, lines 67–354 are the shared algorithm; the remainder is common infrastructure.

Compared with `6780d40`, `cuobjdump` reports fewer registers per thread: Ada 39→38,
TITAN 43→39 and GB10 40→37. Stack and local memory stayed at zero. Static instruction
counts rose by 2.2%, 3.7% and 0.1%, respectively; neither metric establishes a speedup.

**Lean lane map** (SHA-256 `af83fe15b5315b274e4ee7f8eccc1da0cf1572c7646e0f37a7752ac728f41294`):

- CPU: lines 53–54, 56, 101, 108, 163–164, 173, 209, 215, 221–222, 297–298, 307–314, 324–325, 336–340, 357–358, 363–790, 927, 944, 951.
- GPU: lines 25, 98–100, 107, 161, 227–232, 240, 247–248, 278, 792–914, 928, 937–938, 952.
- Of the rest, lines 60–361 are the shared algorithm; the remainder is common infrastructure.

**Lane map** (SHA-256 `8463c868ed4b55bcfbfbe0ab59c27903c7c094da98d5f6b1965233f707670c8e`):

- CPU: lines 39, 54–55, 57–58, 78–79, 103, 110, 152, 169–170, 179, 215, 221, 227–228, 271, 305–306, 315–323, 330–341, 344–349, 355–359, 378–858, 1000, 1017, 1024.
- GPU: lines 25, 100–102, 109, 153, 167, 233–238, 246, 253–254, 272, 286, 360, 860–987, 1001, 1010–1011, 1025.
- Of the rest, lines 62–376 are the shared algorithm; the remainder is common infrastructure.

**Shared sweep** (SHA-256 `721b6252dff077004afae1cf6bbe979f5d06a3a84560182109019def68711aad`):

- CPU: lines 41, 56–57, 59–60, 80–81, 104, 111, 151, 168–169, 178, 214, 220, 226–227, 257–262, 268–272, 291–800, 945, 962, 969.
- GPU: lines 27, 101–103, 110, 152, 166, 232–237, 245, 252–253, 273, 802–933, 946, 955–956, 970.
- Of the rest, lines 64–289 are the shared algorithm; the remainder is common infrastructure.

**Baseline** (`54b8b32`):

- CPU: lines 40, 55–56, 58–59, 79–80, 103, 110, 127–129, 156, 215–782, 949, 966, 973.
- GPU: lines 16, 26, 100–102, 109, 157, 203–208, 784–937, 950, 959–960, 974.
- Of the rest, lines 63–213 are the shared algorithm; the remainder is common infrastructure.

The first stripe shared its diagonal loop only between the split CPU scan and the GPU warp.
Private code fell from 631 to 574 to 571 to 503 to 477 to 455 lines. The original 620-line
solver had 526 private lines; the current version has fewer private lines but more code overall.
