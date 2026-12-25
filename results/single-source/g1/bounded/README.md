# A change that loses alone can win in combination

256 independent words, one 65-byte outlier. **Don't tune the order and
the job size one at a time.** On Ryzen, keeping the short suffix unsorted
was slower. On GB10, capping rows was slower. With both, the outlier
barely disturbed the all-short performance.

Exploratory OpenMP µs per checked list. Original words; process 1 / 2,
each the median of three 51-trial medians. Asterisks mark quota events;
do not rank those controls.

| Team | Default | Bounded jobs | Prefix sort | Both | Both, 64-byte control |
|---|---:|---:|---:|---:|---:|
| Ryzen / 16 | 31.74 / 31.52 | 28.04 / 28.26 | 39.28 / 39.35 | **13.42 / 13.65** | 12.88 / 12.85 |
| i9 / 16 | 78.69 / 80.35 | 56.70 / 58.53 | 84.60 / 84.61 | **26.87 / 27.29** | 25.27* / 25.42* |
| GB10 / 10 | 39.68 / 40.08 | 50.30 / 49.10 | 21.41 / 21.39 | **14.70 / 14.59** | 13.87 / 13.79 |

All six round medians for the combination beat their own two controls
on each machine. The i9's combined rounds ranged from 26.67 to 50.74 µs
despite no quota events. Retest the magnitude; see
[`comparison_checks`](../../../../bench/scan/#check-the-controls-before-choosing-a-policy).

With [prefix sorting](../prefix/), the x86 planner had just **three**
jobs. `LEV_CPU_TEXTS=bounded` gave it 16. The same 6,196 pack-bytes,
but the heaviest job fell from 2,556 to 672. On GB10 the change took
eight jobs to 17 and reduced the maximum from 1,536 to 884.
[Job counts](jobs.tsv) are from the scheduler, not hardware counters.
Splitting a job can also repeat mask work.

**Not a default change.** Standard 72 still favors the old ranking on
GB10 and Ryzen. The new limit needs at least 32 ranked short words;
standard has 30 after run peeling, its letters transform has 56.
The 1,024-word GB10 outlier case is unresolved: duplicate drift reached
67% with no recorded throttling. Retain the samples, don't rank them.

## Reproduce

Use the [prefix inputs](../prefix/), [scan](scan.tsv) and the same
two-process protocol. From the repository root:

```sh
p=results/single-source/g1/bounded
python3 bench/scan/load.py "$p" "$p/"*-*/ --sqlite build/bounded.sqlite
```

Filter `medians JOIN configs USING (config_id,backend)` by
`input='one65' AND transform='words' AND control=0`. Use the source
root with `inputs/*.txt`, copy jobs.inc and jobs.sh there, and run e.g.
`OMP_NUM_THREADS=10 bash jobs.sh GB10 build/omp/1` with a Makefile
batch. It counts every short strip's pairs, including tall texts,
without executing the jobs. The mixed cap adds four CPU lines to the
[prefix audit](../prefix/), no new kernel or result pass.

The [prototype](prototype/) tested the same decisions with a different
[width expression](prototype/width.patch). It produced identical job
counts but changed the default primary CPU .text on all three systems.
We retained the old expression outside mixed capped jobs and repeated
the comparison. [Default fingerprints](defaults.tsv) match preflight
on all nine serial, team and GPU targets. Import the prototype separately: same
command with `p=results/single-source/g1/bounded/prototype`. Each
dataset contains 64,260 full calls.
