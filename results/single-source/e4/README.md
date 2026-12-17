# E4: place a fragment once

E4 (`8c11ea3`) starts at [E123](../e-series/README.md). A fragment now carries its
first pattern row, worker's starting lane and pipeline drain. The sweep, panel edges
and score use that placement. The same position map finds a carry's predecessor and
the receiver holding the padding correction. A cut along either axis enumerates
CPU text sections or pattern panels; a segment supplies both the live and score masks.

**What still differs:** a SIMD pack drains its full physical panel but scores each
owner at its own length. A warp works on one owner and can stop at its last occupied
stage. CPU pruning and CUDA panel transport remain separate. No new hardware switch.

This removes independent indexing decisions, **not private lines**. Counting nonblank,
noncomment solver lines as in E123, shared algorithm 390 → 410, shared setup 89 → 89,
CPU 231 → 232, GPU 108 → 110, hybrid-only 3 → 3. Private total 342 → 345.
The separate hybrid wrapper is excluded.

## Exploratory time per 72-word list (µs, lower is better)

| Target | D4 | E23 | E123 | E123 again | E4 | E4 vs E123 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Ryzen 9950X3D / 1 | 73.47 | 73.45 | 73.60 | 73.57 | 73.47 | −0.18% |
| Ryzen / 16 | 11.79 | 11.51 | 11.59 | 11.43 | 11.68 | +0.78% |
| RTX 2000E Ada | 41.16 | 42.32 | 42.33 | 42.32 | 41.38 | −2.25% |
| i9-10980XE / 1 | 183.23 | 182.10 | 182.21 | 182.10 | 182.56 | +0.19% |
| i9 / 16 | 24.12 | 24.14 | 23.96 | 23.81 | 23.84 | −0.52% |
| TITAN RTX | 43.02 | 43.27 | 42.94 | 42.97 | 44.17 | +2.87% |
| GB10 / 1 X925 | 241.81 | 241.70 | 241.60 | 241.89 | 241.95 | +0.15% |
| GB10 / 20 (noisy) | 37.63 | 28.88 | 28.91 | 29.89 | 28.96 | — |
| GB10 GPU | 35.26 | 35.42 | 34.86 | 34.86 | 35.33 | +1.33% |

[Order checks and repeats](probes.tsv): all three GPU effects kept their sign in
four fresh runs with normal, reversed, reversed, normal E123/E4 boundary-check order
and an unchanged timing loop. Not so for TITAN's short-heavy `spill`: −8.4%, +15.5%,
+15.8%, −8.5%. Do not rank that result or the GB10 team above (millisecond stalls).
Five separate GB10 team rounds gave 28.59 µs for E123, 28.80 for E4 and 28.75 for D4.

Two single-round controls guided the implementation:

- On Ryzen a runtime origin for a single-stage sweep took 91.45 µs. Fixing just
  the lane gave 75.55; fixing the entire binding gave 73.79 (E123: 73.82).
- On GB10 moving the worker lookup outside the panel loop and reusing it for
  output took 35.44 µs at 48 registers/thread versus 39.86 at 40. Register count
  alone is not a speed ranking. The [final builds](builds.tsv) used no CUDA stack
  or local storage. Serial object `.text` shrank by 4,496 / 6,160 bytes on Ryzen / i9.

[Summary](summary.tsv) and [rounds](timings.tsv): Clang 22 native CPU, NVCC with
GCC 15 host, SM 89/75/121. Same checked comparison driver as E123; each standard
cell is the median of three rounds, each the median of three runs of 51 warmed
list calls. Same lengths with randomized letters and one-round stress lists
are included. No quiet-machine or hybrid timings.

All four solvers passed serial, OpenMP and CUDA comparisons on all three systems.
E4 matched E123's per-pair routes and scores on both standard inputs at 1/20 workers
on GB10. An independent scalar oracle checked 47,340 distances per implementation
(logical CPU widths 2/4/8 and CUDA), including 542 intermediate SIMD scores, 108
CUDA panel scores and 267,463 seam bytes. The three-way hybrid passed randomized,
queue, long-pattern and changing-list checks and CUDA memcheck.
