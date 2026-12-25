# E12 · Closing the GPU sweep

**Keep E9 as the reference; keep delay and padding independently tunable.**
These are new exploratory runs on potentially shared machines, **not** reserved
confirmation or a pooled estimate with [E11](../e11/).

Elapsed time changes, negative is faster. Parentheses: did not clear the
repeatability screen below. Only the first four rows time complete list calls.

| Contrast | Ada | TITAN | GB10 |
|---|---:|---:|---:|
| Standard, E9 → E10 | +7.0% | (+0.8%) | −2.0% |
| Same lengths, new letters, E9 → E10 | +10.9% | +1.6% | (−0.7%) |
| Independent short 256, E9 → tight | −4.1% | −4.8% | −5.9% |
| Mixed 96, E9 → E10 | +1.7% | (+1.1%) | +1.7% |
| Stream, 16 × 128 + 56 × 32, wide → d2 | (−1.1%) | +4.4% | (+0.8%) |
| Stream, 16 × 750 + 56 × 32, wide → d2 | +14.1% | −2.8% | −3.2% |
| Grid, 4 × SM count − 1, wide → d2 | −8.8% | −7.8% | −8.6% |
| Grid, 4 × SM count, wide → d2 | −8.8% | −7.7% | −8.4% |
| Grid, 4 × SM count + 1, wide → d2 | +4.4% | +4.3% | (+0.4%) |

* On short-only inputs there is no staged wave. Tight changes padding, not the
  E9 kernel. Changing delay alone at fixed spacing was inconclusive there.
* TITAN's length reversal recurred even though both lists have identical
  block counts. The large GB10 stream loss at 128 bytes in E11 **did not**.
* The extra block again reversed the result on both discrete GPUs; the GB10
  winner at 193 blocks remains unresolved. This isn't an occupancy measurement.

## Reproduce

From this directory run `python3 load.py [new.sqlite] > effects.tsv` or
`psql -X -d DB -f import.sql` (views `e12.rounds`, `e12.medians`). The
[systems](../e11/systems.tsv), [plans](../e11/plans.tsv) and
[build recipe](../e11/#data-and-replay) are unchanged. Fresh call, event and grid
builds matched the [E10 solver fingerprints](../e10/builds.tsv). Pin to
`host_core`. Instead of E11's full argument lists run:

1. Call then event: `standard standard-letters n256 mixed w128s32l16 w750s32l16`
   each. Then grid: `87 88 89` (Ada), `287 288 289` (TITAN), `191 192 193` (GB10).
2. New processes in reverse order, reversing both argument lists as well.

Each process reverses its list each round and rotates candidates. Each batch
is checked against the C oracle. No cgroup throttling was recorded. In
[samples](samples.tsv), `us` is a full call (51 trials/round) or stream time
per launch (21 batches of 16). Preparation is separate, NA for calls.
Only grid probes truncate the 72 × 750 input; `blocks=0` means untruncated.

Take the median of three round medians, then the midpoint of the two process
medians. Compare those midpoints. Flag a direction only if both process
changes exceed 1% **and** their own absolute duplicate drift
and have the same sign, and at least five of six corresponding round medians agree in
sign. The duplicate is E9 for lists and wide for grids. This is a noise
screen, not a confidence interval. Keep the quiet retest for the final campaign.
