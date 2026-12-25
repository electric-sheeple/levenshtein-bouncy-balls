# I · Do interactions transfer?

Development only. **No held-out list, policy freeze, or change of defaults.**
All four scans use the same solver (602a71c), standard first and the pinned
`train` seeds. Every setting in a scan fits in one stock comparison executable
per system. Three processes per list, with the default and its duplicate.
Record all times, including throttled runs.

| Scan | Cross (other settings fixed) | Test |
|---|---|---|
| [team](team.tsv) | native / one pack × mixed / prefix sorting × auto / bounded jobs | Does the [one-byte interaction](../g1/bounded/) transfer to both new seeds? Does reducing tile capacity change it? |
| [serial](serial.tsv) | native / one pack × mixed / prefix sorting | Does the small-tile gain on i9 short lists survive on standard or the other CPUs? |
| [traversal](traversal.tsv) | length / reverse × equal-stride pairing / off | Does the Ada case where both switches lose alone recur? Hold E8 unrolling fixed. E9 is a separate control. |
| [layout](layout.tsv) | delay 1 / 2 × full / active / wide spacing | Does tight spacing help on short lists? Compare delays at fixed wide spacing too. |

`edge64/one65` and `edge1024/one1024` are earlier probes. Each `-b64/-b65`
pair replaces the middle word in one new short list with the same 64
lowercase letters, then appends one more. No filtering for runs, duplicates
or near matches. Only the **words** transform is a one-byte contrast:
the extra random draw in **letters** also changes the following words.

For two switches, compare the observed combination to the product prediction
`T10 × T01 / T00` fitted to the other three corners **in the same process**.
Look for conditional reversals on the independent lists, not just a fast
corner chosen in hindsight. Compare with duplicate drift and round spans;
report inconclusive cases rather than relabelling or dropping them.

## Selection experiment (not a deployment policy)

Use **words** from train seed 1 to choose a configuration for seed 2 of
the same shape, and vice versa. No holdout. The extra 64/65-byte probes
are separate shapes, not extra independent seeds. Keep the executable,
team size and all other settings fixed. For each configuration take the
median of the process medians, using only complete unthrottled processes.
Require at least two of three such processes on **each** seed. Retain all
observations in the archive and report variability.

* **Singles** measures the origin and each single flip. Multiply the
  individual ratios to predict multi-flip costs (4 observations on the CPU
  cube). This is not a hill climb: decisions don't adapt to prior flips.
* **Pairs** also measures each two-flip corner (7 observations). For the
  three-switch cube the unmeasured corner is predicted by multiplying
  the three pair times and the origin, divided by the product of the
  three single times. For two switches this is the full scan.
* **Full** uses every corner: 8 on teams, 4 otherwise. Select the least
  predicted cost, breaking exact ties toward earlier corners. Evaluate
  each choice on the other seed **within the same batch**; never pick
  a winner using its test time.

The first value on each axis in the scan TSV is the origin. Traversal
uses only the E8-unroll square (not the extra E9 control); layout uses
full vs active (wide is a spacing control). Comparing these budgets says
nothing about confidence by itself. Show the variation on both seeds,
and do not treat the two directions as independent replication.

## GPU results · a joint win invisible to independent flips

Checked call µs, **words**, median of the three process medians, seed 1 / 2.
In each column after the first, change the specified setting(s) from
length order with equal-stride pairing. Same E8 unrolling throughout.

| 256 short words | Neither | Reverse | Pairing off | Both |
|---|---:|---:|---:|---:|
| Ada | 236.74 / 266.49 | 427.46 / 324.94 | 274.59 / 280.51 | **37.88 / 37.88** |
| TITAN | 156.72 / 155.49 | 104.88 / 96.47 | 155.04 / 154.44 | **45.73 / 45.87** |
| GB10 | 54.40 / 55.49 | 41.54 / 40.90 | 56.06 / 55.36 | **35.14 / 35.54** |

On Ada **both single changes lost in all six processes**. Multiplying
their ratios predicted 495–498 and 341–343 µs, not 38. Worst baseline
duplicate difference 0.13% (rounded); worst round span 3.8%. Reverse
order helps keep stores in a row; advancing lanes independently can break
that pattern ([E9](../e9/)). This is **not** a 6× improvement over the
current default: the separate E9 controls already took 37.52 / 37.72 µs.

