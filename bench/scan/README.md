# A scan is not a benchmark

To query the [archived H studies](../../results/single-source/scans.tsv)
as a single table, run from the repository root:

```sh
python3 bench/scan/catalog.py > comparisons.tsv
python3 bench/scan/catalog.py --processes > effects.tsv
```

The first table adds settings, source-list properties and code fingerprints
to `comparison_checks` (below); the second exports individual process
contrasts with times. Both validate every raw file. Keep the study, role,
build and control IDs: a diagnostic is not a deployable setting, and
local series IDs only apply within their study. Neither export includes
partial grids, nonstandard output contracts or older timing protocols.

## Plan a scan

Expand each scan in [retest.tsv](../../results/single-source/retest.tsv) separately.
The original eight scans give 96 requests per input but 87 configurations.
With the serial and team prefix tests: **106 requests, 95 configurations**
(2 serial, 37 OpenMP, 48 CUDA, 8 hybrid). The catalog also includes any baseline outside
the requested set (here the unsplit hybrid). A request preserves the preset and reason (scan);
a configuration expands overrides and defaults. Neither is a binary or a timing.
See the [decisions](../../results/single-source/f/decisions.tsv).

```sh
python3 bench/scan/manifest.py build/preview --workers 16 --input standard n256
python3 bench/scan/history.py
python3 -m unittest discover -s bench/scan
```

The planner reads this project's literal CMake tables, not general CMake.
It accepts E9/E10 list labels or actual files. Compile-time auto/zero policies
remain policies; machine width and workload can resolve them differently.
`inactive_axes` is a conservative prediction for the supplied words, **not**
a trace or a reason to deduplicate. Example: pairing cannot execute on long9
but can change the compiled wave. Invalid and unsupported requests have zero
processes. Dry-run rows stay unmeasured; observations live in separate tables.

## Small checked run

