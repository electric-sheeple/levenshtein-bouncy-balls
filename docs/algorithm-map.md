# Four ways to divide the same edit matrix

[Open the classic interactive map](https://electric-sheeple.github.io/levenshtein-bouncy-balls/classic/).
Select a route or a hardware component, then step through the example. The decision IDs below
also work in the site's decision index. This page records the original four routes.
The [fifth route, MyersPacked](https://electric-sheeple.github.io/levenshtein-bouncy-balls/classic/#explorer?route=mp),
uses a validated plan; the [new comparison](../results/myers-packed/) measures all five
with changed and identical warm-up lists.

The [72 benchmark words](method.md#inputs) give us two kinds of parallel work. **Pairs are independent.** Within a pair,
every cell needs the scores to its left, above and diagonally above-left. We can advance
many pairs together, or stagger work on one pair so those scores arrive in time.

**A1 and B** are fastest on the CPUs we tested. They usually put different pairs in the lanes.
**A2** is fastest on all three GPUs. It gives each warp one pair. **C** also moves diagonally,
but passes edges of numeric tiles instead of bit carries.

[![Four routes from pairs to distances. At tick t, A1 advances patterns together, B can stagger two stripes by two ticks, and A2 and C stagger successive blocks or strips by one tick.](../media/algorithm-map.svg)](../media/algorithm-map.svg)

Read **one row** left to right. A ball marks the column being updated, not elapsed time.
A lane is a position in a CPU vector or a thread in a GPU warp. A *pattern* supplies rows,
a *text* supplies columns. B can use the A1 layout too; its row shows how it fills otherwise
idle lanes. A2 tests for the shortcut inside a job, not before launch.
A *pack* groups lanes that advance together. A *panel* covers the rows they can process
before saving a boundary and making another pass over the text.

## Where each route works best

Time in **µs for all 2,556 pairs**, lower is better. These are [matched runs][race] on the
benchmark words, including preparation, transfers and result writes. CPU counts are OpenMP
workers, even at one. [`final`][final] is the existing standalone program, not a fifth experiment.

| Target | Workers | [A1 · text][a1] | [B · pair tiles][b] | [A2 · blocks][a2] | [C · numeric tiles][c] | [`final`][final] |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Ryzen 9 9950X3D | 1 | **74.00** | **74.12** | 304.76 | 433.48 | 95.11 |
| | 8 | 14.10 | **12.51** | 56.73 | 65.63 | 34.70 |
| | 16 | 12.55 | **11.12** | 47.27 | 53.00 | 47.37 |
| Core i9-10980XE | 1 | **177.75** | **176.82** | 641.09 | 1,766.49 | 222.41 |
| | 8 | 38.77 | **34.34** | 123.24 | 277.69 | 94.36 |
| | 16 | 26.71 | **24.87** | 80.85 | 178.94 | 86.54 |
| GB10 · X925 | 1 | **238.53** | 257.47 | 643.04 | 1,097.87 | 259.63 |
| | 10 | 37.31 | **35.86** | 92.08 | 139.60 | 67.02 |
| GB10 · X925 first, then A725 | 20 | **31.12** | 34.67 | 88.13 | 127.12 | 96.02 |
| RTX 2000E Ada | GPU | — | — | **44.51** | 144.06 | 68.76 |
| TITAN RTX | GPU | — | — | **48.71** | 152.33 | 67.52 |
| GB10 | GPU | — | — | **39.34** | 130.26 | 44.58 |

- **Bold** includes practical ties on one x86 worker. A1 and B differ by less than 1% there.
  On ten X925s the order **reverses** with random letters of the same lengths: A1 42.13, B 43.55.
- A2 shares **53%** of its source across CPU and GPU, up from 15% for `final`.
  On the CPUs it still takes **2.6–4.5×** the time of the faster of A1 and B.
- C beats its [tiled starting point](forms.md#route-c-numeric-tiles), but not A2. C takes
  1.12× A2's time on 16 Ryzen workers, 2.21× on 16 i9 workers and 3.13–3.31× on the GPUs.
  Those ratios include scheduling, layout and arithmetic; they do **not** isolate the cost of a cell update.
- [Method](method.md): median of three run medians (51 passes each), then median across rounds.
  Three CPU rounds (twelve on Ryzen 16), two CUDA. The largest difference from the duplicate
  C control was 2.0% on words, 2.6% on letters. This is a noise check, not an error bar for every route.

## Decision table

**Before → after** gives µs/list from the linked comparison, not a change to the race table.
A **bundle** changes several policies together. **Work** describes a count or dependency
without an isolated timing. Other rows compare settings of one knob. Savings do not add.
Ryzen/16 means 16 workers. **CPU** means one source for one worker and a team; **shared**
means CPU and GPU within a route. See [code counts](#how-much-code-is-shared).

### P · Choose the pairs and their orientation

| Concept | Choices and values | Where it pays · effect | Code that differs |
| --- | --- | --- | --- |
| P1 · Repeated byte | Scan, or count occurrences of the repeated byte in the other word. Subtract the usable hits (at most the run length) from the longer length. | 26 runs skip **1,521** matrices. [A2, off → on][a2-probes]: Ada 63.2 → 43.7, TITAN 48.9 → 44.5, GB10 GPU 42.5 → 36.6. Little change on letters. | A2 shared early return (11 lines); C shared host histogram; A1/B CPU, see R2. |
| P2 · No common byte | A1 can reject a whole band by byte range. C intersects two 256-bit sets per pair; an empty intersection gives the longer length. | **Work:** C removes another 86 pairs after P1. Only 949 remain, but they still contain 35.47 million of 44.24 million cells. | [A1][a1] band test vs [C][c] shared word metadata and pair test. |
| P3 · Which word is the pattern? | A2 CPU: swap if the longer word exceeds 512 bytes, or always keep the longer pattern for a shorter scan. GPU: swap above 1,024 bytes. | [Swap → keep][a2-probes] wins despite extra panel boundaries. One worker: Ryzen 573 → 307, i9 1,155 → 648, X925 1,083 → 706. | One shared selection in `Compare`; same scan. |

**Follow the nine 750-byte words.** Their 36 pairs account for 20,250,000 cells:
**57%** of C's remaining matrix area before padding, not 57% of the time.

- A1 and B give each word the next four partners around a circle. Two such owners fill eight lanes.
- A2 needs 12 blocks of 64 rows on CPU (two panels), or 24 blocks of 32 on GPU (one panel).
- C on GPU gives each pair a whole block: 125 threads each take six rows, three have no rows.

### J · Give work to workers

| Concept | Choices and values | Where it pays · effect | Code that differs |
| --- | --- | --- | --- |
| J1 · Owner | A1 starts with a text and usually groups patterns of equal height. B lists tiles of pairs, grouping up to four adjacent heights. Within a multiblock group each text owns the next half in circular order. | **Bundle:** [original CPU form → A1][a1-runs] on Ryzen/16: 47.67 → 12.86. B goes further there; A1 wins on GB10/20. Not a test of ownership alone. | Separate CPU planners: [A1 `Work`][a1] vs [B `Tile`][b]. Both claim more work after the first job. |
| J2 · Split a text job | A1 keeps short and multiblock scans together until twice the worker count exceeds the number of multiblock texts. | **Work:** 16 such texts here. At 8 workers A1 keeps them together, at 10 or 16 it exposes 16 extra queue slots. Not all slots have equal work. | CPU `separate` test and band selection, same scan. |
| J3 · Rectangle size | Between groups, A1 can split the tallest band by pack when workers outnumber multiblock texts. B caps a full pack at ∞ / 640 / 384 text bytes for 1 / 2–8 / >8 workers; one long text always fits. | **Work:** larger jobs reuse masks; smaller ones leave more jobs to claim. B reverses a leftover rectangle; A1 can turn one trailing pattern into a text. | CPU: B changes a budget. A1 adds rectangle dispatch and a 12-line `fold` helper. |
| J4 · Pair scheduling | Contiguous ranks → dynamic claims. The first 36 ranks are the largest squares. | [Original one-lane CPU warp][start]: Ryzen/16: 1,838 → 275, i9/16: 3,696 → 547, X925/10: 2,270 → 473. Not a speedup on top of current A2. | One OpenMP schedule setting, no scan change. |
| J5 · Claim size | A2 CPU: cap strided jobs at 4,096 → 96. C CPU: fixed stride → dynamic batches. | [A2][a2-probes] Ryzen/8: 86 → 57, i9/8: 216 → 128, X925/10: 188 → 99; **i9/1: 622 → 648**. [C][c-probes] Ryzen/16: 62 → 54, Ryzen/1: 440 → 440. | A2 constant; C CPU loop increment and work counter. |
| J6 · Placement | B: keep eight workers together or split 4+4; on GB10 vary which cores get first jobs. | [Same binary][affinity]: Ryzen/8 split 16.10 → 12.52 or 12.26 within one group. GB10/20, CPU number order → X925 first: 45.22 → 34.99. | Binding only. No source change. |
| J7 · GPU indexing | A2: derive warp rank in a general block → use block index directly, **one warp either way**. | [Ada][a2-probes] 57.1 → 43.7, TITAN 46.8 → 44.5, GB10 38.5 → 36.6. [Varying warp count](tuning.md#warps-of-a-thread-block-on-a-gpu) was a different experiment on `final`. | Shared slot calculation; GPU launch fixes one warp. |

### L · Decide what moves together

| Concept | Choices and values | Where it pays · effect | Code that differs |
| --- | --- | --- | --- |
| L1 · Short patterns | One pattern per 64-bit lane → first fit, longest first, with two blank rows to stop carries. 30 short patterns fit in 16 lanes. | [B revisions][steps], Ryzen/1: 104.46 → 101.49, Ryzen/16: 15.87 → 15.20; [letters at 16](../results/multicore/ryzen-9950x3d/16-steps.tsv) go 19.19 → 19.97. | A1/B CPU layout, live-row mask and score extraction. |
| L2 · Independent texts | B advances one → two equal-length texts when the short patterns occupy at most two logical packs. Both texts read the same masks. | [B][steps], Ryzen/1: 101.49 → 93.83, Ryzen/8: 15.20 → 14.18, **Ryzen/16: 15.20 → 16.00**. | CPU loop with independent columns, shared masks. |
| L3 · Long half packs | Two owners can each fill half a pack. B can instead split a pattern into two stripes at bytes t and t−2. On two-lane CPUs B uses four independent logical lanes. | **Bundle:** [pairing long scans **and** alternating tile order][steps] took Ryzen/16 from 16.00 → 12.38. The cost of the stripe alone is unknown. | Both have CPU pairing; [B's stripe](multicore.md#two-ways-to-fill-a-register-with-long-patterns) also needs carry transfer and drain correction. |
| L4 · One pair across lanes | A2: lane k advances block k at byte t−k. CPU panel: up to 8 logical lanes; GPU: 32. | [4 → 8 CPU lanes][a2-probes] Ryzen/1: 358 → 307, X925/1: 818 → 706, **i9/1: 633 → 648**. More lanes also change panel capacity. | CPU pack width and tail dispatch; GPU warp size. |
| L5 · Overlap wavefronts | A2 CPU: one → up to two scans of equal text length and pattern block count. Hold mask method fixed. | [Native][width]: delayed masks, Ryzen/1: 428 → 307, i9/1: 681 → 643. Lookups, X925/1: 649 → 625 but **X925/10: 91.6 → 95.6**. | CPU rank grouping and pairing branch; one templated panel loop. |
| L6 · Pairs per vector | C: with L byte lanes, interleave P pairs, L/P strips each. Cap P at 4 if both words exceed 128 bytes, 32 if only one does, else use L. | [Ryzen/16][c-probes]: one pair per lane 411, always four pairs 59, **adaptive 54**. On one worker 896 / 545 / **440**. Removing the 3× length guard costs 54 → 78 at 16. | CPU batch builder selects a `panel<P>` instance. |
| L7 · Pairs per GPU block | C: four warps × one pair for shorter length ≤256; otherwise all 128 threads cooperate on one pair. | [Ada][c-probes]: **bundle**, block for every pair → mixed 444 → 144. Moving just the cutoff 128 → 256: 190 → 144. | GPU dispatch and two edge exchanges: warp shuffle vs shared memory and barriers. |

### U · Update the matrix, then R · return the scores

| Concept | Choices and values | Where it pays · effect | Code that differs |
| --- | --- | --- | --- |
| U1 · State | [Myers](algorithm.md#the-block-update): keep ±1 difference bits, one row per bit. [C][c]: update numeric scores S = i + j − distance, with gains 0 / 1 / 2 for gap / substitution / match. | **Work:** Myers updates 32 or 64 rows per block; C visits individual cells inside a tile. No matched test changes just the recurrence. | A2 shares `advance`. C shares tile traversal; CPU rebases byte scores at each corner, GPU keeps absolute 32-bit scores. |
| U2 · Rows per block | A2 CPU: 32 → 64 bits, also doubling panel span. GPU uses 32. | [One worker][a2-probes]: Ryzen 426 → 307, i9 839 → 648, X925 1,236 → 706. | Shared type choice, same bit update. |
| U3 · Match masks | A1/B build byte-indexed tables per worker. A2 intersects one of 16 low-nibble masks with one of 16 high-nibble masks. C compares bytes directly. | **Work:** A2 stores 32 rather than 256 masks per block, needs two reads and an AND. CPU prepares once per word, GPU per pair and panel. Not a measured 8× time saving. | A2 shared mask format; CPU and GPU builders have different lifetimes and layouts. |
| U4 · Build a mask | Set a bit per byte, or compare 64 pattern bytes at once. For multiblock patterns on ≥8 native lanes, A1 tests the pattern's byte span, B the texts' span (max − min < 64). | **Work:** the vector path needs one comparison per candidate byte value per chunk. B also clips the range against the patterns when the span is ≥32. No isolated winner. | CPU [A1 `mark_blocks`][a1] vs [B `masks`][b]; scalar fallback in both. |
| U5 · Feed a diagonal | A2 CPU: look up a different byte per lane → load a vector and delay each lane's mask. Up to two scans in both. | [Native, one worker][width]: Ryzen 356 → 307, i9 886 → 643, **X925 625 → 642**. Even at fixed 256-bit adds the [Ryzen preference flips](forms.md#width-or-architecture) with the register allocation limit. | CPU `Diagonal` and unrolled loop; direct lookup still finishes the tail. |
| U6 · Skip blocks | Full scan vs [active row bounds](algorithm.md#the-bounded-scan). A1 at 6–20 blocks: refresh every 48 bytes for ≥8 lanes, 20 otherwise. B at 6–16 blocks: 48 for paired scans, 20 on CPUs with ≤2 native lanes. | **Work:** a block can retire only if all lanes exclude it. One lane needing more rows keeps those rows active for the whole pack. | CPU section and bound logic; A2 and C have no such pruning. |
| U7 · Tile shape | C CPU: 8×4 cells. GPU warp: 1/2/4/8 rows × 2 columns through shorter lengths 32/64/128/256. GPU block: 6×1. | [Ryzen][c-probes] 4×4 → 8×4: 475 → 440 on one, 54.2 → 53.8 at 16 (inconclusive). Ada block 8×1 → 6×1: 158 → 144. | Shared tile template, backend-specific sizes. |
| U8 · Leave a panel | A2 passes two carry bits per text byte in a byte buffer. C GPU uses a scratch row only above 768 rows. | [C on Ada][c-probes]: always compile the general path → specialize single-panel blocks, 164 → 144. **No pair here exceeds 750 rows**; this does not measure scratch traffic. | A2 shared panel loop; C GPU adds a dispatch and a template instance. |
| R1 · Recover distance | Myers: text length plus the sum of vertical differences in the last column. C: subtract the bottom-right score S from the sum of lengths. | **Work:** A2 reduces block counts across a warp or sums them on CPU. C reads a final GPU score or accumulates CPU increments along the bottom edge. | Backend-specific reductions; no full matrix needed. |
| R2 · Result owner | Preserve original (i,j) slots. For runs, histogram up to four texts per job or give wide teams whole run rows (up to four in A1 if ≤64 runs; three in B). | **Work:** one writer per pair, no merge. Histograms reuse counts; assigning runs can separate output rows when runs lead the list. No isolated race result. | CPU team branch in A1/B. A2 recovers original indices; C carries a destination per pair. |

[A2 probes][a2-probes] use an earlier CPU baseline (`delay`) and an earlier one-warp GPU build
(`a2`). The [width sweep][width] separates L5 from U5. A2 defaults to delayed masks and
up to two scans if eight 64-bit blocks fit one native vector (Ryzen, i9); otherwise lookups
and one scan (X925). This is a heuristic, not a rule about instruction sets.
[C probes][c-probes] are Ryzen/Ada only. Other machines ran C unchanged.
[Build and compare the routes](../experiments/README.md).

## How much code is shared?

These are **observed** nonblank, noncomment source lines, not minimum costs. Columns partition
each file by use, not by which compiler parses a line. A dash means **no GPU implementation**,
not that the CPU code is impossible to reuse. There is no separate single-worker solver.

| Source | CPU + GPU | CPU, one and team | Serial build only | OpenMP build only | GPU only | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [A1][a1] | — | 617 | 0 | 0 | — | 617 |
| [B][b] | — | 546 | 0 | 0 | — | 546 |
| [A2][a2] | 247 | 159 | 0 | 3 | 57 | 466 |
| [C][c] | 115 | 120 | 0 | 0 | 120 | 355 |
| [`final`](algorithm.md#size) | 94 | 370 | 0 | 0 | 156 | 620 |

Build selection and worker-count selection are different. A2's three OpenMP lines are the
schedule setting and its guards, present even with **one** OpenMP worker. B's rectangle budget
is one expression. A1's wide-team run path has 19 lines in `occurrences` and the `by_run` arm,
compiled into the same CPU source. A2's delayed masks use 35 CPU lines for `Diagonal`, its field
and the delayed loop, not a second solver. No comparison proves all those lines necessary.

**Questions for the hardware map:** Why does U5 reverse on one CPU at fixed arithmetic width?
Why does changing the worker order matter in J6? Can L6 keep more independent jobs
without increasing padding? The measurements locate these questions; they do not isolate
register pressure, cache traffic or memory bandwidth across machines.

[a1]: ../experiments/route_a1.cpp
[b]: ../experiments/multicore.cpp
[a2]: ../experiments/route_a2.cpp
[c]: ../experiments/route_c.cpp
[final]: ../levenshtein.cpp
[race]: ../results/route-c/compare.tsv
[a1-runs]: ../results/route-a1/compare.tsv
[steps]: multicore.md#what-changed-between-revisions
[affinity]: multicore.md#results-on-three-cpus
[start]: ../results/route-a2/start.tsv
[a2-probes]: ../results/route-a2/choices.tsv
[width]: ../results/route-a2/width.tsv
[c-probes]: ../results/route-c/choices.tsv

## Updating the explorers

The site is static. Serve it with `python3 -m http.server --directory docs`; no build or
external services are needed. GitHub Pages publishes the selected branch’s `/docs` folder.

The [current map](index.html) follows one E7 [solver snapshot](map/levenshtein.cpp).
[Instrumented captures](map/captures.json) drive the path for every pair in the
eight examples, independently of benchmark timings. See the [capture instructions](../bench/solver_trace/README.md).
Run `node bench/solver_trace/check.mjs` and `node bench/test_solver_map.mjs` (Node 22.7+)
to check captured paths and playback against scalar edit distance.
Run `python3 bench/solver_map.py --check` to verify the source and timings.
The latter works offline; only `--refresh` needs the E7 history.

For [Classic](classic/index.html), run `python3 bench/map_data.py` after changing the checked-in measurements.
`python3 bench/map_data.py --check` verifies the published JSON. Keep the source revision
and line links in [the viewer](classic/map/app.js) and [decision index](classic/map/choices.js) in sync with
the data. The [MyersPacked mappings](classic/map/packed.js) describe the pinned PR source. Its
[author's report](classic/map/notes.js) stays separate from our matched timings in both warm-up modes.