**Layout is not universal either.** At delay 1, replacing full gaps with
active gaps helped on both 256-word lists on all three GPUs. At 1,024
it still helped on Ada and GB10, but cost 7–9% on TITAN. Short lists
have no long-word waves; delay can still affect guarding, spacing and
the compiled kernel. Don't infer a wave cost. On standard, moving from
delay 1 to 2 with fixed wide gaps took Ada from 40.97 to 43.62 µs,
GB10 from 34.94 to 33.52, TITAN from 41.41 to 40.47.

**Control warning:** at delay 2, full and wide have the *same* gaps and
kernel fingerprints. Their times on TITAN at 1,024 differ by about 6%,
despite a stable duplicate of the default. Do not rank small differences
there. The [same-binary retest](../i-first-pass/) even reversed a delay comparison.

## CPU results · the last measurement can change the choice

256 words with one 65-byte outlier. Choose using seed 1 and **time on
seed 2** / choose using 2 and **time on 1**, µs per checked call.
Numbers are observed costs of the chosen configurations, not model fits.

| Team | Default | Singles (4) | Pairs (7) | Full (8) |
|---|---:|---:|---:|---:|
| Ryzen / 16 | 31.44 / 32.33 | 35.38 / 38.39 | 15.59 / 15.30 | **13.34 / 14.08** |
| Ryzen / 15 | 31.44 / 32.22 | 35.85 / 35.64 | 15.54 / 15.58 | **13.71 / 14.45** |
| GB10 / 10 big | 37.57 / 42.16 | 21.52 / 22.03 | 15.84 / 17.92 | **14.50 / 15.70** |
| i9 / 15, unstable | 76.83 / 75.81 | 34.28 / 32.20 | 20.51 / 20.59 | 20.51 / 20.59 |

* Singles chose one pack and bounded jobs on x86, prefix alone on GB10.
  Pairs predicted all three switches on every team. Full kept prefix and
  bounded jobs, but **restored native capacity on Ryzen and GB10**.
  The winning corner was among the seven observations. The error was
  trusting the *prediction* for the eighth. On Ryzen / 16, seed 2, the
  extrapolation was about 10.8 µs; the one-pack call actually cost 15.6,
  losing to native at 13.3. Measure a proposed combination before deploying it.
* At 1,024 with the same outlier, all three budgets chose **prefix alone**
  on GB10: 628 / 691 → 122 / 127 µs. On Ryzen / 15 the full choice
  still included bounded jobs: 226 / 233 → 117 / 116. The original GB10
  `one1024` retest saw 682 → 121 but up to 26% round span on the default;
  don't infer a precise factor. Standard 72 still penalized native
  prefix + bounded vs default on GB10 (35.79 vs 33.42) and Ryzen / 15
  (11.83 vs 11.55).
* **Serial is different.** On pure short lists, one pack with default
  order helped Ryzen at 256 (66.81 / 66.04 → 62.90 / 62.17, seed 1 / 2),
  not 72 or 1,024. It cost time on both i9 and GB10 at 256, and on all
  three CPUs on standard (Ryzen 73.79 → 85.23 µs).

### Controls and replay

1,377,000 trials including both transforms and the duplicates. Reserved
machines, not restarted. At 16 workers, 9 of 63 Ryzen and 23 of 63 i9
processes hit the container quota. The separate 15-worker runs with the
**same binaries** had zero hits. Don't pool team sizes. Of 146 directional
predictions, 10 are blank for insufficient clean processes. For the 256
outlier above, the worst round spans across the cube were 6.7% (Ryzen 16),
16.7% (Ryzen 15), 23.9% (GB10) and 137.6% (i9 15). Even the last had
under 1% duplicate drift. Treat the i9 medians as descriptive, not a
ranking. See the [control checks](../../../bench/scan/#check-the-controls-before-choosing-a-policy).

```sh
p=results/single-source/i-training
python3 "$p/test_transfer.py"
python3 "$p/transfer.py" > transfer.tsv  # configs.tsv decodes the chosen IDs
python3 bench/scan/interactions.py "$p/team" \
  --x LEV_CPU_SORT_SHORT OFF prefix --y LEV_CPU_TEXTS auto bounded > jobs.tsv
python3 bench/scan/load.py "$p/team" "$p/team/"*-*/ --sqlite build/team.sqlite
# To regenerate the four plans with solver 602a71c in a fresh directory:
python3 results/single-source/e9/replay.py build/train-e9
python3 "$p/plan.py" build/train-e9 build/train-replay
```
