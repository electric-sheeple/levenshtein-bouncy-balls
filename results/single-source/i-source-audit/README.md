# I1 · Where does the solver actually share code?

Keep **one solver**. CPU and GPU share all 29 lines of carry/column
arithmetic, 76/79 lines of geometry and 164/214 of `Stripe`. Both run short
rows *and* staged sweeps. They differ much earlier: the CPU packs partners
and queues tiles; a warp decodes its work from a rank. Jobs, the two
schedulers, dispatch and CPU columns account for **286 of 480 private
lines** at df5f115. A common launch wrapper wouldn't eliminate those choices.

[Source counts by section](source.tsv), [line attribution](attribution.tsv):

| Revision | Shared algorithm | Setup | CPU | GPU | Hybrid | Total | Shared excluding setup |
|---|---:|---:|---:|---:|---:|---:|---:|
| [Walk](../i-edges/) 68b40fa | 452 | 98 | 274 | 168 | 3 | 995 | 50.39% |
| [Top-down](../i-edge-timings/) 9d76dc3 | 458 | 102 | 294 | 182 | 3 | 1,039 | 48.88% |
| [Pair gate](../../../levenshtein.cpp) df5f115 | 458 | 102 | 295 | 182 | 3 | 1,040 | 48.83% |

[F convention](../f/): count nonblank, non-comment solver lines including
braces and declarations. Count mixed lines once. Charge private branches
inside shared helpers; unlisted lines are shared algorithm. Shared means
used on both backends across supported paths, not in every invocation.
Setup includes the ABI and common driver. Exclude the separate hybrid
wrapper. Typed plans and top-down declarations cost lines even where
[the instructions did not change](../i-edge-timings/builds.tsv).

## Compile the jobs the scheduler can issue

A partial CPU rectangle has a zero byte budget: it takes one long text.
Only short rows can promote that to two. A circular group can issue a
paired staged-height half pack, but only from width 8. Use the same
condition when instantiating the worker. Width 4 still needs the two-stage
**single**-text path. In 1,918 [schedules](../i-ownership/ownership.cpp)
per width, the counts of single/paired half packs in the staging height
range were 4,033/0, 4,033/0 and 4,433/732 at widths 2, 4 and 8, unchanged
across the edit. Each width checked 651,386 unique stores and 68,257 omissions.

[GB10 Release checks](builds.tsv), **not timings**. Forcing logical CPU
width 4 reduced serial object `.text` from 215,252 to 134,436 bytes (−37.5%).
Forced 8, native serial, OpenMP and CUDA matched byte for byte, as did
alternate OpenMP and CUDA. These are not x86 builds or full binaries.

Two controls on 9d76dc3, not solver changes:

- `literal`: keep the typed defaults, strip just the two tuning adapters
  (10 CPU + 6 GPU lines). All three native fingerprints match. A delivery
  option after tuning, not evidence that any knob is useless.
- `view`: make `MatchRows::shifted` take a block and slot instead of a
  flattened offset. No private lines saved; CUDA matched, both CPU hashes
  changed. Keep the existing view.

## Replay

From the repository root run `bash results/single-source/i-ownership/verify.sh levenshtein.cpp`
and `bash results/single-source/i-edges/verify.sh`. For builds use the recorded
commit's solver in a scratch copy of the root project, alpaka 516a0d2, Release,
`LEV_BACKEND=serial|omp|cuda`, Clang 22 native or NVCC 13 SM121. Run `check`
on the standard list. Fingerprint the primary CPU object section or CUDA
instruction bytes [as in the scan driver](../../../bench/scan/run.py).
For `other` use CPU packs 1, bounded, prefix, trim off and GPU E8, delay 2,
active padding. For a width override replace the initializer of `cpu_width`
with that integer. To reproduce the two controls separately on 9d76dc3:

```sh
sed '204,213d;215d;234,238d;240d' levenshtein.cpp > literal.cpp
sed 's/table.shifted(block \* table.width)/table.shifted(block, 0)/
     s/shifted(Size offset) const { return {base + offset,/shifted(Length block, Index slot) const { return {at(block, slot),/
     s/layout.shifted(keep/layout.shifted(0, keep/' levenshtein.cpp > view.cpp
```
