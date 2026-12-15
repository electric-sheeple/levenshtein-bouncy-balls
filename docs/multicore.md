# Multicore CPU experiment

[`multicore.cpp`](../experiments/multicore.cpp) is an independent CPU entry, not a replacement for the
[one-thread and GPU references](forms.md). It uses the same C interface, result order and
[bit update](algorithm.md#the-block-update). It has no thread pool of its own.
The build selects the alpaka executor. One worker runs the same algorithm with larger tiles.

## Results on three CPUs

On the 72-word input the new entry beat the fastest measured multicore reference on
each machine. The two x86 CPUs use the same code and settings. The GB10 CPU uses a
different SIMD layout, and **which cores take the first tiles** matters more than adding
ten more workers.

[Run medians](../results/multicore/a2c70f1) for revision `a2c70f1`, in µs per list.
Each row reports the median of three run medians, not the best pass or the best repeat.
The control calls the new entry again. The original CPU form also uses the OpenMP
executor. eliancode requires x86 assembly. These are comparisons with the measured
entries, not a proof of an optimum for arbitrary inputs or machines.

| CPU | Workers | New | Control | Original CPU form | eliancode |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ryzen 9 9950X3D | 1 | 73.66 | 73.96 | 94.68 | 152.87 |
| | 4 | 21.78 | 21.59 | 45.52 | 42.49 |
| | 8 | 12.52 | 12.49 | 34.06 | 24.35 |
| | 16 | **11.68** | 11.63 | 47.09 | 21.57 |
| Core i9-10980XE | 1 | 177.86 | 177.31 | 219.83 | 198.01 |
| | 4 | 58.43 | 58.06 | 123.64 | 60.21 |
| | 8 | 41.20 | 40.33 | 94.18 | 45.89 |
| | 15 | **25.83** | 25.19 | 85.55 | 40.81 |
| | 16 | 25.89 | 25.32 | 85.67 | 40.85 |
| GB10, Cortex-X925 | 1 | 258.02 | 258.29 | 259.55 | — |
| | 5 | 59.74 | 59.76 | 79.04 | — |
| | 10 | 35.82 | 35.86 | 66.91 | — |
| GB10, mixed, CPU number order | 20 | 45.22 | 45.02 | 109.02 | — |
| GB10, mixed, X925 first | 20 | **34.99** | 34.91 | 97.09 | — |

The numbered files are the primary runs, with `20-x925-first.tsv` for the last row.
`*-repeat.tsv` files are independent repeats. In `1-serial.tsv` the two sources are
`multicore.cpp` and `levenshtein.cpp`, both built with the serial executor instead
of a one-worker OpenMP team. The compiler was Clang 22.1.2 on Ryzen and 22.1.8 on
Intel and GB10. No accepted run incurred CPU quota throttling.

### Ryzen 9 9950X3D

[Results](../results/multicore/a2c70f1/ryzen-9950x3d) for 1–16 physical cores, CPUs 0 through
N−1. The new entry was faster than both references at every count on both words and random
letters. The fastest eliancode median on words was 19.99 µs at 12 and 13 workers. Its
times varied sharply around 9–11 workers; the `*-window.tsv` runs revisit that region and
the high end. At 16 workers the new entry took 11.68, 12.32 and 11.31 µs in the three runs
of the comparison. The differences among the fastest thread counts are small by that standard.

CPUs 0–7 share one L3 cache and 8–15 another. Eight workers on either group took 12.52
and 12.26 µs respectively. Four on each took 16.10 µs with the same binary and thread
count. This locates a penalty at the level of worker placement; it does not isolate
the cost of the task counter, output writes or the OpenMP barrier. In the
[previous experiment](../results/multicore/ryzen-9950x3d) (`020cb58`), even with the process
restricted to CPUs 0–15, leaving workers unbound gave 38.74 µs against 12.21 µs bound.

### Core i9-10980XE

[Results](../results/multicore/a2c70f1/i9-10980xe) for 1–16 physical cores. The container
quota was 16 CPUs. Use the first N CPUs of `0-4,6-9,11-17`, excluding two busy cores
and all SMT siblings. The fastest eliancode time on words was 38.94 µs at 10 workers.
The new entry took about 26 µs at both 15 and 16 workers. Repeats gave 25.50 and 27.20 µs;
the measurements do not identify a unique best count.

At three workers the 73.79 versus 73.83 µs difference is smaller than the control gap.
Four and five are close too. At 14 the new entry and its control differed by 4.32 µs
in the first comparison, and both were slower on a repeat. Do not infer a scheduling
threshold from that point.

The random-letter list has the same lengths but none of the 26 uniform words.
At 16 workers that raised the new entry's time from 25.89 to 31.13 µs. It still
beat eliancode (40.21 µs) on that input.

### GB10 CPU

[Results](../results/multicore/a2c70f1/gb10) for two groups of five Cortex-X925 cores
(CPUs 5–9 and 15–19) and two groups of five Cortex-A725 cores (0–4 and 10–14).
One worker used CPU 18, two through five used the last N CPUs, and six through ten
added X925 cores from CPU 9 down. The raw headers give each mask.

- Ten X925 cores took 35.82 µs. Ten A725 cores took 88.30 µs. Five of each on CPUs
  0–9 took 52.21 µs. The same worker count does not describe the same machine.
- With all 20 cores, the first workers get the long circular comparisons. In CPU number
  order the first five workers land on A725 cores. Binding X925 cores first cut the time
  from 45.22 to 34.99 µs. Repeats gave 45.04 and 34.93 µs. In the `*-ordered-sweep.tsv`
  files, adding one to five A725 cores to the ten X925 cores actually slowed the program
  down. At 16–18 and 20 workers the medians were within 0.05 µs of each other.
- With one X925 worker, the difference from the original form is less than 1%.
  On random letters the order reverses: 320.02 µs for the new entry and 318.70 µs
  for the original. The large gains on this CPU come from distributing the work.

### What changed between revisions?

On one worker, revision `020cb58` took 81.76 µs on Ryzen, 211.28 on Intel and 322.99
on GB10. The Intel and GB10 `*-before.tsv` files and the previous Ryzen results
record those separate comparisons. The new revision amortizes mask preparation across
more texts when few workers are available. On GB10 it also changes the pack width,
the bounds and mask ownership. On ten X925 cores this lowered 40.03 to 35.82 µs.
It did **not** improve all placements: on 20 cores in CPU number order the old
revision took 44.08 µs, versus 45.22 µs now.

The earlier [Ryzen step measurements](../results/multicore/ryzen-9950x3d) (`*-steps.tsv`)
compare revisions built with the same flags and timed in separate processes by the same
driver. These are separate runs from the table above. Each row includes the preceding changes.

| Change | Revision | 1 thread | 8 threads | 16 threads |
| --- | --- | ---: | ---: | ---: |
| Worker-local tiles, one short pattern per lane | `c9b583f` | 104.46 | 15.41 | 15.87 |
| Guarded short patterns | `c6c4635` | 101.49 | 15.20 | 15.20 |
| Interleave two texts for small register counts | `79ea6db` | 93.83 | 14.18 | 16.00 |
| Pair long scans and alternate the tile order | `020cb58` | 82.48 | 12.67 | 12.38 |

Interleaving helped at one and eight threads but not at sixteen. The final change helped
at all three counts. It changes both lane assignment and scheduling; the table does not
attribute the gain to one of them alone.

## Where the parallel work starts

The host reads the lengths, separates the uniform words, sorts the others by decreasing length
and lists tiles of pairs. There is one blocking launch. Each alpaka block starts with a different
tile, then claims further tiles with `onAcc::atomicAdd`. The longest comparisons come first.
With four or more native 64-bit lanes, the host reverses every other group of as many tiles
as there are workers. This can separate similar jobs that straddle two groups without sorting
by estimated cost. The groups impose no barrier: workers always claim the next available tile.
On the GB10 the workers take the tiles in list order.

A worker builds match masks locally. There is no global alphabet, table construction barrier
or result merge. For a compact range of text bytes on a wide SIMD machine, a comparison of
64 pattern bytes produces a whole mask with `SimdMask::toBits()`. For a wider range it can
pay to find the pattern byte range too and zero the nonoverlapping rows in bulk. Otherwise
the worker sets one bit per byte.

Two forms of reuse trade off mask preparation against the length of the longest job:

- Group several texts that use the same patterns. With one worker a full pack can take all
  its texts at once. With more workers the host limits the total text bytes per tile.
  A full pack of long patterns takes up to 640 bytes with 2–8 workers, 384 above that.
  One longer text still gets a tile. Short patterns have a separate budget because they
  can fit multiple patterns in one lane.
- On a two-lane CPU with one or two workers, retain the last small group of long patterns
  across tiles. Append copies of the first three patterns to each row so a four-lane
  load can cross the wrap. A later rectangle can use the unwrapped prefix of the same
  table. This costs a larger table covering all possible input bytes, so it only pays
  when several tiles are likely to reuse it. Storage survives between calls; the key
  identifying valid contents lives only for one worker in one launch.

The tiles partition the pairs:

- A word of one repeated byte uses the [closed form](algorithm.md#the-cpu-placement). For two
  such words, the earlier one in the partition is the pattern. Multiple workers with wide
  packs count matches by run so that leading runs write separate output rows. Narrow packs
  and a lone worker with many runs make one histogram per text.
- Patterns of at most 64 bytes share the lanes of independent registers. Several texts can
  reuse a tile's masks. Each text writes only its pairs with later patterns in the sorted list.
- Longer words form groups of up to four adjacent block counts. Within a group of size n,
  each text scans the next ⌊(n−1)/2⌋ patterns in circular order. For even n only the first
  half also compares the opposite word.
- Between groups, full packs of longer patterns scan the shorter texts. The rectangle left
  over turns around: the remaining long words become texts. This avoids dedicating a
  full register to a small remainder of long patterns.

Every pair therefore has one writer, even for equal lengths, duplicate words or a partial pack.
The writer uses the two original indices, not the positions in the sorted list.

## Several patterns in one lane

In decreasing length order, place each short pattern in the first 64-bit lane that fits it.
Leave two blank rows between neighbors. On the 72-word input the 30 nonuniform short patterns
fit in 16 lanes. Only the layout is shared between workers.

At each byte clear the positive vertical differences in the blank rows before the addition.
The match mask already has zeros there. In the first blank row, both addends are zero, so
a carry from the previous pattern stops. In the second, the sum is zero too. Both outgoing
horizontal bits are therefore zero, the required boundary condition for the next pattern.
The negative vertical differences need no masking on the way in. Count the final differences
only over the rows belonging to each pattern.

On an eight-lane machine those 16 lanes leave just two independent chains of column updates.
When a tile needs at most two registers and two texts have equal length, advance both texts
in the same loop. They share the match masks, but not the columns. With narrower SIMD the
same patterns already occupy more independent registers.

## Two ways to fill a register with long patterns

With eight 64-bit lanes, each of nine long words in a circular group owns four pairs. When
the words have equal length, two consecutive owners can advance together. For example, text
0 compares with patterns 1–4 and text 1 with patterns 2–5. The tile builds masks for five
patterns, not eight. Each update takes the first four lanes from the row for one text byte
and the last four from the next pattern position in the row for the other text byte.
The [active row bounds](algorithm.md#the-bounded-scan) apply to all eight lanes together.
A section covers up to 48 text positions, including a partial section at the end.

This gives four two-text tiles and one unpaired text. The same pairing applies to an odd
group that fits in this layout, from six to sixteen blocks per word on a CPU with at least
eight lanes. An unpaired half pack uses the other layout: each pattern is split into two
consecutive stripes. The lower lanes advance the first stripe at byte j. The upper lanes
advance the second stripe at byte j−2. Within each stripe,
the carry travels down successive registers. Only the carry between stripes crosses lanes.
A delay of two ticks lets the processor overlap independent columns.

Initially the second stripe gets no matches and a horizontal difference of zero. Its
ascending column stays unchanged. Two extra ticks flush the final text bytes through it.
Each extra tick also advances the first stripe, changing the sum of its vertical differences
by y−1, where y is the horizontal difference at the stripe boundary. The last two carries
still hold these differences. Adding 1−y for each tick undoes the change; the two stored
carry bits, [y ≤ 0] and [y = −1], sum to exactly 1−y.

## What changes on a two-lane CPU?

A four-lane alpaka pack spans **two** native registers. It holds four independent patterns,
not two stripes of two patterns. A section overlaps two adjacent text columns and updates
the active row bounds every 20 bytes, leaving at most one byte outside the bounded scan.
The ordinary loop over blocks also handles patterns taller than the fixed-size instances.

The narrow scan can profit from a tighter bound. Let *m* and *n* be the pattern and text
lengths, and *S(i,j) = i + j − distance(i,j)*. Completing a path from *(i,j)* by substitutions
and the necessary length change gives a total cost of at most *max(m + j, n + i) − S(i,j)*.
Probe a complete block near the diagonal leading to the final cell. Subtract the smallest
guaranteed improvement across the pack from the original upper bound *max(m,n)*. The wide
two-text scan keeps the original bound and avoids the extra population counts.

## Starting from the SIMD CPU form

[Route A1](../experiments/route_a1.cpp) adapts the single-thread SIMD scan to a team.
Workers build their own masks and pack short patterns into shared lanes. To compare with
[the original](../experiments/forms/patterns_across_lanes.cpp) and [Route B](../experiments/multicore.cpp),
replace the build command [below](#reproduce) with `LEV_COMPARE_ROUTES=1 bench/build.sh multicore`.
The entries are `alpaka` (A1), `alpaka-control` (A1 again), `patterns` and `route-b`.
Use `LEV_COMPARE_ROUTES=serial` with one worker for the serial executor.
For the standalone check, use `-DLEV_SOURCE=experiments/route_a1.cpp`.

[Run medians](../results/route-a1/compare.tsv), µs per list with OpenMP. Each round is the
median of three runs. The table takes the median over six rounds at the largest
team size on each machine and four otherwise. The 20-worker GB10 uses X925s first.
Clang 22.1.2 on Ryzen, 22.1.8 on i9 and GB10.

| CPU | Workers | Original, words | A1, words | A1 control | B, words | A1, letters | B, letters |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ryzen | 1 | 98.87 | 77.00 | 76.03 | 77.58 | 87.21 | 89.45 |
| Ryzen | 8 | 35.68 | 14.50 | 14.50 | 12.91 | 16.31 | 16.41 |
| Ryzen | 16 | 47.67 | 12.86 | 12.80 | 11.42 | 16.05 | 14.53 |
| i9 | 1 | 224.29 | 177.10 | 177.37 | 177.45 | 209.13 | 205.03 |
| i9 | 8 | 94.07 | 44.09 | 44.79 | 39.79 | 49.17 | 48.41 |
| i9 | 16 | 86.98 | 29.91 | 28.95 | 24.85 | 42.73 | 31.01 |
| GB10 | 1 | 259.70 | 239.12 | 239.10 | 257.47 | 294.90 | 319.10 |
| GB10 | 10 | 66.88 | 37.19 | 37.22 | 35.80 | 41.98 | 43.64 |
| GB10 | 20 | 94.96 | 31.14 | 31.28 | 34.94 | 37.60 | 42.18 |

On words, B wins on the x86 teams and ten X925s. A1 wins on the 20-core GB10 team.
In a separate i9 check, varying only the space reserved for benchmark entries
moved A1 between 26 and 30 µs at 16 workers without changing the winner.

## Reproduce

Use the [pinned sources and toolchain](reproduce.md). This comparison needs OpenMP,
alpaka, the `languages` input and C reference, and on AVX2 x86-64 the eliancode sources.
The example uses four available physical cores; choose the CPU numbers for the machine.

```bash
words=third_party/languages/levenshtein/levenshtein-words.txt
CC=clang-22 CXX=clang++-22 cmake -S . -B build/tiles -DCMAKE_BUILD_TYPE=Release \
    -DLEV_SOURCE=experiments/multicore.cpp -Dalpaka_DEP_OMP=ON
cmake --build build/tiles
OMP_NUM_THREADS=4 build/tiles/check "$words"

bench/build.sh multicore
OMP_NUM_THREADS=4 OMP_DYNAMIC=false OMP_PLACES=cores OMP_PROC_BIND=close \
    taskset -c 0-3 build/multicore/compare "$words"
```

On the GB10, the following gives the long first tiles to the X925 cores.
For the ordered sweep, take the first N places below and restrict the process to
exactly those CPUs. Use `OMP_DISPLAY_AFFINITY=true` without the word list to check
the binding separately from the timing.

```bash
places='{15},{16},{17},{18},{19},{5},{6},{7},{8},{9},{10},{11},{12},{13},{14},{0},{1},{2},{3},{4}'
OMP_NUM_THREADS=20 OMP_DYNAMIC=false OMP_PLACES="$places" OMP_PROC_BIND=close \
    taskset -c 0-19 build/multicore/compare "$words"
```

Without a word list, the driver runs only the boundary checks. The timed entries are
`alpaka` (the new source), `alpaka-control` (the same function), `patterns`
(the original CPU form with the same executor) and, where available, `eliancode`.
`LEV_ALPAKA_ONLY=1 bench/build.sh multicore` builds only the candidate and its control.

Each entry of each run gets a separate child process so that another entry's waiting workers
cannot take its cores. The driver prints the inherited CPU mask and verifies the size of a
fixed OpenMP team in a separate process. The thread count must fit the mask; eliancode gets
the same count. As in the [other races](method.md), each run has 51 timed passes, each preceded
by a warm-up. The timer includes allocation, preparation, scheduling, computation and result
writes. The driver checks every distance of every pass against the C reference. Report the
median of three run medians and the control on a quiet machine. Shared development runs
are not race results.

### Which comparisons isolate which change?

- **Executor.** One worker in this race still uses the OpenMP build. To compare with the
  [one-thread race](method.md), build that race twice, first with `bench/build.sh cpu`
  and then with `bench/build.sh cpu -DLEV_SOURCE=experiments/multicore.cpp`. Save each result before
  rebuilding and use the same physical core. Both builds use the serial executor.
- **SIMD work.** Packing fewer lanes need not save time if the processor runs out of
  independent columns. Compare unpacked patterns, guarded lanes alone and guarded lanes
  with text interleaving at the same worker count. Compare the random letters separately:
  the lengths stay fixed, but many more words need the general scan.
- **Core layout.** Give N workers N physical cores, excluding their SMT siblings, and
  stay within the CPU quota. On the two eight-core groups of the Ryzen, compare eight
  workers within each group and then four in each. Also measure nine and ten workers:
  for this list the [pinned eliancode scheduler](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_cpu.cpp#L475-L482)
  splits the nine longest words into five tasks at nine workers and nine tasks at ten.
  A change in the relative times alone does not establish a cache effect.
