# I preflight · can we compare the common policy and the specialists?

**Exploratory, one process, not the final campaign.** 27,540 checked trials
on two known inputs only: standard and E8 n256. F solver (77beea9), stock
comparison driver, Clang 22 native / CUDA 13 with GCC 15 host. Serial,
OpenMP with one worker, the **same OpenMP binary** with 16/16/10 workers,
and CUDA on each system. The Freyja team hit its quota on standard; those
rows are marked noisy. No train or holdout results here.

```sh
p=results/single-source/i-preflight
python3 bench/scan/load.py "$p" "$p/"*-*/ --sqlite build/preflight.sqlite
# Alternatively append --postgres instead of --sqlite ... and pipe to psql -X.
```

```sql
SELECT system, backend, affinity, entry, common_us, specialist_us,
       gap_pct, duplicate_pct, status
FROM specialist_gaps WHERE input='standard' AND transform='words';
```

Here positive means **common slower than specialist**. The denominator
differs from `effects.change_pct`. Don't combine different binaries or take
a minimum over noisy rows. To reproduce, use the [runner](../../../bench/scan/)
with `--scans bench/scan/specialists.tsv`, files `standard.txt` and `n256.txt`
matching inputs.tsv, and the recorded affinity lists. The published plan
quotes empty fields; receipts cover this serialization.

## Proposed final protocol, not yet frozen

1. **Select on development data only.** Standard 72 is primary. Compare the
   common default and target-specific fixed policies, not just hindsight
   winners. Break unresolved ties in favor of the default. Use independent
   training words, not just randomized letters on the known lengths. Record
   the chosen configurations before timing holdout.
2. **Freeze** solver, driver, competitor sources, dependency pins, compiler,
   flags, device, affinity, repetitions and any workload rule. A deployable
   rule must pay for its decision inside the timed call. Separate external
   races and the hybrid extension from the specialist comparison.
3. **Validate in reserved windows.** Keep serial and OpenMP one separate.
   Compare to B and A1 on CPU, A2 on GPU. Repeat complete processes with
   duplicate controls. Keep all raw trials, label throttling and report
   inconsistent comparisons as unresolved. Recheck regressions after
   owner-arranged restarts.
4. **Report separately** standard, randomized letters, and each held-out
   shape: 72, 256, 1,024 independent short words and 72 mixed (56 short,
   16 lengths drawn from 65–750). Two new seeds per shape. The driver's
   letters transform is not another independent length sample. Report
   code sharing, portability gaps and the cost of specialization together.
