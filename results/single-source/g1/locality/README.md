# Does sorting hurt the computation or the output stores?

**Exploratory diagnostic, not a competing solver.** For 1,024 random short
words, keep the same sorted jobs, masks, slots, reads and distances. Change
only the destination IDs after packing. On ten GB10 cores this recovered
most of the loss; scattering just the writes induced a similar loss even
without sorting. On one core the effect was much smaller.

OpenMP, µs for the original list, process 1 / 2. Compare across columns,
**not** across independently compiled sort settings.

| Target | Sort | Caller order | Packing order | Shuffled destinations |
|---|---|---:|---:|---:|
| GB10 / 10 | on | 830 / 869 | 124 / 125 | 1014 / 1000 |
| GB10 / 10 | off | 120 / 121 | 119 / 120 | 986 / 988 |
| GB10 / 1 | on | 1015 / 1014 | 985 / 985 | 1018 / 1018 |
| Ryzen / 16 | on | 209 / 208* | 130 / 129* | 217 / 217* |
| Ryzen / 16 | off | 116 / 116 | 116 / 116 | 199 / 199 |
| i9 / 16 | on | 302* / 302* | 240* / 238* | 302* / 304* |
| i9 / 16 | off | 191 / 191* | 192 / 191* | 260 / 259* |

\* CPU quota hit during this process. Do not rank it.

One OpenMP binary per sort setting. Three layouts and their duplicates
call the **same function** with one extra common pass over the word IDs.
Packing order includes rotations; shuffled order uses a fixed permutation
independent of packing. Before timing, the driver captures the actual
permutation and independently reindexes the C oracle. Every pass checks
both the packing order and every returned score. Neither alternative
restores the requested triangle: restoration would have to be charged.
This isolates sensitivity to destination order, not a proof of cache-line
contention or any one microarchitectural mechanism.

Run `python3 check.py` here for all 132,192 timings summarized as medians
of three 51-trial medians, plus duplicate drift and throttle counts. To
replay, use a scratch checkout of be66e74 plus these files. Apply
`patch -p1 < results/single-source/g1/locality/probe.patch` at its root.
Generate the three G1 short inputs in `inputs/` as in [G1](../).
Build Release twice (Clang 22, native) with `-DLEV_COMPARE=final
-DLEV_BACKEND=omp -DLEV_RAW_TRIALS=ON -DLEV_CPU_SORT_SHORT=ON` in
`b-ON`, then with sorting OFF in `b-OFF`. Run, for example:

```sh
PYTHONPATH=bench/scan python3 results/single-source/g1/locality/probe.py GB10 18 15,16,17,18,19,5,6,7,8,9
```

## Which jobs write nearby addresses?

[Count](lines.tsv) 64-byte chunks containing scores from two or more
scheduler jobs. With sorting on, 1,024 words and packing-order stores,
**5.15–5.16%** of chunks cross a job boundary on GB10, versus **>99.99%**
in caller order. Across the x86 teams the same change is **1.13–1.16%**
versus **99.71–99.80%**. The ranges cover all eight alignments of the
first score, including partial end chunks. The two x86 machines have
identical ownership counts but different timings. Jobs aren't cores;
this is a property of the schedule, not a count of coherence transfers.

To reproduce, save the **unpatched** solver as `solver.cpp` beside the
two Makefile builds above. Copy `lines.inc` and `lines.sh` there and run
`OMP_NUM_THREADS=10 bash lines.sh GB10` (16 for the x86 teams).
It replays the host scheduler instead of launching workers, checks that
every slot has exactly one owner, and uses the original words only.
