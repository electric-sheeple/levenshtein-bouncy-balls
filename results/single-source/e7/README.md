# E7: when is pruning information worth collecting?

**Keep the [E6](../e6/) GPU algorithm. Remove one CPU exception** (`33b88ff`).
Paired CPU tiles previously clipped their work but never tightened their cost
cap. They can use the same diagonal probe as narrow tiles: both texts and
all partners have equal length, and the least gain bounds every active lane.
No extra storage or tuning parameter.

## Standard list first

Median µs per checked call, 72 words, 2,556 pairs. Four [CPU rounds](unified.tsv)
in alternating library layouts (ABBA); the team column uses eight [fresh
repeats](teams.tsv) in ABBA/BAAB order. Smaller is better.

| CPU | E6 → E7, one worker | E6 → E7, team | GPU: E6 µs |
| --- | ---: | ---: | ---: |
| Ryzen 9950X3D | 74.14 → 73.39 | 11.74 → 11.62 on 16 | Ada: 40.90 |
| i9-10980XE | 179.37 → 177.73 | 23.77 → 23.32 on 16 | TITAN RTX: 42.06 |
| GB10 | 241.60 → 241.82 | 29.09 → 29.02 on 20 | GB10: 33.78 |

Both x86 serial builds improved in **all four rounds**, including the
same lengths with random letters. The Ryzen team result changed
sign (11.55 → 11.65 µs initially), so call it a tie. GB10 team runs
sometimes stalled near 3 ms, even the duplicate control.
[Identical code](unified-builds.tsv): E6 and E7 have the same CUDA instruction
bytes on all three GPUs and the same primary CPU `.text` on GB10. GPU times
are the measured E6 baseline, not a second timing of identical kernels.

* [CPU work](work.tsv): 32 standard pairs take the paired x86 path. Inspecting
  571 instead of 472 block boundaries tightened the cap 26 times, cutting
  active block × byte work **26,016 → 25,080** (−3.6% on that path). The
  84 narrow GB10 pairs already benefited: 80,230 fixed → 75,096 adaptive.
  Padding can prevent a partially filled tile from tightening the cap.
  Counts use forced logical widths, not hardware counters. In this table
  `adaptive` is E6 (narrow only), `unified` is E7.
* [Same-code control](policy.tsv): select no clipping, fixed cap or adaptive
  cap before entering one shared CPU function. Adaptive vs fixed on the
  standard list, one worker: −0.46%, −0.93%, −3.70% respectively. [Caching
  every block's gain on exit](cpu.tsv) instead of reading only what is needed
  slowed GB10 by 15%. [Other rounding choices](dual.tsv) gave no clear win.

## Ordinary words

`short`: 256 distinct tokens sampled from project prose, 3–15 bytes; all
32,640 pairs use packed CPU rows. `mixed`: 96 independent lowercase strings,
11–160 bytes; 2,607 packed and 1,953 ordinary column pairs. The harness also
replaces each list with independent letters of identical lengths. **Neither
list enters pruning** on CPU or GPU. The three policies in one serial body
differed by less than 0.1% from fixed on both lists.

[Link order matters](layout.tsv). On the i9, E5 and E6 had identical primary
serial `.text`. Swapping just their libraries changed E5 vs E6 on `short`
from −7.66% to +9.85%, +10.07%, then −7.64% when restored. Do not credit
pruning for apparent short-list speedups. Separately compiled E7 was
0.6% slower on i9 `mixed` (0.8% with replacement letters).

## GPU: the extra read was cheaper

The standard list tops out at 750 bytes. Only patterns over 1,024 use a seam.
On 45 tall random-letter pairs, folding the gain into the seam writer and
its existing reduction (`joint`, `88324ed`) removed the reread, two barriers
and a reduction, but added work to the inner loop: **+29%, +33%, +32%**
vs E6. Sampling the first panel's vertical and queued horizontal differences
once (`once`, `572a22d`) then using later endpoints cost +0.5%, +3.4%, −1.5%.
Neither beat E6 consistently on the standard list. E5's static cap is still
3–6% faster on the tall letters, but slower on the standard list.

[GPU screening](screen.tsv) · [snapshots](shots.tsv) · [matched comparison](summary.tsv)
· [rounds](timings.tsv) · [order controls](probes.tsv) · [builds](builds.tsv).
Clang 22 native and NVCC/GCC 15. Each round is the median of three runs of
51 warmed calls checked pairwise against scalar Wagner–Fischer. The GPU
oracle also checked 178 pairs, 498 panels and 10,240 lane observations per
pilot. E7 passed 305 lists at logical widths 2/4/8 and CUDA, plus 68 odd
groups under ASan/UBSan.

## Replay

Run `python3 results/single-source/e7/replay.py build/e7-src`, then build
as in [E6](../e6/) with `-S build/e7-src` and `'-DLEV_COMPARE=e6;unified'`.
Use a fresh output directory with `--test policy` and `-DLEV_COMPARE=fixed`
for the single-body CPU control, or `--test gpu` and
`'-DLEV_COMPARE=e6;once;joint;e5'` for the GPU comparison (requires the
`experiment/e7-snapshot` and `experiment/e7-fused` commits). Pass the
original word list, `short.txt`, `mixed.txt`, `bands.txt` or `seams.txt` to
`bin/compare`. The latter two stress CPU clipping and GPU seams respectively.
