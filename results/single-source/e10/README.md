# E10: separate wave timing from word spacing

**Keep E9 as the default.** [E10](../../../levenshtein.cpp) uses the CPU
scan's two-tick carry queue on the GPU and reduces the gap between uploaded
words. It wins on short-only and long-only lists on all three GPUs, but loses
on the mixed 96. On the standard list it wins only on GB10 (exploratory).

| µs per checked call, E8 / E9 / E10 | RTX 2000E Ada | TITAN RTX | GB10 |
| --- | ---: | ---: | ---: |
| Standard 72, stock driver | 40.84 / 40.88 / 43.62 | 41.83 / 40.42 / 40.93 | 34.11 / 34.96 / 33.72 |
| Same lengths, new letters, stock | 46.17 / 45.54 / 50.37 | 43.47 / 42.04 / 42.46 | 35.92 / 36.59 / 35.90 |
| 16 long words from standard | 33.45 / 33.89 / 32.88 | 36.50 / 36.94 / 34.81 | 30.61 / 31.62 / 30.29 |
| 56 short words from standard | 21.21 / 15.62 / 14.51 | 19.21 / 18.83 / 17.07 | 19.81 / 18.35 / 16.82 |
| Mixed 96, 11–160 bytes | 116.93 / 114.29 / 116.22 | 63.17 / 59.20 / 59.96 | 58.43 / 56.61 / 57.54 |
| Random 256, 3–15 bytes | 221.23 / 37.81 / 36.58 | 155.14 / 46.02 / 44.11 | 56.48 / 35.98 / 33.74 |
| Replace one word by 65 bytes | 234.60 / 38.88 / 37.79 | 153.85 / 48.10 / 46.23 | 55.60 / 36.82 / 34.51 |

Integrated profiles at `401d0d6`. Stock: median of six run medians, three
before and three after the sweep. Duplicate E8 standard controls: 40.84 /
41.73 / 34.13 µs. Other rows: `study=solver` in [series](series.tsv).
These are independent lists, not additive phases.

## Delay and padding do different jobs

* **Delay** gives a stage longer to receive a carry but adds drain ticks.
  With full gaps (`delay` study, `e9` → `d2`), two ticks instead of one
  cut stream time on the nine 750-byte words by about 8% everywhere.
  On standard the same change took **34.56 → 36.86** µs on Ada,
  **31.70 → 30.95** on TITAN and **24.63 → 23.36** on GB10.
  Three and four ticks lost to two on standard on every GPU.
* **Padding** changes the upload and text addresses, not kernel instructions.
  On 256 short words no wave runs. Reducing the gap alone (`e9` → `tight`)
  cut call time from 37.76 → 36.51, 46.27 → 44.34 and 36.40 → 33.34 µs.
  On standard it cost TITAN 40.87 → 42.28 µs. Test both knobs independently;
  `t2` combines the changes and matches the integrated E10 kernel.

## Compiler quirk or algorithmic cost?

[Contrasts](contrasts.tsv) classify a **change on a specific input**, not
the knob itself. These are stream µs per launch, pairing on → off:

| Study, list, plans | Class | Ada | TITAN | GB10 |
| --- | --- | ---: | ---: | ---: |
| `binding`, long16, `pair` → `prefix` | `compiler_quirk` | 28.86 → 28.80 | 30.71 → 30.24 | 23.22 → 23.61 |
| `binding`, long16, `enabled` → `disabled` | `inactive_control` | 28.93 → 28.86 | 30.68 → 30.64 | 23.48 → 23.48 |
| `binding`, n256, `enabled` → `disabled` | `algorithm` | 376.83 → 24.58 | 77.03 → 24.86 | 17.40 → 11.39 |

No short row runs on long16. The first row tests **sensitivity to compiling
an unused path**, not a compiler defect or a proven cause of a timing delta.
In the next two rows a launch argument toggles pairing with identical kernel
bytes. On n256 the short path runs: the penalty survives without recompiling.
Changing both code and active work is tagged `mixed`; changing only word
spacing is `layout`. Launch binding is a diagnostic, not another solver.

**Compile-only control.** The `order` study's `e8` → `solo` and `clock` →
`single` pairs switch only static pairing. Within each target the four steady
long-loop PTX bodies match after renaming registers, labels and the generated
shared-array ID. The [assembler results](assembly.tsv) separate three facts:

* On Ada and TITAN, switching pairing left each pair's steady loop byte-identical
  but moved it. On TITAN `clock` → `single` moved it from byte 33,328 to
  24,288 and long9 took 31.23 → 30.37 µs. Neither alignment nor the other
  code changes have been isolated as the cause.
* On GB10, switching pairing changed the loop bytes in both pairs, even
  with 842 instructions per loop at the native toolchain version.
* Reassembling each **same PTX file for the same SM** with ptxas 13.5.79
  instead of 13.0.88 (TITAN) or 13.0.48 (GB10) preserved all four TITAN
  loop bodies but changed all four GB10 bodies. GB10 E8 went from 48 to
  54 registers per thread. No timings are attributed to the alternate builds.

## Data and replay

[Systems](systems.tsv) · [plans](plans.tsv) · [inputs](inputs.tsv) · [builds](builds.tsv) ·
[calls](calls.tsv) · [event probes](events.tsv) · [stock runs](standard.tsv).
Join on `series_id`; compare within a system, study and input. `control=1`
repeats E8. Ada and TITAN were reserved; GB10 was not. No recorded cgroup
throttling during these sweeps. See [pending scans](../retest.tsv).

Call times include transfers, wait and result copy. The separate probe times
host record construction through packing (before upload), then uses alpaka
events around 16 launches after one warm launch on the same queue. Report
stream time per launch, **not** single-call latency or a quantity to add to
preparation. Check every returned list against the C oracle, including each
batch's final output. Three rounds of 51 calls or 21 probes; change entry
order each trial and reverse list order between rounds. Kernel instruction
hashes matched between the two builds. The steady loop is the 32-tick body
with 64 upward shuffles, excluding the predicated drain. Builds record its
kernel-relative offset, hash of exact bytes and hash of SASS opcode names.

From this directory, `psql -X -d DB -f import.sql` creates schema `e10`.
Alternatively, `python3 load.py [new.sqlite]` verifies the TSVs and optionally
saves SQLite. Query `choices` for plans and `effects` for contrasts. Prefix
both views with `e10.` in PostgreSQL. `NA` means unmeasured.

```sql
SELECT system, timing_class, input, baseline, candidate, same_loop,
       baseline_offset, candidate_offset, stream_speedup
FROM effects WHERE effect_class = 'compiler_quirk' AND study = 'order';
```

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

To reproduce [fingerprints](fingerprint.py), put the CUDA tools on `PATH`
and use an explicit SM (e.g. `-DCMAKE_CUDA_ARCHITECTURES=75`) to embed PTX.
For the `order` build, run `python3 fingerprint.py titan order /path/to/libentry_gpu_*.a`
from this directory. Extract each archive with `cuobjdump -xptx all ARCHIVE`
in a scratch directory, name the extracted files `PLAN.ptx`, then run
`python3 fingerprint.py titan order /path/to/*.ptx` with each toolchain.
Generated symbol IDs can change the raw PTX hash across rebuilds. Keep each
file fixed between assembler versions and check native reassembly first.
