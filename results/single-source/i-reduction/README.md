# Which choices do we need to measure?

Retrospective on [I training](../i-training/), solver 602a71c. No new timings,
holdout observations or default changes. Use this to prioritize scans, **not**
to predict the cost of a single deployable configuration.

| Independent scan | Eligible cells | Entries → first within 1% | Worst loss | Keep |
|---|---:|---:|---:|---|
| CPU team | 198 | 8 → 5 | 0.4974% | native × {mixed, prefix} × {auto, bounded}, plus one pack / prefix / bounded |
| CPU serial | 66 | 4 → 3 | 0% | native with both orders, one pack / prefix |
| GPU traversal | 60 | 5 → 3 | 0.1122% | E9, E8, reverse unpaired with E8 unrolling |
| GPU layout | 60 | 6 → 4 | 0.0074% | {1, 2} ticks × {full, active} spacing |

For each budget, [enumerate](cover.py) every subset containing the default.
Minimize the worst percentage increase in **best available** time across
cells, breaking ties in plan order. Each cell fixes machine, affinity, batch,
executable, list and transform. Take the median of process medians, requiring
at least two complete reserved processes. Omit 12 team cells below quota;
do not rank the duplicate control. No interpolation between designs.

[15 of 23 scan entries](cover.tsv) preserve 381 of 384 observed minima.
The three misses are i9/16 standard letters, TITAN mixed72 seed 1 words,
and TITAN standard words respectively. Keeping all minima takes 18 entries.
These are sums over separate scans (E9 occurs twice), **not** a Cartesian
product or proof that an individual knob is useless.

[Re-selecting without one machine](transfer.tsv) always recovers the same
five team entries. But omit Ryzen and the smaller serial set misses by up
to 6.92% there; omit TITAN and layout misses by 3.82% there. These are still
training inputs. Keep the larger scans as challenges. In particular E9 alone
wins 52/60 traversal cells but misses GB10 standard words by 1.55%.

## Collapse aliases before choosing a budget

[Execution descriptors](aliases.tsv) resolve just the [retest](../retest.tsv)
settings on four named lists. Standard has 16 tall words and 56 short ones;
CPU run peeling leaves 30 short, below the 32-word mixed split. Randomizing
letters leaves 56, so bounded jobs become distinct. This gives 7 vs 11
OpenMP policies from 37 builds. Across all four lists jointly it takes 32.
GPU mixed-only policies resolve per list; short-only lists do not run the
wave or tail loops, but delay still moves the upload. Of 48 CUDA builds,
24 policies remain on short lists and 47 jointly. At delay ≥2 wide spacing
is full spacing. Preserve separate builds for [compiler](../e10/) and
[measurement](../i-first-pass/) controls: same policy need not mean same time.

## Separate source probes, not timed replacements

| Solver | Core shared | Setup | CPU | GPU | Hybrid | Total | Shared incl. setup |
|---|---:|---:|---:|---:|---:|---:|---:|
| [Training](../f/source.tsv) | 465 | 97 | 255 | 155 | 3 | 975 | 57.64% |
| [Reuse](https://github.com/electric-sheeple/levenshtein-bouncy-balls/commit/8a82771221dba9d9eef4969252fac476453731fc) | 457 | 98 | 258 | 155 | 3 | 971 | 57.16% |
| [Lean](https://github.com/electric-sheeple/levenshtein-bouncy-balls/commit/9ea2e10df94c6d181c6cfa0369c421ce405ed520) | 449 | 98 | 256 | 142 | 3 | 948 | 57.70% |

[Line ranges](attribution.tsv) follow [F](../f/): charge private branches
inside shared helpers too. Broadcast needs neither guard bits nor a diagonal
check: only one pattern, no following segment and all texts strictly earlier.
Reuse keeps all settings, counts surviving tall words during input, uses one
mask builder and lets a fragment cut either axis. Lean also treats broadcast
as an ordinary one-block column, fixes reverse/unpaired, removes wide spacing
and fixes CPU trimming on. It retains optional strip ordering using the same
count. It's a delivery preview, **not** the 15-entry scan.

GB10 serial, OpenMP and CUDA passed the checker and 78 extra differential
lists (109,332 pairs per build), including equal-length stride partners,
zero-length inputs and threshold boundaries. Also checked paired CUDA on
Reuse and optional strip ordering with bounded jobs on Lean. At defaults,
NVCC 13 sm_121 gave identical kernel instruction bytes for both probes
(140,416 vs 141,440 training build; 48 registers each). Clang 22 native CPU
code changed. Neither code size nor this check establishes speed.

From the repository root, with the original research build and data:

```sh
p=results/single-source/i-reduction
mkdir -p build
python3 "$p/aliases.py"
python3 "$p/cover.py" --transfer build/transfer.tsv --cells build/cells.tsv
python3 -m unittest discover -s "$p"
```
