# E8: split the texts, not the SIMD slots

**[Cross-device follow-up: Ryzen, i9, Ada, TITAN and GB10](cross-device.md)** —
why tile capacity changes the SIMD crossover and two-text pairing can reverse a GPU win.

The original exploratory GB10 measurements below are in µs per checked list call.
The team has up to ten Cortex-X925 workers; a small queue can use fewer.
No quiet reservation. The 20-core pilot stalled for milliseconds even on duplicate controls.

[Solver](../../../levenshtein.cpp) `606d3b5` keeps E7's first-fit SIMD packing.
With a full triangle of at least 32 short non-run words, a team takes 16–32
texts per job, independent of the number of slots. Patterns up to the first
text are already below the diagonal: omit them **without renumbering slots**.
When no ranked word exceeds 64 bytes, skip the CPU length sort to keep writes
near input order. First-fit can still move a word to fill a gap. No new scan
or result buffer. Net change: seven code lines in CPU scheduling, one in
common setup. The [CUDA kernel](builds.tsv) has identical instruction bytes
on GB10. Serial, OpenMP and CUDA passed the checker; additional tests covered
47,340 pairs per logical width (2, 4, 8) and CUDA, plus ASan/UBSan at width 8.

| [Matched runs](matched.tsv) | E7 → E8, one | E7 → E8, ten |
| --- | ---: | ---: |
| Standard 72 | 242.50 → 242.65 | 33.13 → 33.08 |
| 256 prose tokens | 72.72 → 69.91 | 41.58 → 13.42 |
| Same lengths, random letters | 72.74 → 69.95 | 41.50 → 13.74 |
| Mixed 96, 11–160 bytes | 389.69 → 389.23 | 53.06 → 52.81 |

Clang 22 native. Four rounds, library order ABBA, three medians of 51
warmed calls per round. Each OpenMP entry ran in a separate process.
The standard and mixed changes are too small to call.

## Two different crossovers

[Five shuffled length samples](crossover.tsv) with independent lowercase letters,
3–15 bytes. With **one pattern per slot and logical width one**, ten workers
lost to one packed worker on all five lists at 56 words, won once at 64
and won all five at 72. Disabling LLVM loop and SLP vectorization in that
control also gave five wins at 72. **With packing retained**, the team won
three times at 32 and all five at 40. These are sampled ranges, not dispatch
thresholds. A width-one pack alone does not forbid compiler vectorization.

[Scaling](scaling.tsv) varies workers and the two choices independently:
`one_pattern` removes concatenation, `width_one` changes the short sweep's
logical vector width while keeping the slots, `both` does both. At 2,048
words (2,096,128 pairs), E8 took 3,827 µs serial and 466 µs on ten workers.
E7 took 3,706 µs on ten. Lists `n` repeat the short length profile, `w`
cycle 8–32 bytes. Three rounds of 21 warmed calls (nine on the larger
sweep), medians of medians. These screens reuse a process per worker count.
Every output was checked against scalar Wagner–Fischer.

## What made the difference?

[One binary, runtime switches](controls.tsv), ten workers. At 256 words,
splitting alone **lost** (42 → 56 µs). Skipping the sort alone took 20 µs;
both together took 15.5 µs, then trimming the diagonal took it to 14.3 µs.
At 2,048, skipping the sort alone was slightly faster than all three changes
(444 vs 462 µs). Permuting **only the output indices** in the combined case
took 4,860 µs vs 462 with identity indices. The oracle was permuted to match.
This isolates write locality, not a particular cache or coherence mechanism.

## Replay

Run `python3 results/single-source/e8/replay.py build/e8-src` in a checkout
with the experimental commits. Use the [E7 build](../e7/) with that source,
`-DLEV_COMPARE='e7;e8'` for matched comparisons, or
`-DLEV_COMPARE='e7;e8;single;lane;both'` for the CPU variants. For the
Clang-only vectorization control use `'e7;e8;both;novec'`. The replay uses
the full 51-call driver, not the shorter screening loop. The index permutation
is diagnostic only, never part of the solver.
