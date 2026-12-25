# E10: separate wave timing from word spacing

**Exploratory GB10 only.** [E10](../../../levenshtein.cpp) uses the same
two-tick carry queue as the CPU's two-stage scan, and a smaller gap between
uploaded words where possible. It recovered the standard-list loss in this
screen, but lost 1.6% to E9 on the mixed list. **E9 remains the default.**

| µs per checked call, integrated profiles at `401d0d6` | E8 | E9 | E10 |
| --- | ---: | ---: | ---: |
| Standard 72, stock driver | 34.11 | 34.96 | 33.72 |
| Same lengths, replacement letters, stock | 35.92 | 36.59 | 35.90 |
| 16 long words from standard | 30.61 | 31.62 | 30.29 |
| 56 short words from standard | 19.81 | 18.35 | 16.82 |
| Mixed 96, 11–160 bytes | 58.43 | 56.61 | 57.54 |
| Random 256, 3–15 bytes | 56.48 | 35.98 | 33.74 |
| Replace one word by 65 bytes | 55.60 | 36.82 | 34.51 |

Stock: median of six run medians, three before and three after the sweep.
The duplicate E8 standard control took 34.13 µs. Other rows: `study=solver`
in [series](series.tsv). These independent lists are not additive phases.

## What moved?

* **Code generation, even on an unused path.** In `order`, E8 → E9 on standard
  cost 1.87 → 1.92 µs for host preparation and 24.12 → 24.63 µs per repeated
  kernel. With **only the nine 750-byte words**, changing just the compiled
  short-pair option (`e8` → `solo`) took 23.99 → 24.38 µs on device. No short
  row runs. The long loop still has 842 instructions per 32 ticks, but their
  opcode sequence changed. This does not isolate a particular hardware stall.
* **Actual pairing cost.** In `binding`, pass the decision at launch instead.
  `enabled` and `disabled` have identical kernel bytes. On the 16 long words
  both took 23.48 µs on device. On 256 short words, pairing cost 17.40 vs
  11.39 µs. Keep this as a diagnostic, not another solver.
* **Delay × padding.** In `delay`, with full padding, waiting two ticks instead
  of one between stages (`d2` vs `e9`) cut standard device time from 24.63
  to 23.36 µs. Each stage has longer to receive a carry but the wave needs
  more drain ticks. Three and four ticks took 24.76 and 26.43 µs. On 256
  short words no wave runs: reducing just the gap (`tight` vs `e9`) cut
  device time from 10.81 to 9.08 µs with identical kernel bytes. `t2` combines
  the two changes and matches the integrated E10 kernel.

## Data and replay

[Plans](plans.tsv) · [inputs](inputs.tsv) · [builds](builds.tsv) · [calls](calls.tsv) ·
[event probes](events.tsv) · [stock runs](standard.tsv). Use `series_id` to join
to the per-list medians. Compare within a study and input; `control=1` repeats
E8. Same [Spark toolchain](../e9/systems.tsv), CPU 14, no recorded cgroup
throttling. No quiet reservation. The [pending scans](../retest.tsv) still
need other devices and a final matched campaign.

Call times include transfers, wait and result copy. The separate probe times
host record construction through packing (before upload), then uses alpaka
events around 16 launches after one warm launch on the same queue. Report
stream time per launch, **not** single-call latency or a quantity to add to
preparation. Check every returned list against the C oracle, including each
batch's final output. Three rounds of 51 calls or 21 probes; change entry
order each trial and reverse list order between rounds. Kernel instruction
hashes matched between the two builds. Loop hashes cover space-separated
SASS opcode names in the unpredicated single-panel loop, not operands.

From this directory, `psql -X -d DB -f import.sql` creates schema `e10`.
Alternatively, `python3 load.py [new.sqlite]` verifies the TSVs and optionally
saves SQLite. Query `e10.choices` (`choices` in SQLite); `NA` means unmeasured.

From the repo root, replace `delay` with `order`, `binding` or `solver`.
Add `--events` for the diagnostic build (not `solver`). Use fresh directories.

```sh
python3 results/single-source/e10/replay.py build/e10-src --study delay
CC=gcc-15 CXX=g++-15 cmake -S build/e10-src -B build/e10-bin -DCMAKE_BUILD_TYPE=Release \
  -DLEV_BACKEND=cuda -DCMAKE_CUDA_ARCHITECTURES=native \
  -DLEV_ALPAKA="$PWD/third_party/alpaka" -DLEV_REFERENCE="$PWD/third_party/languages/levenshtein/c"
cmake --build build/e10-bin -j4
(cd build/e10-src && ../e10-bin/bin/compare standard standard-letters long16 long9 short56 mixed n256 one65)
```

For the stock driver use the [normal CUDA build](../../../experiments/README.md#single-source-tuning)
with `-DLEV_COMPARE='gpu-e8;gpu-e9;gpu-e10'` and pass the standard word list.
