# Cut at the diagonal once

For ordered short patterns, text *i* owns only patterns strictly after it.
Previously every packed score tested that inequality. Now `Strip::after`
returns a suffix. Use it both to trim a job's masks (optional) and to score
each text (always). The new zero-based index is **not** a bit address: a
pattern keeps its slot and offset, even if the cut splits a slot. Two texts
sharing a sweep can start scoring at different patterns.

**Exploratory**, stock Release builds. Serial µs per list, original bytes,
median over four distinct linked addresses:

| CPU | Standard 72, readable → cut | Short 256, readable → skip → cut | Time saved vs readable, short |
|---|---:|---:|---:|
| Ryzen 9950X3D | 73.31 → 73.27 | 66.47 → 59.58 → 56.46 | 15.1% |
| i9-10980XE | 175.72 → 174.81 | 142.68 → 131.53 → 120.36 | 15.6% |
| GB10 X925 | 241.79 → 241.54 | 68.75 → 66.97 → 61.68 | 10.3% |

- `base` 7503daf → `readable` 21294b0: [direct circular rows and job budgets](../i-ownership/).
- `simple` 57e82dc: a CPU tile extends a strip. Mask builders and scans take
  sized spans, windows or singleton arrays. A fragment cuts either axis.
  Broadcast needs no guard rows. This step alone gave **136–182 µs** on i9 short.
- `skip` 8a2ffb0: start the loop at the first live index. Also restore the
  inlined fill on a runtime cache miss, sharing the fixed-shape entry.
- `cut` a2c4020: pass the suffix instead of an index. Same pairs and same
  arithmetic as skip. **Placement still matters**: i9 short took 120–137 µs
  vs 128–137 for skip. The median gain isn't a guarantee at every address.

OpenMP short medians (readable → cut): Ryzen 12.71 → 12.11, i9 24.65 → 24.25,
GB10 14.22 → 14.78. No universal team gain. i9 standard and mixed teams had
too few clean processes. On all three GPUs, simple/skip/cut emitted identical
device instructions per target. Standard CUDA medians stayed within 0.6% of
readable. No alignment flags, tuning defaults or holdout inputs changed.

**Readability, not more sharing.** [F counting](../f/), [attribution](attribution.tsv):
989 → 988 lines from readable. The packs namespace shrank from 228 to 220
but the circular window range and the new cut are CPU-only. Charge those
branches even inside shared helpers: 444 shared algorithm + 98 setup, 276
CPU, 167 GPU, 3 hybrid. Shared including setup fell from 55.51% to 54.86%.

## Recheck

[Serial builds](serial/builds.tsv) and [runs](serial/timings.tsv) use the
[placement protocol](../i-placement/) on standard and train-short256-1.
[Team/device builds](builds.tsv) record CPU object .text or device instructions;
only [OpenMP and CUDA](timings.tsv) used the multi-entry executable, in
base/control/readable/simple/cut/skip order with the stock rotation. Same
affinities, 16/16/10 workers; CUDA launch CPUs 0/0/14. Also train-mixed72-1.
Three invocations, three medians of 51 checked warm calls per transform.
Exclude whole throttled invocations; leave times blank below two clean ones.
See [serial](serial/summary.tsv) and [team/device](summary.tsv) summaries.

```sh
p=results/single-source/i-simplify
python3 "$p/summarize.py" | diff -u "$p/summary.tsv" -
python3 "$p/../i-placement/report.py" "$p/serial" | diff -u "$p/serial/summary.tsv" -
bash "$p/../i-ownership/verify.sh" levenshtein.cpp
bash "$p/../i-placement/replay.sh" simplify GB10 18  # or freyja 0 / i9 0
```
