# E8 across devices: which choices belong together?

All times are µs per checked list call, **including** setup, transfers and synchronization.
[The solver](../../../levenshtein.cpp) is unchanged (`606d3b5`). Only the CPU path
changed from E7 to E8. The GPU alternatives below are experiments, **not** E8 speedups.

| Decision | Also record | Where the choice changed |
| --- | --- | --- |
| Split texts between workers | Pattern order, team size, active jobs | At 256 short words, splitting alone helped both x86 teams but hurt GB10. Skipping the sort alone did the opposite. |
| Pack patterns into slots | Logical width, **slots per tile**, compiler vectorization | With width one and a single pattern per slot, 64 slots lost to serial on both x86 teams even at 2,048 words. Eight slots won well below 100. |
| Assign texts to warp lanes | Output triangle orientation, equal lengths at stride 32, pairing | Reverse input gives neighboring lanes neighboring scores **if they advance together**. On Ada, pairing reversed the benefit. |
| Stage scores or write directly | List size, traversal, pairing, target | At fixed reverse traversal without pairing, TITAN favored mapped writes at 256 words but bulk copy at 2,048. Ada and GB10 favored mapped writes at both sizes. |

## CPU: keep the packing, tune the tile separately

[Matched E7 → E8](x86-matched.tsv), one worker and 16 pinned physical cores.
Standard and mixed keep their original length ordering. The standard list
is **not** a demonstrated improvement: Ryzen team time rose about 1%;
the i9 serial difference was as large as the duplicate E7 control (175.71).

| CPU | Standard 72, one | Standard 72, team | 256 prose, one | 256 prose, team | 256 replacement letters, team |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ryzen 9950X3D | 73.82 → 73.75 | 11.40 → 11.53 | 67.96 → 66.17 | 33.66 → 12.89 | 33.54 → 12.64 |
| i9-10980XE | 172.36 → 175.35 | 23.38 → 23.23 | 135.08 → 132.99 | 83.20 → 30.08 | 83.40 → 30.58 |

[One CPU binary with runtime switches](x86-controls.tsv), `n256` (independent
letters, prose lengths). Each column changes only the named choices from
the first column. The last also removes patterns below the diagonal.

| Team | Sorted, old jobs | Skip sort | Split | Split + skip sort | Both + trim |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ryzen 16 | 34.02 | 41.84 | 28.80 | 13.30 | 12.96 |
| i9 16 | 90.54 | 101.95 | 40.96 | 27.05 | 27.11 |
| [GB10 10](controls.tsv) | 42.22 | 20.26 | 55.81 | 15.50 | 14.26 |

[Five shuffled samples per size](slots.tsv). First sampled list size where
the team beat **one E8 worker on all five lists** in the focused sweep:

| Team ceiling | E8 | Width one, one pattern, 8 slots | Same, Clang loop + SLP vectorizers off | Packed E8 → packed 8 slots at 256 (µs) |
| --- | ---: | ---: | ---: | ---: |
| Ryzen 16 | 56 | 72 | 80 | 12.81 → 14.80 |
| i9 16 | 48 | 48 | 48 | 25.93 → 19.21 |
| GB10 10 | 40 | 72 | 72 | 13.78 → 13.94 |

These are **not thresholds**. A separate [wide sweep](x86-crossover.tsv)
put packed E8 at 48 on Ryzen and 56 on i9. At 2,048 words, [width one,
one pattern, 64 slots](x86-scaling.tsv) took 13,475 / 30,917 µs on Ryzen / i9.
Using eight slots took 1,214 / 1,975, versus 3,446 / 8,221 for packed serial
and 396 / 742 for packed E8 teams. Capacity changes both the specialized
scan and the number of strips. Width also affects pairing: `short_row`
allows a second text only at ≤2 vector widths of slots, so the width-one
controls here never pair. These are not measurements of SIMD instructions
alone or evidence of a particular register or cache limit.

## GPU: what looks like a scheduling win can be a pairing effect