Use the [pinned dependencies](../../docs/reproduce.md#fetch-the-sources),
Linux and Python 3.10+. Replace the core and toolchain below as appropriate.
Use a fresh output directory per build and a separate manifest for sparse
input/configuration sets. Hybrid is plan-only: its entries share a wrapper
and cannot be linked as independent variants by this runner.

```sh
s=bench/scan
python3 $s/manifest.py build/plan --scans $s/pilot.tsv --input standard --processes 2
CC=clang-22 CXX=clang++-22 python3 $s/run.py build build/plan build/cpu --backend serial
python3 $s/run.py measure build/plan build/cpu --backend serial --system GB10 --cpus 18 \
  --input third_party/languages/levenshtein/levenshtein-words.txt
python3 $s/load.py build/plan build/cpu --sqlite build/pilot.sqlite
python3 $s/load.py build/plan build/cpu --postgres | psql -X -d DB
```

* Use `omp` and an ordered comma-separated core list for a team. The driver
  checks allowed CPUs and team size, not actual placement of every worker.
  For `cuda` set CUDACXX and CUDAHOSTCXX, select a single `--sm` at build,
  and pin the host to one core. Pass multiple result directories to the
  loader to combine builds. It renumbers local series IDs without pooling.
  To compare one worker and a team on the exact same binary, leave
  `--workers` unset in the plan. Pass `--built build/omp` to both measure
  commands with distinct new output directories and different `--cpus`.
* Each batch compares at most seven other configurations with the unmodified
  default and its identical control. The runner prepends validated settings
  to private copies of the same solver. The ordinary driver still checks every
  result. `LEV_RAW_TRIALS` additionally prints the 51 times **before** sorting.
  OpenMP isolates entries in child processes. Serial/CUDA interleave them.
* Keep all TSVs **and** each output's `receipt.sha256`. It binds the six
  files (three plan, three result) to prevent accidental swaps between
  runs with identical local series numbers. The G1 receipts were added
  retrospectively from the committed TSVs. The loader requires a complete
  backend per output, not a selection of successful cells.
* `inputs` describes the source file, not both transforms: `letters`
  regenerates the same lengths with seed 61. The [SQL views](schema.sql)
  keep each process, executable, list and transform separate. `effects.change_pct`
  is elapsed time relative to that batch's default, negative faster. Compare
  with `duplicate_pct` and inspect `status` before ranking. Noisy includes
  throttled or unknown quotas. A failed comparison is not a time of zero.
  Only use `--timing reserved` in a confirmed quiet window.

## Check the controls before choosing a policy

Use `comparison_checks` for repeated processes of one matched comparison.
`noisy` counts processes with throttled or unknown quotas; zero does **not**
mean quiet. Look at the worst absolute duplicate difference and the worst
range of the three round medians as a percentage of their median, for
**each** entry. `round_order='faster'` means the candidate's slowest round
beat both controls' fastest rounds within every process. `slower` is the
reverse; `overlap` and `inconsistent` retain ambiguity. This is descriptive,
not a significance test or an automatic ranking. No thresholds remove rows.
A [TITAN retest](../../results/single-source/i-first-pass/) reversed the winner
even though the same-function control looked quiet in both sessions. Keep
the study ID when comparing later runs of the same executable.

```sql
SELECT system, input, transform, config_id, processes, noisy, reserved_processes,
       worst_duplicate_pct, baseline_span_pct, duplicate_span_pct,
       candidate_span_pct, min_change_pct, max_change_pct, round_order
FROM comparison_checks ORDER BY worst_duplicate_pct DESC;
```

## Comparing independent sources

[The specialist scan](specialists.tsv) adds Route B and A1 on CPU, A2 on
CUDA to the common default and its duplicate. `ENTRY` selects fixed sources;
it cannot be crossed with tuning flags. A configuration with no entry is a
policy for `levenshtein.cpp`. Each specialist has its own source hash and
**no** single-source settings. Keep the comparison in one batch per backend.
[Preflight and proposed protocol](../../results/single-source/i-preflight/).

For independent lowercase inputs run:

```sh
python3 bench/scan/workloads.py --split train build/train
python3 bench/scan/manifest.py build/train-plan --scans bench/scan/specialists.tsv \
  --input third_party/languages/levenshtein/levenshtein-words.txt build/train/*.txt
```

The train and holdout seeds and byte hashes are pinned separately. Generate
the latter with `--split holdout`; don't use their outcomes to select policies.

## Conditional effects

```sh
python3 bench/scan/interactions.py results/single-source/g1/bounded \
  --x LEV_CPU_SORT_SHORT OFF prefix --y LEV_CPU_TEXTS auto bounded > crossed.tsv
```

Each row compares a complete square in one executable, invocation and
fixed setting. For example, `us_10` has changed only x. A positive
`x_at_y0_pct` with a negative `x_at_y1_pct` means changing x hurts before
changing y but helps afterward. `residual_pct` measures how far the joint
time missed a prediction based on multiplying the individual ratios.
A large residual is evidence against that model, not proof of a particular
hardware mechanism. Incomplete squares are never filled from other builds.

## Export a fixed plan

```sh
python3 bench/scan/export.py build/standalone                   # current defaults
python3 results/single-source/i-static-plans/designs.py build/plans
python3 bench/scan/export.py build/example \
  --omp build/plans/team 4e2f7c63af4cde56 \
  --cuda build/plans/gpu-layout 47aa4b083d042be6
```

Only `levenshtein.cpp` and a six-line `CMakeLists.txt` go into the new
directory. Install the pinned alpaka package and follow the recipe at
the top of the source. The example illustrates two overrides, **not**
a recommended winner. Each of `--serial`, `--omp` and `--cuda` accepts
a current manifest directory and configuration ID; omitted plans retain
their defaults. The exporter checks the requests against the current
solver, not the measurements. It prints the three IDs and source hash.
Different CPU plans are selected at compile time by the alpaka executor;
OpenMP with one worker still uses the OpenMP plan.
The duplicated default (`baseline_id`) need not be a corner of the square.

GB10, solver df5f115: the default export (1,024 non-comment code lines)
and a split export (1,026) matched the corresponding [I1 gate
fingerprints](../../results/single-source/i-source-audit/builds.tsv).
The latter kept serial at default and used the `other` settings for
OpenMP and CUDA. Both CPU modes passed the checker; CUDA was compared
offline at SM121. No timing inference.
