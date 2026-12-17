# The two forms alone

The [original `levenshtein.cpp`](https://github.com/electric-sheeple/levenshtein-bouncy-balls/blob/f734c9c45f0a8e79ac87d361942d6bf30ef1427d/levenshtein.cpp) joins two placements of the algorithm in one file and selects one by the backend of the build.
It is a point of integration: 94 of its 620 lines of code serve both placements.
`experiments/forms/` holds each placement alone, as `levenshtein.cpp` has it. The two files are the starting points of further work.

- `experiments/forms/blocks_across_lanes.cpp` is a GPU program written with alpaka. It runs on a CPU, and it is slow there.
- `experiments/forms/patterns_across_lanes.cpp` is a CPU program written with alpaka. It does not run on a GPU.

| File | Placement | Lines of code |
| --- | --- | ---: |
| [`experiments/forms/blocks_across_lanes.cpp`](../experiments/forms/blocks_across_lanes.cpp) | The blocks of a pattern across the lanes of a warp. `levenshtein.cpp` uses it on a GPU. | 237 |
| [`experiments/forms/patterns_across_lanes.cpp`](../experiments/forms/patterns_across_lanes.cpp) | The patterns of a text across the lanes of a SIMD pack. `levenshtein.cpp` uses it on a CPU. | 450 |

Use the [experiment names](../experiments/README.md) to select either form for a race:

```bash
bench/build.sh cpu -DLEV_EXPERIMENT=blocks
bench/build.sh gpu -DLEV_EXPERIMENT=blocks
bench/build.sh cpu -DLEV_EXPERIMENT=patterns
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

## The question behind the experiments

The two placements use different concepts: one puts the blocks of a pattern across the lanes, the other the patterns of a text.
One program for both devices needs one algorithm that serves both, or one statement that expresses both placements.

The [current standalone source](../levenshtein.cpp) shares a stripe traversal but keeps two work schedules.
See the [matched comparison](../results/single-source/).

## Starting from the GPU form (A2)

The [first comparison](../results/route-a2/start.tsv) changes only the OpenMP
block schedule. The original assigns contiguous ranks; the first 36 ranks are
all the 750 × 750 pairs. Letting workers claim the next pair took the words
list from 1,838 to 275 µs on Ryzen and from 3,696 to 547 µs on the i9 (16
workers), and from 2,270 to 473 µs on ten X925s. Each CPU warp still had one lane.

- CPU: two sweeps in opposite orders, three run medians each, candidate and
  duplicate control. At 16 workers both versions used `OMP_WAIT_POLICY=passive`
  to avoid container throttling. On the mixed GB10, the static control varied
  between 2 and 3 ms.
- GPU: the executor ignores the OpenMP schedule. Four interleaved sweeps
  with other loop variants, two link orders, after a 1.25 s warm-up per input.
  The two entries differed by at most 1.1% on words.
- `LEV_ALPAKA_ONLY=1 bench/build.sh gpu -DLEV_EXPERIMENT=blocks`
  builds the GPU reference and its control without the other race entries.

### One diagonal wavefront on both devices

[A2](../experiments/route_a2.cpp) still puts consecutive blocks of **one pattern**
in the lanes. One GPU block runs exactly one warp. CPU workers claim up to 96 strided
jobs, reuse masks across pairs and keep the longer word as the pattern.
One worker and a team run the same code, with up to two independent scans per worker.

[Time per list](../results/route-a2/compare.tsv), µs. GPU cells show words / random
letters; CPU cells show words with OpenMP. Each number is the median of four rounds
of three run medians. The file also has duplicate controls, serial builds and smaller teams.
The 20-worker GB10 uses X925s first. No accepted run incurred CPU quota throttling.

| Machine | GPU original | GPU A2 | A2, 1 worker | Workers | Team A2 | Team A1 | Team B |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ryzen / Ada | 68.28 / 68.23 | 43.84 / 63.22 | 306.48 | 16 | 48.93 | 12.70 | 11.26 |
| i9 / TITAN | 64.19 / 64.15 | 45.04 / 49.62 | 640.78 | 16 | 81.15 | 28.65 | 25.11 |
| GB10 | 42.87 / 43.00 | 37.24 / 42.83 | 665.97 | 20 | 88.19 | 31.19 | 34.90 |

A2 beats the original GPU form on words; [A1 and B](multicore.md) are faster on every CPU team.
[Changing one choice at a time](../results/route-a2/choices.tsv) exposed a reversal:
loading whole vectors and delaying masks instead of looking up each lane took
360 → 307 µs on Ryzen and 890 → 648 on i9, but 661 → 706 on X925 (one worker).
A2 uses panel fit (eight blocks in one native vector) as a tuning heuristic. The CPU probes
use `delay` as their baseline; the GPU probes use an earlier one-warp build. Restoring
the general warp index calculation, still at one warp per block, took Ada from 43.7 to 57.1 µs.
Skipping the matrix for the 26 repeated-byte words helped all three GPUs.

Of 466 nonblank, noncomment lines, 247 are shared, 57 GPU-only, 159 common to
both CPU executors (including the probe switches) and 3 OpenMP-only. This is not a minimum.

Use `LEV_COMPARE_ROUTES=a2 bench/build.sh gpu` or `LEV_COMPARE_ROUTES=a2 bench/build.sh multicore`
(`a2-serial` for serial). Use the [CPU binding](multicore.md#reproduce) or the
[GPU command](reproduce.md); the GPU comparison adds a checked 1.25 s warm-up per input.

### Width or architecture?

[Mask and overlap probes](../results/route-a2/width.tsv), µs on words, one worker.
Each cell is **delayed masks / per-lane lookups**, with one scan unless noted.
Same four-round statistic as above; the duplicate differs by at most 1.3%.
The eight logical lanes stay fixed. Both x86 CPUs ran the **same binaries** for each
`v*` build. The widths are those of the packed 64-bit adds in the eight-block loop.

| Build | Ryzen | i9 | X925 |
| --- | ---: | ---: | ---: |
| 128-bit (`v4-128`, native on X925) | 686 / 637 | 1202 / 1143 | 706 / 649 |
| 256-bit (`v4-256-r16`) | 535 / 504 | 747 / 875 | — |
| 256-bit (`v4-256-r24`) | 483 / 506 | 707 / 883 | — |
| 256-bit (`v4-256-r32`) | 475 / 506 | 693 / 889 | — |
| Native, up to two scans | 307 / 356 | 643 / 886 | 642 / 625 |

Both x86 CPUs favor lookups at 128 bits, like X925. At 256 bits, changing only
Clang's register allocation limit (`-stress-regalloc`) flips Ryzen but not the i9.
The four-tick delay loop contains 88, 44 and 24 vector instructions addressing
the stack, respectively. These are static counts, not measured spills.
Neither width alone nor an ARM/x86 split explains the result.
Overlap is separate: on X925 two lookup scans beat one on a single core, but lose
96 to 92 µs on ten cores. Keep the same defaults for both CPU executors.

Use `LEV_COMPARE_ROUTES=a2-width LEV_A2_BUILD=v4-256-r16 bench/build.sh multicore`.
Use `a2-width-reverse` on even rounds to reverse the link order and candidate list.
`d` means delay, `g` per-lane lookup, `1/2` the scan limit; the control repeats `d1`.
The narrow `v4` builds restrict the library's SIMD packs but retain AVX-512 code generation.

## Route C: numeric tiles

[Route C](../experiments/route_c.cpp) builds on the idea of [tiled Wagner–Fischer](../experiments/runtime/levenshtein_tiled.cpp)
by [@psychocoderHPC](https://github.com/psychocoderHPC), not the Myers bit update.
It shares the tile traversal, not the score representation: CPU vectors hold byte
increments relative to a tile corner; GPU threads hold absolute 32-bit scores.
Of 355 nonblank, noncomment lines, 115 serve both, 120 the CPU and 120 the GPU
(counting the cell updates and GPU packing offsets with their respective backends).
One CPU worker and a team use the same code.

[Time in µs per list](../results/route-c/compare.tsv), words / random letters.
Route C was tuned on Freyja (Ryzen and Ada) and run unchanged on the other machines.

| Executor | runtime-tiled | Route C | A2 |
| --- | ---: | ---: | ---: |
| Ryzen 9 9950X3D, OpenMP 1 | 865 / 1,060 | 433 / 644 | 305 / 401 |
| Ryzen 9 9950X3D, OpenMP 16 | 447 / 584 | 53 / 65 | 47 / 56 |
| RTX 2000E Ada, CUDA | 48,335 / 49,349 | 144 / 171 | 45 / 64 |
| Core i9-10980XE, OpenMP 1 | 2,299 / 2,995 | 1,766 / 2,360 | 641 / 812 |
| Core i9-10980XE, OpenMP 16 | 1,430 / 1,854 | 179 / 215 | 81 / 93 |
| TITAN RTX, CUDA | 53,552 / 53,891 | 152 / 164 | 49 / 52 |
| GB10, OpenMP 1 (X925) | 3,077 / 3,813 | 1,098 / 1,504 | 643 / 818 |
| GB10, OpenMP 20 (X925 first) | 992 / 1,175 | 127 / 138 | 88 / 105 |
| GB10, CUDA | 31,861 / 32,061 | 130 / 139 | 39 / 45 |

Route C beats runtime-tiled but trails A2 on both inputs in every configuration.
On words, C takes 1.12× the time of A2 on 16 Ryzen cores, 2.21× on 16 i9 cores
and 1.44× on all 20 GB10 cores. The three GPU ratios range from 3.13× to 3.31×.

In the [Freyja tuning runs](../results/route-c/choices.tsv) on words, one pair per
CPU lane took 411 µs on 16 workers. Sharing a pair across lanes for large matrices
let more workers participate. Fixed-stride assignment took 62 µs versus 54 with
dynamic claims. On Ada, assigning a whole block to every pair took 444 µs versus
144 when a warp handles pairs whose shorter word fits in 256 bytes.

Use the [comparison build](../experiments/README.md) with
`LEV_COMPARE=route-c;final;multicore;route-a1;route-a2;runtime-tiled` (omit
`multicore;route-a1` for CUDA). Median of three run medians per round, then median
across rounds: three CPU (twelve on the 16-worker Ryzen), two CUDA and two per choice.
No accepted round incurred quota throttling. In the main comparison, the largest
differences between Route C and its duplicate were on the 16-worker Ryzen:
2.0% on words and 2.6% on letters.
