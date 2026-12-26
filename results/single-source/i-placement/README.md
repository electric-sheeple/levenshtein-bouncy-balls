# How much does the executable matter?

**Exploratory, CPU only.** Keep the [readable scheduler](../i-ownership/) in
contention. On identical inputs its serial median differed from base by
**at most 1.24% with stock flags**, or **0.68%** with the settings below.
No reason here for solver-specific alignment tricks or a universal flag.

## Same inputs, both schedulers

The `paired` run interleaved standalone executables for both sources and both
settings. Median over four placements, µs per list, original bytes (`words`).
The last column shows how much the *readable* executable varied across those
placements on the short list, **not** the cost of switching schedulers.

| CPU / setting | Standard 72, base → readable | Random 256, base → readable | Short spread, stock → setting |
|---|---:|---:|---:|
| i9-10980XE / jcc | 175.09 → 174.40 | 141.81 → 141.21 | 9.57% → 0.22% |
| Ryzen 9950X3D / f64 | 72.82 → 72.63 | 64.65 → 64.66 | 2.73% → 2.14% |
| GB10 X925 / f64 | 242.86 → 242.67 | 68.98 → 68.51 | 2.14% → 0.73% |

Stock readable on i9 took **142.80 µs** at its natural link address vs
**134.85** for base. Its best placement took **134.12**, slightly *less* than
base's best. Don't compare two single addresses and attribute the difference
to readability. Nor does a narrow spread imply a fast binary.

## Robust versus fast

Initial `primary` screen, base on i9, same 256 words. Times in µs:

| Plan | Best | Median | Worst | Spread | Standard median |
|---|---:|---:|---:|---:|---:|
| stock | 134.58 | 142.70 | 147.68 | 9.73% | 175.52 |
| f64 | 148.47 | 148.51 | 148.57 | 0.07% | 176.12 |
| jcc | 138.52 | 140.61 | 141.59 | 2.22% | 174.94 |

Here f64 forces offset 0: even its fastest placement is slower than
stock's worst. **jcc reduces the worst time but gives up the fastest one.**
On the second random list with readable (`transfer`), i9 spread again fell
from 10.11% to 1.92% with jcc. Ryzen's base spread *increased* with jcc
(0.89% → 2.86%). Its f64 median improved on short words, but stability did
not always transfer to randomized letters. GB10 f64 mostly narrowed the range.

No clear OpenMP win: changes in the Ryzen and GB10 short-list medians were
smaller than the duplicate-control variation. i9 had too few unthrottled
invocations to rank. Treat alignment as an **offline build choice** and
placement as a diagnostic. Check the actual release binary before shipping.

## Recheck

- [Builds](builds.tsv): Clang 22.1.2 on Ryzen (`freyja`), 22.1.8 on i9 and
  GB10. Release native; only the solver gets extra flags. `stock` = none,
  `f32/f64` = `-falign-functions=32/64`, `l32/l64` = `-falign-loops=32/64`,
  `jcc` = `-mbranches-within-32B-boundaries`, `jl64` = jcc + l64 (both x86).
- [Link](link.py) the same object four times. Insert unexecuted padding
  before it: 0–3 times 80 bytes at natural alignment, 96 at 32 and 64 at 64.
  Check four distinct linked ELF addresses, **not necessarily four offsets
  modulo 64**. Track `Tile::scan` on x86 or the enclosing jobs executor on
  GB10. Other code moves too. Equal placement indices need not match offsets.
- [Inputs](../i-training/team/inputs.tsv): standard plus `train-short256-1`
  for primary (base 7503daf) and paired (both); seed 2 for transfer (readable
  8fc0e52) and the OpenMP base checks. Compare each team plan with stock in
  the same batch; `team64` is a separate Ryzen batch. No holdouts.
- [Timings](timings.tsv): three shuffled driver invocations per executable
  and list. Each [checked](../../../bench/compare.cpp) run median covers
  51 warmed calls. Three runs each for original and randomized bytes, with a
  duplicate of the same entry. Keep but exclude invocations with any cgroup
  CPU throttling. [Summary](summary.tsv): median of runs then of invocations;
  blank below two clean invocations per placement. Spread = 100 × (worst/best
  − 1); worst control = largest absolute percentage gap to the duplicate.

From the root with `review/ownership-readable` fetched and the usual third-party
checkouts. Linux, cgroup v2 with `nr_throttled`, GNU binutils, Unix Makefiles.
Use explicit comma-separated CPU IDs: serial 0 on both x86, 18 on GB10;
OpenMP 0–15 on Ryzen, 0–4/6–9/11–17 on i9, 15–19 then 5–9 on GB10.

```sh
p=results/single-source/i-placement
python3 "$p/report.py" | diff -u "$p/summary.tsv" -
bash "$p/replay.sh" paired i9 0     # fresh tables in build/alignment.*
```
