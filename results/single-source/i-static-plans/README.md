# I2 · One setting for every list

**Retrospective**, [training archive](../i-training/), solver 602a71c. No
holdout or new timings. The [smaller menus](../i-reduction/cover.tsv) and
the full ones made the same fixed choice in all 12 complete comparisons
at each of three standard budgets. This reuses the data that identified
those menus, **not** independent validation.

At a 1% budget the common choice stayed at the default in serial, team
(15/15/10) and GPU layout. [Per-target alternatives](scores.tsv) worth
retesting, % time relative to that study's default (negative faster):

| Target | Fixed setting | Standard | Random train | Worst random list |
|---|---|---:|---:|---:|
| Ada | E9, active spacing | −1.20 | −2.72 | −0.18 |
| GB10 GPU | E9, active spacing, delay 2 | −2.64 | −4.35 | −1.14 |
| i9 / 15 | Bounded jobs | −1.53 | −1.73 | +1.03 |

The i9 signal is weak: up to 8.4% duplicate disagreement. Job bounding
is [inactive](../i-reduction/) on unmodified standard words. On Ryzen/15,
prefix + bounded trades +1.73% standard for −4.55% random; relative to
the other default copy it's +2.71% and −3.62%. That flips the 2% decision.
Neither GPU change is universal: delay 2 active costs Ada 6.15% on standard;
delay 1 active costs TITAN 3.60%. Check [first use](../i-first-pass/) and
[linked placement](../i-edge-timings/) before promoting close results.

## Screen, not a freeze

- Validate full scans and receipts. For each original list, median the
  within-process candidate/default time ratios from ≥2 reserved processes.
  Do not rank letters, boundary probes, throttled processes or duplicates.
  The two 16-worker x86 teams each lack a different 1,024-word seed.
  Traversal lacks both. Never impute or substitute a 15-worker run.
- [Choices](choices.tsv): require standard ≤0/1/2% slower than the current
  default **on every target**. Minimize geometric mean of the eight pinned
  training ratios per machine, weighting machines equally. Keep default
  unless the improvement reaches 1%; ties use plan order. These are decision
  budgets, not confidence intervals. Repeat with the smaller menu and with
  the duplicate as denominator. Hindsight takes the unrestricted minimum
  per list and machine; it is not a deployable policy.
- Scores include the two seed groups, the same standard/train comparisons
  against the copy, and separate one-outlier diagnostics. Show maximum
  absolute duplicate drift and maximum round span (candidate and controls)
  across reserved primary-list processes, even on incomplete targets.

## Replay and next comparisons

```sh
p=results/single-source/i-static-plans
python3 "$p/test_screen.py"
python3 "$p/screen.py" "$p/../i-training" build/i2-archive
python3 "$p/designs.py" build/i2-plans   # plan only, current checkout
```

[Designs](designs.py) pin the retained IDs. Serial and team repeat all
original entries. Each GPU challenge has the same six retained settings
in the same slots, plus the two omitted traversal or layout entries, on
identical lists including both 1,024-word seeds. Optional cross-prefix
and cross-e8 each compare two *bundles* × two delays × two spacings.
Together they cover all 12 retained traversal × layout combinations.
Never pool binaries or infer a combination from independent wins.

Use the [runner](../../../bench/scan/) with one plan per subdirectory.
Put each target's results directly under its plan, e.g.
`build/i2-plans/team/freyja-team/`. Use the same system labels as the
archive. Run `screen.py build/i2-plans build/i2-results` separately from
historical results. Confirm finalists head-to-head before freezing.
