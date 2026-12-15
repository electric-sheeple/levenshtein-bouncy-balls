# Multicore CPU experiment

[`multicore.cpp`](../multicore.cpp) is an independent CPU entry, not a replacement for the
[one-thread and GPU references](forms.md). It uses the same C interface, result order and
[bit update](algorithm.md#the-block-update). It has no thread pool of its own.
The build selects the alpaka executor. With one worker the same tiles run in sequence.

## Ryzen 9 9950X3D

On the 72-word input, the new entry took **12.2 µs on 16 physical cores**, versus 21.7 µs
for eliancode and 46.5 µs for the original CPU form with the OpenMP executor. The new entry
was faster than both at every thread count from 1 to 16, also on the random-letter input.
These results are for this processor and the placement below, not a claim about other CPUs.

[Run medians](../results/multicore/ryzen-9950x3d) in µs per list, Clang 22.1.2.
Each numbered file uses CPUs 0 through N−1, one thread per physical core. The table shows
the median of three run medians on the original words. The control calls the new entry again.

| Threads | New | Control | Original CPU form | eliancode |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 81.76 | 81.78 | 94.01 | 152.62 |
| 2 | 42.53 | 42.70 | 64.83 | 80.59 |
| 4 | 23.06 | 22.91 | 45.18 | 42.48 |
| 8 | 12.63 | 12.62 | 33.91 | 24.12 |
| 12 | 13.69 | 13.90 | 44.18 | 22.69 |
| 14 | 11.99 | 11.71 | 44.72 | 23.88 |
| 16 | 12.21 | 12.09 | 46.47 | 21.68 |

The smallest median was at 14 threads, but its lead over 16 was smaller than its gap to the
control. A repeat gave 13.18 µs at 14 and 12.07 µs at 16. The fastest eliancode median in
the original sweep was 20.04 µs at 13 threads.

**Placement matters.** CPUs 0–7 share one L3 cache and 8–15 another. Eight workers on either
group took 12.63 and 12.67 µs respectively. Four on each group took 17.02 µs with the same
binary and thread count. This locates a penalty at the level of worker placement; it does
not isolate the cost of the task counter, output writes or the OpenMP barrier. Even with
the process restricted to CPUs 0–15, leaving workers unbound gave 38.74 µs at 16 threads
and 46.21 µs for the control. Use the binding settings in [Reproduce](#reproduce).

### Changes to the algorithm

The `*-steps.tsv` files compare revisions of `multicore.cpp` built with the same flags
and timed in separate processes by the same driver. These are separate runs from the table
above. Each row includes the preceding changes.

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
The host reverses every other group of as many tiles as there are workers. This can separate
similar jobs that straddle two groups without sorting the tiles by an estimated cost. The
groups impose no barrier: workers always claim the next available tile.

Each tile builds its own match masks. There is no global alphabet, table construction barrier
or result merge. A worker retains scratch space, but rebuilds every mask it reads from the current
input. For a compact range of text bytes on a wide SIMD machine, a comparison of 64 pattern
bytes produces a whole mask with `SimdMask::toBits()`. Otherwise the worker sets one bit per byte.

The tiles partition the pairs:

- A word of one repeated byte uses the [closed form](algorithm.md#the-cpu-placement). For two
  such words, the earlier one in the partition is the pattern. Wide packs count matches by run
  so that leading runs write separate output rows. Narrow packs make one histogram per text.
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

On a narrow CPU, the regular long-pattern scan uses the same active row bounds as the
two-text scan, with the upper bound max(m,n). It overlaps five text columns inside a section.
The ordinary loop over blocks also handles patterns taller than the fixed-size instances.

## Reproduce

Use the [pinned sources and toolchain](reproduce.md). This comparison needs OpenMP,
alpaka, the `languages` input and C reference, and on AVX2 x86-64 the eliancode sources.
The example uses four available physical cores; choose the CPU numbers for the machine.

```bash
words=third_party/languages/levenshtein/levenshtein-words.txt
CC=clang-22 CXX=clang++-22 cmake -S . -B build/tiles -DCMAKE_BUILD_TYPE=Release \
    -DLEV_SOURCE=multicore.cpp -Dalpaka_DEP_OMP=ON
cmake --build build/tiles
OMP_NUM_THREADS=4 build/tiles/check "$words"

bench/build.sh multicore
OMP_NUM_THREADS=4 OMP_DYNAMIC=false OMP_PLACES=cores OMP_PROC_BIND=close \
    taskset -c 0-3 build/multicore/compare "$words"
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
  and then with `bench/build.sh cpu -DLEV_SOURCE=multicore.cpp`. Save each result before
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
