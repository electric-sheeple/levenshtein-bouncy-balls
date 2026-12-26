# Did sharing the sweep cost speed?

Keep the [top-down solver](https://github.com/electric-sheeple/levenshtein-bouncy-balls/blob/9d76dc3/levenshtein.cpp).
Its primary CPU object code and CUDA instructions [match](builds.tsv) the
pre-reorder version on **all nine** host/backend combinations. Against the
earlier diagonal cut, paired median changes on the standard list range from
−0.84% to +0.76%. No tuning changes or holdouts.

Standard 72, original words, warm µs per list, **cut → top**:

| System | Serial | OpenMP | CUDA |
|---|---:|---:|---:|
| Ryzen 9950X3D / RTX 2000E Ada | 72.96 → 72.96 | 10.93 → 11.17 (16) | 40.73 → 40.90 |
| i9-10980XE / TITAN RTX | 174.84 → 174.99 | 23.74 → 23.57 (16) | 40.74 → 40.87 |
| GB10 / X925 | 241.38 → 241.10 | 33.34 → 33.41 (10) | 34.32 → 34.51 |

Serial uses the [median across four link placements](serial/summary.tsv).
On 256 short words that gives 56.38 → 56.27, 120.51 → 120.35 and
61.79 → 61.99 µs respectively. OpenMP and CUDA columns are [main comparison
medians](summary.tsv). Paired percentages use within-process ratios in that
comparison, **not** ratios of the table cells.

## A false win on i9

On short words OpenMP appeared 8% faster after the reorder. We swapped
library positions without recompiling or changing trial order. The same
[linked scan bytes at each address](slots.tsv) changed owners:

| Scan offset | Original | Swapped |
|---|---:|---:|
| 0x78870 | walk 26.18 | top 26.29 |
| 0xa6e10 | top 24.02 | walk 24.06 |

The time followed the placement. In serial, score vs cut went from
140.87 vs 121.82 to 124.17 vs 138.84 µs. A duplicate call to the *same*
function cannot detect this. Check more than one layout before ranking.

## Crossing a panel

No standard word exceeds the 1,024-byte warp panel. [Twelve random
words](panels.py) force all 66 pairs across a seam, six across two.
On this small grid the paired CUDA changes were Ada **+2.46%**, TITAN
**+0.30%**, GB10 **−1.30%**. Randomizing letters again gave +2.55%, +0.32%
and −1.32%. Even Ada's lower register count (64 → 56) didn't predict this.
This is a stress case, not a throughput estimate.

## Recheck

- Stock Release builds: cut a2c4020, shared scores 9294493, shared corridor
  68b40fa, top 9d76dc3. Clang 22.1.2/22.1.8/22.1.8; NVCC 13.5.79/13.0.88/13.0.48.
- [51 checked trials](samples.tsv) per [run id](timings.tsv); each timed
  call follows a checked warm-up. Three runs per transform, three processes
  (nine for non-panel OpenMP). The separate i9 compare/reverse check alternates
  the two binaries over six rounds. OpenMP isolates each entry in a child.
  Drop whole throttled invocations; require two clean ones. Take medians
  across calls, runs, then processes. Positive changes mean more time.
- The [serial placement check](serial/timings.tsv) records 51-call medians
  only. Same object at four addresses, shuffled in three blocks, both transforms.

```sh
p=results/single-source/i-edge-timings
python3 "$p/summarize.py" | diff -u "$p/summary.tsv" -
python3 "$p/../i-placement/report.py" "$p/serial" | diff -u "$p/serial/summary.tsv" -
bash "$p/replay.sh" GB10  # or freyja / i9; see script for CPU sets
```
