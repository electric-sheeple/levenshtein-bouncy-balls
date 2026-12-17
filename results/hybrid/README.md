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
