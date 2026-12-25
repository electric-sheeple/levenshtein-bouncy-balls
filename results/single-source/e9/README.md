# E9: which end of a pair owns the output row?

Historical E9 `f70ef51` vs [E8](../e8/cross-device.md) `606d3b5`.
**Retest both plans:** E9 is much faster on short lists, but the standard
72-word benchmark cost 2.0% more on GB10.

| CUDA, µs per checked list, E8 → E9 | RTX 2000E Ada | TITAN RTX | GB10 |
| --- | ---: | ---: | ---: |
| Standard 72 | 40.88 → 40.76 | 41.90 → 40.57 | 33.32 → 33.99 |
| Mixed 96 (11–160 bytes) | 116.68 → 114.27 | 62.90 → 59.32 | 58.30 → 56.50 |
| Random 256 (3–15 bytes) | 222.23 → 37.67 | 154.56 → 45.77 | 60.13 → 36.13 |
| Replace one word by 65 bytes | 234.68 → 39.10 | 152.49 → 47.70 | 61.86 → 37.10 |
| Random 2,048 | 9,494 → 1,716 | 78,069 → 6,701 | 1,358 → 877 |

The smaller **original** index fixes the row in the result triangle. Walk
short records in reverse input order so the pattern has that index, and
advance one text per lane so neighboring lanes keep writing neighboring
scores. Long words leave gaps. Stable-partition them to the front and sort
only that prefix for cooperative waves and seam storage. This can use host
scratch on mixed lists. No new device buffer or change to the caller's order.
CPU packs still pair adjacent equal-length texts.

## Why the choices belong together

The `order` study on the same 256 random words, with unrolling held fixed:

| Short order / lane policy | Ada | TITAN | GB10 |
| --- | ---: | ---: | ---: |
| Length / pair when equal (`e8`) | 220.61 | 154.37 | 51.31 |
| Reverse input / pair (`rev`) | 389.10 | 99.90 | 41.39 |
| Length / one (`solo`) | 243.77 | 154.76 | 54.51 |
| Reverse input / one (`allshort`) | 36.99 | 45.81 | 35.62 |

* On Ada **each change alone lost**, together they won nearly 6×.
  Independent two-text advances can pull lanes out of step. When lengths
  cycle 8–32 and never match 32 places apart (`w256`), reverse paired vs
  single took 43.54 vs 42.83 µs instead.
* One 65-byte word made `allshort` fall back to sorting the whole list.
  In the `prefix` comparison, sorting only long words recovered 245.49 →
  39.26 µs on Ada and 154.95 → 48.67 on TITAN. This is why E9 preserves
  the short order even in mixed lists.
* Unroll short rows and the predicated wave tail by four, but keep full
  groups of 32. GB10 kernel bytes fell from 193,536 (`allshort`) to 141,440
  (E9, same instructions as `drain4`), below E8's 154,752. That did **not**
  recover standard performance. Both independent stock processes and the
  sweep saw the loss. These are elapsed times, not memory transaction counts.

## Reading the measurements

* Filter [sweep](sweep.tsv) or [stock benchmark](standard.tsv) by
  `study=matched`, `control=0` for the table. Compare **within** a study,
  system and input; `control=1` repeats the same E8 function. The other
  studies test traversal (`order`), mixed sorting (`prefix`), unrolling
  (`clock`), partition and upload (`placement`), and larger full groups
  (`steady`, GB10 only). Missing combinations were not measured.
* Join by `system`, `input`, `variant` to [systems](systems.tsv),
  [inputs](inputs.tsv), [GPU choices](variants.tsv) and [builds](builds.tsv)
  (filter `backend=cuda`). Orders describe short records as visited by
  the standalone GPU path. `runs` counts uniform words; `equal_stride32`
  counts raw input length matches, **not** actual pairing after sorting.
  `n` repeats the E8 prose length profile with independent lowercase letters;
  `-letters` replaces contents without changing lengths.
* Each row has three run medians and their median in µs. `trials` is per run:
  51 through 256 words, then 21/9/5 at 512/1,024/2,048. Standard above uses
  the median of all six stock run medians (one process before and one after
  the sweep). Each timed call follows a warm-up; vary candidate order and
  reverse list order between sweep rounds. Include host setup, transfers,
  wait and output copy; exclude file I/O, checking and release. No recorded
  cgroup throttling in retained runs.
* Every call checked against scalar Wagner–Fischer. E9 passed the checker
  and 50 extra lists (175,088 scores) on all nine serial/OpenMP/CUDA
  builds and the extra lists on both GB10 hybrid splits. CPU primary
  `.text` hashes matched E8 on all six builds; CPUs were not re-timed.
  CUDA hashes cover kernel instruction bytes, not host code.

## Tuning the current solver

Use the [compile-time controls](../../../experiments/README.md#single-source-tuning)
to compare these policies from the current file, not just the old snapshots.
For the final campaign, cross order with pairing at fixed unroll, then vary
short and drain unrolling separately. Keep the standard list, `n256`, `w256`,
`edge64`, `one65` and `n2048` on all three GPUs: the preferred settings
depend on the mix of lengths and the amount of output.

The `gpu_settings` view maps 20 of the 33 historical variants onto CMake
overrides. For each column after `variant`, uppercase the name and pass
`-DNAME=value`. Probes requiring different partition, upload or outer-loop
code are excluded, not approximated. These are **settings to retest**,
not new measurements. On GB10 all seven named profiles reproduced the
archived kernel instruction hashes; that does not verify host-side costs.

## Import the measurements

The source of record is **plain TSV**. [Samples](samples.tsv) contains all
234,405 individual sweep timings, with trial and execution position.
[Series](series.tsv) maps each local ID to its study, system, input, variant
and control flag. The stock driver recorded run medians only. No database
file is required in the checkout.

```sh
cd results/single-source/e9
python3 load.py                       # verify keys, trials and all sweep medians
python3 load.py /path/to/new.sqlite   # optionally save the verified database
psql -X -d DB -f import.sql           # alternatively create the e9 schema in PostgreSQL
```

Both use [the same schema](schema.sql). For example, to see the interaction
between order and pairing (omit the `e9.` prefix on SQLite):

```sql
SELECT system, input, short_only_order, lane_pairing, median_us, speedup
FROM e9.choices
WHERE study = 'order' AND input IN ('n256', 'w256') AND control = 0
  AND variant IN ('e8', 'rev', 'solo', 'allshort')
ORDER BY system, input, median_us;
```

`calls` restores the full keys on each timing. `speedups` uses E8 in the
same measurement batch as the reference (speedup =
E8 time / candidate time). `choices` adds workload, configuration and build.

## Replay the matched pair

With the experimental commits and dependencies available, from the repo root:

```sh
lists=$(python3 results/single-source/e9/replay.py build/e9-src --sweep)
cmake -S build/e9-src -B build/e9-bin -DCMAKE_BUILD_TYPE=Release \
  -DLEV_BACKEND=cuda '-DLEV_COMPARE=e8;e9' -DCMAKE_CUDA_ARCHITECTURES=native \
  -DLEV_ALPAKA="$PWD/third_party/alpaka" \
  -DLEV_REFERENCE="$PWD/third_party/languages/levenshtein/c"
cmake --build build/e9-bin -j4
(cd build/e9-src && ../e9-bin/bin/compare $lists)
```

Use a fresh directory without `--sweep` and pass `standard.txt` instead of
the list names for the stock driver. See [replay.py](replay.py) and the
[checked sweep](sweep.inc).
