# D4: one list on both halves of GB10

Exploratory µs per checked call on DGX Spark, lower is better. The second input
replaces the 72 words with random letters of the same lengths.

| Backend | Words | Letters |
| --- | ---: | ---: |
| OpenMP, 10 performance cores | 33.42 | 40.80 |
| OpenMP, all 20 cores | 28.82 | 41.82 |
| CUDA alone | 31.63 | 33.47 |
| Same split, CUDA then 10 CPU workers | 38.19 | 41.31 |
| **CUDA alongside 10 CPU workers** | **23.42** | **23.89** |
| CUDA alongside 20 CPU workers | 24.06 | 24.30 |

The CPU counts the 1,521 pairs involving a uniform word and solves the 36 pairs
among the nine 750-byte nonuniform words. CUDA takes the other 999 pairs,
including long × short. This removes the longest serial text loops from the GPU.
The speedup needs overlap: waiting before the CPU work loses to either device alone.

**320 bytes is a heuristic.** Lowering it to 256 moves one more word into the CPU
group and takes 29.86 µs on 10 cores plus CUDA. On the uneven-length `bands` list
the default split lost to 10 CPU workers (110.35 vs 106.51 µs). On the short-heavy
`spill` list it won narrowly (27.74 vs 29.02 µs). The `disjoint` list leaves no GPU
pairs, so the dispatcher skips CUDA. These are single-round comparisons.

## Reading the [data](gb10.tsv)

Use the [hybrid build](../../experiments/README.md#one-list-on-openmp-and-cuda)
and the [D3 input generator](../single-source/frontier/replay.py) (`write_inputs`).
Each row contains three run medians of 51 warmed calls and their median.
The table takes the median across rounds: two for the standard list with OpenMP,
one for CUDA alone. `final-control` repeats `final`.

The hybrid driver interleaves entries in one process after GPU warmup. Its
20-worker `omp` control took 35.11 µs, so the table uses the faster, separately
built single-backend controls instead. In those builds `final` runs only the named
backend and `previous` uses the solver from `b7d9a13`. OpenMP uses the same
affinity as the hybrid: CPUs 5–9,15–19 for 10 workers; 15–19,5–9,10–14,0–4
in that order for 20. Standalone CUDA and serial use CPU 15 and 18 respectively.

## Three-way partition

The original split works best here on 72 words. With more long pairs, **move the
dense long triangle back to CUDA** and let the CPU pack short patterns instead.
On 288 words this change alone took the 20-core hybrid from 212.6 to 124.0 µs.
The standalone GPU took 196.8 µs and the standalone 20-core CPU took 372.9 µs.
Separating the CPU queues helped most when we reduced the number of tall words.

Exploratory µs per list, **words / same-length random letters**. Every column uses
CUDA. The first is the original split with all 20 cores. The other three give
CUDA identical work, varying CPU resources and scheduling only.

| List | Original, 20 | New, 10 X925 | New, 20 shared queue | New, 20 separate queues |
| --- | ---: | ---: | ---: | ---: |
| 72 | 24.7 / 24.6 | 26.0 / 25.6 | 24.9 / 25.2 | 25.4 / 25.6 |
| 144 | 55.3 / 60.3 | 44.6 / 51.1 | 43.7 / 52.8 | 43.9 / 49.8 |
| 216 | 131.4 / 132.8 | 82.9 / 100.9 | 77.5 / 92.7 | 77.1 / 90.1 |
| 288 | 212.6 / 213.8 | 141.4 / 175.1 | 124.0 / 151.8 | 122.3 / 151.1 |
| 288, more medium words | 140.4 / 208.9 | 116.6 / 137.8 | 94.4 / 122.4 | 82.6 / 118.0 |

The original **10-core** split took 23.9 / 24.4 µs on 72 words in this batch.
The [larger lists](inputs.py) concatenate distinct alphabet permutations of the
original, preserving lengths and uniform words. The medium variant truncates
27 of the 36 longest words from 750 to 250 bytes. The 216-word list was held
back from tuning.

- **Placement:** remove uniform words for CPU counting. If 2–9 remaining words
  exceed 320 bytes and at most 18 exceed 64, keep that tall triangle and up to
  eight shortest short rows on CPU. Otherwise keep just the shortest rows,
  at most 60% of the nonuniform words. Only words up to 64 bytes qualify as
  short. Each such row owns all earlier partners. CUDA takes the complement.
- **Scheduling:** the X925s take tall pairs and packed strips starting on a
  text longer than 64 bytes. The A725s take short texts and counts. The X925s
  can help drain the second queue, not vice versa. A separate trace on the
  72 words found all 20 cores active: 164 pairs on X925s, 1,725 on A725s
  (including 1,521 cheap counts), and 667 left for CUDA.

[Build and affinity](../../experiments/README.md#three-way-gb10-comparison) ·
[Run medians](three-way.tsv). Same timing method as above, two rounds per hybrid
configuration. `three-way-control` repeats `three-way`; at 10 workers the latter
falls back to `one-queue`. Separate single-backend checks ran once against
`previous` (`08e9739`). Treat small differences as inconclusive: even the
unchanged 20-core `final` on medium words varied from 136.1 to 144.6 µs.
