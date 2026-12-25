# E11: when does a second tick help?

**Exploratory timings only. E9 remains the default.** Two things can reverse
the [E10](../e10/) result: adding long–short pairs, and launching more
long–long pairs even with **no short words**. Compare `wide` (delay 1) with
`d2` (delay 2). Both use a 64-byte leading guard and 64-byte gaps, so changing
the delay no longer moves the words. The compiled kernels still differ.

## One extra block

Fix the same 72 random 750-byte words and vary only the number of blocks
launched from the start of the pair list. Each block is one warp computing
one pair. Stream µs per launch, **one tick → two ticks**:

| GPU | SMs | 4 × SM count | One more block | All 2,556 blocks |
| --- | ---: | ---: | ---: | ---: |
| RTX 2000E Ada | 22 | 88: 29.31 → **26.75** | 89: **34.69** → 36.22 | 492.79 → 508.99 |
| TITAN RTX | 72 | 288: 32.42 → **29.83** | 289: **40.21** → 41.88 | 199.42 → 205.83 |
| GB10 | 48 | 192: 25.79 → **23.74** | 193: 33.03 → 33.66 | 217.40 → 224.05 |

At exactly four blocks per streaming multiprocessor (SM) on average, two
ticks saved about 8%. One extra block reversed the winner in all three
rounds on both discrete GPUs. On GB10 the jump was clear, **not the winner**:
the identical one-tick control at 193 blocks took 33.72 µs.

This isn't a four-block residency limit. CUDA's occupancy API reported
14 / 10 / 14 possible resident blocks per SM for **either** kernel
(32 threads, zero dynamic shared memory). The grid ratio is not measured
occupancy. Nor is the crossover monotonic: on TITAN at 864 blocks two ticks
won 83.62 → 74.93 µs, then tied at 865. Keep the ratio as a tuning dimension,
not a dispatch rule. The measurements don't identify a hardware stall.

## Where the mixed-list loss comes from

The launch order is the long triangle, short strips, then the long × short
rectangle. Omit just the last blocks; keep the same uploads, indices and
kernel. On the standard input, 26 repeated-letter words let 416 of the 896
cross-pairs use `count_runs`. Clearing their uniform flags forces all 896
through the wave without changing a letter.

| Stream µs, wide → d2 | Ada | TITAN | GB10 |
| --- | ---: | ---: | ---: |
| Standard, omit cross-pairs | 29.76 → 28.61 | 31.10 → 28.90 | 24.25 → 21.95 |
| Standard, full | 34.64 → 37.06 | 32.07 → 31.08 | 24.89 → 23.60 |
| Standard, force waves | 39.10 → 43.90 | 33.27 → 32.42 | 26.55 → 25.65 |
| Mixed 96, omit cross-pairs | 74.69 → 75.90 | 33.04 → 33.89 | 33.46 → 34.23 |
| Mixed 96, full | 109.12 → 111.48 | 50.76 → 52.05 | 49.72 → 51.00 |

**Ada:** including the rectangle reversed the standard result. **TITAN:**
two ticks still won with fixed spacing, but switching just the gap from full
to active (`d2` → `e10`) cost 31.08 → 32.08 µs, erasing the gain. On
mixed 96 the loss was already present without the rectangle on every GPU.
Don't subtract grid times to price a phase: blocks can overlap.

For these single-panel waves, ticks per pair are
`shorter + delay × floor((longer − 1) / 32)`. Doubling the delay adds
23 ticks for 750 × 32 (55 → 78) **and** 750 × 750 (773 → 796). These
are work counts, not a latency model. At fixed 72 words, growing 32-byte
prefixes into 750-byte words gave these changes in stream time:

| Long words | Ada | TITAN | GB10 |
| --- | ---: | ---: | ---: |
| 2 | −5.7% | −6.6% | −6.7% |
| 16 | +14.2% | −3.1% | −0.9% |
| 36 | +8.4% | +8.9% | +6.9% |
| 72 | +3.3% | +3.2% | +3.6% |

## Data and replay

From this directory use `python3 load.py [new.sqlite]` or
`psql -X -d DB -f import.sql` (prefix views with `e11.` in PostgreSQL).

* `choices` joins [series](series.tsv), [plans](plans.tsv), [inputs](inputs.tsv),
  [systems](systems.tsv) and [devices](devices.tsv). The [calls](calls.tsv) include
  transfers and wait. Only full solves have call times. [Events](events.tsv)
  use 16 repeated launches per probe. Ignore diagnostic preparation times,
  which include sentinel fills or flag clearing. `NA` means unmeasured.
* `effects` compares plans within a list and mode. With no waves, `wide` →
  `d2` is a `compiler_quirk` control. All call, event and grid kernel bytes
  matched the corresponding E9/E10 [fingerprints](../e10/builds.tsv) for
  each system. The replay uses the integrated solver at `401d0d6` with
  the new layout applied on the host. For new runs set
  `-DLEV_GPU_PADDING=wide` and vary `-DLEV_GPU_DELAY=1` or `2`.
* `grid_summary` keeps two [grid](grid.tsv) sweeps separate: `grid` for
  the broad scan and `edge` for the extra-block tests. Report the median
  of three round medians (51 calls or 21 probes each). Trial order rotates;
  list order reverses. Each returned batch is checked against the C oracle.
  Omitted cross-pair slots must stay −1; grid prefixes must write exactly
  the requested number of correct scores. No cgroup throttling was recorded.

```sql
SELECT system, blocks, wide_us, control_us, d2_us
FROM grid_summary WHERE sweep = 'edge' AND blocks BETWEEN 4*sms AND 4*sms+1
ORDER BY system, blocks;
```

From the repo root, use a fresh directory per build. Repeat with `--events`
or `--grid 22` (Ada; use 72 for TITAN, 48 for GB10). For the grid build
also run the last command with `edge` instead of `cases`.

```sh
python3 results/single-source/e11/replay.py build/e11-src
CC=gcc-15 CXX=g++-15 cmake -S build/e11-src -B build/e11-bin -DCMAKE_BUILD_TYPE=Release \
  -DLEV_BACKEND=cuda -DCMAKE_CUDA_ARCHITECTURES=native \
  -DLEV_ALPAKA="$PWD/third_party/alpaka" -DLEV_REFERENCE="$PWD/third_party/languages/levenshtein/c"
cmake --build build/e11-bin -j4
(cd build/e11-src && ../e11-bin/bin/compare $(cat cases))
```