Each warp broadcasts one short pattern. Its lanes process earlier texts.
The **smaller input ID** selects the output row. Reverse input order makes
that ID the fixed pattern's, so the lanes initially write along one row.
The [rank-only control](gpu-order.tsv) held length-sorted traversal fixed and
changed only output IDs (permuted oracle, **not** a usable result order).
On Ada `n256`, ascending → descending rank took 133.78 → 40.42 µs mapped,
but 51.39 → 51.31 with device storage and one bulk copy.

[All the following return original-order scores](gpu-stream.tsv).
`paired` lets a lane take two equal-length texts 32 positions apart;
`solo` disables that shortcut. A [32-text cap](gpu-grain.tsv) both creates
more warps and **makes pairing impossible**. Compare it to solo to separate
the two effects. Columns other than E8 use one runtime-switchable kernel per GPU.

| GPU / random list | E8 | Reverse mapped, paired | Reverse mapped, solo | Reverse mapped, cap 32 | Reverse bulk, solo |
| --- | ---: | ---: | ---: | ---: | ---: |
| RTX 2000E Ada / 256 | 219.16 | 388.16 | 36.87 | 36.76 | 49.57 |
| TITAN RTX / 256 | 155.54 | 96.87 | 44.37 | 44.52 | 59.92 |
| GB10 / 256 | 54.72 | 42.14 | 35.95 | 30.82 | 45.18 |
| Ada / 2,048 | 9,790 | 23,731 | 1,733 | 1,717 | 2,024 |
| TITAN / 2,048 | 76,808 | 19,451 | 6,624 | 8,482 | 4,100 |
| GB10 / 2,048 | 1,413 | 1,104 | 885 | 920 | 1,154 |

On Ada the 256-word gain from splitting nearly disappears once pairing is
off; GB10 still benefits. In the [logical lane trace](gpu-shapes.tsv),
791 of 1,144 reverse-order iterations on `n256` mix single and double
advances. Same pair count, but lengths cycling 8–32 (`w256`) never match
at stride 32. Ada reverse mapped paired/solo then took 42.80/42.76 µs.
The trace is a model of `short_row`, not a hardware transaction counter.
On **standard 72**, writing directly beat bulk copy on all three GPUs.
E7 and E8 [kernel bytes](gpu-builds.tsv) matched on each.

## Measurement and replay

* [Clang 22 native](x86-builds.tsv), OpenMP, NVCC 13.5 (Ada) or 13.0
  (TITAN, GB10) with GCC 15. Matched CPU: four ABBA rounds plus BAAB/ABBA
  on standard teams, three medians of 51 warmed calls per round. Same
  [inputs and controls](README.md) as before. GPU: three rounds of 51/21/9/5
  warmed calls through 256/512/1,024/2,048 words. Every output checked
  against scalar Wagner–Fischer. `NA` means the all-short probe doesn't apply.
* The x86 hosts were reserved, GB10 exploratory. No CPU quota hits in retained
  matched, GPU or focused five-sample runs. Some longer 16-worker screens
  [hit container limits](quota.tsv) even after retries (host0 Ryzen, host1 i9).
  Treat large-list CPU numbers as approximate. In `slots.tsv`, `r` lists are
  focused runs (21 passes), `n` lists use nine passes; serial references come
  from the original width sweep. `both8` disables concatenation and uses width
  one with eight slots; `novec8` also turns off the two Clang vectorizers.
* [CPU replay](README.md#replay): add e.g. `both8;novec8;packed8` to the comparison.
  For GPU, use `python3 -B results/single-source/e8/replay.py build/e8-stream --gpu stream`
  (or `grain`), build it as CUDA with
  `-DLEV_COMPARE='e7;e8;probe'`, and run `bin/compare --measure n256.txt w256.txt n2048.txt`
  from the generated source directory using the binary in the build tree.
  `python3 results/single-source/e8/strips.py build/e8-stream` regenerates the lane trace.
