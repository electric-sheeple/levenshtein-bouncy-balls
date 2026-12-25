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
