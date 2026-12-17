# D3: what does less device-specific code cost?

**Keep D2** (`f6e34ce`): 344 shared algorithm lines, 84 shared setup, 222 CPU-only and 106 GPU-only.
Of 28 CPU and 8 CUDA variants, none saved private lines for less than 2% extra time across
the tested inputs. At 5%, the largest saving was five CPU lines: building masks without
vector compares (`noCompare`) cost up to 4.7% on Ryzen serial. No CUDA cut came close.

## The trade-off depends on the input

These are the CPU choices that saved the most private lines at successive slowdown limits
on the **standard** list (72 words and same-length random letters). Each row is a measured
build, not a sum of individual effects. The last column adds a separate GB10 serial test:
nine 385-byte words over ABCD and nine 321-byte words over wxyz, plus their randomized control.

| Variant | What changes from D2 | Private lines saved | Worst standard slowdown | Where | Worst disjoint slowdown |
| --- | --- | ---: | ---: | --- | ---: |
| `noTest` | Skip the disjoint-alphabet test | 5 | 1.5% | GB10 serial, words | 64.0% |
| `narrow` | `noTest` + one byte per tick | 8 | 3.7% | GB10 serial, words | 57.8% |
| `masks` | `noTest` + no group cache or vector mask compares | 16 | 6.2% | GB10 serial, words | 74.0% |
| `plain` | `masks` + one byte per tick | 19 | 8.5% | GB10 serial, words | 67.3% |
| `shortQueue` | `plain` + no alternate queue reversal | 22 | 14.2% | i9/16, letters | 67.3% |
| `trimmedPlus` | `masks` + no pruning or reversal | 40 | 41.5% | GB10/20, words | 128.5% |
| `noFast` | `plain` + runtime-height columns without pruning | 51 | 66.9% | GB10 serial, words | 192.6% |

- When byte ranges do not overlap, the distance is the longer length. Losing this shortcut
  hurts every row above. Including the stress case, even a 10% budget buys only five lines.
- **Count both sides.** Dropping the CPU two-stage scan deletes seven lines but leaves 48
  shared lines GPU-only: **41 more private lines**. Dropping GPU short strips deletes twelve
  but moves 63 to CPU-only. One warp per pair also took 126% longer on GB10's short-heavy list.
- **Keep the GPU orientation rule.** When both words fit one panel, staging the longer one
  shortens the serial text loop. Always staging the shorter saves one line but costs up to
  211% on Ada. Dropping the full-group loop and its unrolling saves six for up to 89% on GB10.
- **Do not add costs.** On GB10/20, removing the group cache alone cost 23.7% on words,
  but removing the disjoint test too cost 0.7%. The cache is already inactive above two
  workers. This measures a change of code shape, not the value of cache hits.

## Reading the data

[Variants](variants.tsv) gives source hashes, line counts and maximum time changes per mode.
[Timings](timings.tsv) gives every round median in µs. Positive deltas mean **more time**:
100 × (median / matching `final` median − 1). Compare within a batch, list, target, worker
count and input. Standard maxima use serial and full teams (16/16/20), or CUDA; GB10/10 is
diagnostic. Stress maxima use the extra disjoint list for CPU or the 134-word spill list
for CUDA. Untested modes are marked `-`. Only the changed backend was timed.

Each round takes the median of three runs of 51 warmed, reference-checked list calls.
A/B/G ran four rounds, C five; we extended all full teams to nine, keeping the original rounds.
`final-control` repeats D2. Its aggregate differed by ≤0.5% on standard serial and CUDA, but
by up to 9.9% on i9/16 and 4.5% on Ryzen/16. Treat small team deltas as inconclusive.
`control_gap_pct` is the median absolute **per-round** difference relative to `final`.
Using the duplicate instead raises the worst standard cost of `masks` to 8.4% and `plain` to 9.9%.
We retried throttled standard rounds. The two-round synthetic checks are exploratory.

The separate `ref` batch compares D2 with D1 (`baseline`, `145013d`) and `initial` (`54b8b32`).
Across five rounds, D2's full teams were within 0.3% of D1 on words. The uneven-height
20-word list still cost 5.7% more on i9 serial (6.0% on letters). The earlier GPU spill
slowdown did not recur consistently: TITAN was within 0.4%, and GB10 changed sign between rounds.

## Replay

From a full checkout with the [pinned dependencies](../../../docs/reproduce.md#fetch-the-sources),
use Python 3.10+ and a new directory. [Replay](replay.py) applies the [edits](edits.txt)
to the pinned source, checks every SHA-256 and audits the nonblank, non-comment lines,
including braces. A helper used by only one backend counts against it even outside its namespace.

```bash
python3 results/single-source/frontier/replay.py build/d3
CC=clang-22 CXX=clang++-22 cmake -S build/d3 -B build/d3-c -DCMAKE_BUILD_TYPE=Release \
  -DLEV_BACKEND=serial -DLEV_COMPARE="$(cat build/d3/C.list)" \
  -DLEV_ALPAKA="$PWD/third_party/alpaka" -DLEV_REFERENCE="$PWD/third_party/languages/levenshtein/c"
cmake --build build/d3-c -j4
build/d3-c/bin/compare third_party/languages/levenshtein/levenshtein-words.txt
```

Use A, B or C for serial/OpenMP, G for CUDA, or `ref` for the older sources. Use a fresh
build directory for each [configuration](../../../experiments/README.md#one-implementation-or-a-comparison).
[Toolchains and affinity](../) match the earlier comparisons; GB10 serial used core 18,
CUDA core 14. Substitute `build/d3/{disjoint,bands,spill}.txt` individually for the synthetic lists.
