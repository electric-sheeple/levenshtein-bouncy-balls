# E6: where to sample the frontier

[E5](../e5/README.md) shares the clipping rule. E6 (`c804b38`) also shares
**where to probe** and **how to tighten the bound**. On a CPU, the probe
reads a complete block boundary common to the SIMD pack. On a GPU it
reads a byte boundary on the seam between 1,024-row panels. No architecture
gate or extra seam storage.

For a multi-panel pattern of length m and text of length n ≥ m, let P be
the current score at row x, column n. Even a clipped path is a real path:

* **Endpoint** (`point`): delete the remaining rows. The bound P + m − x
  uses the existing reduction. Since P ≥ n − x it cannot beat n until
  halfway through the pattern, and can only move the left edge.
* **Aligned suffixes** (E6): probe at y = n − (m − x). From there, the
  two equal-length suffixes cost at most m − x substitutions. The bound is
  **P + sum(popcount(seam[y:end]))**: each horizontal difference +1, 0,
  −1 is encoded as 0, 1, 3. Beyond the live end all differences are +1.
  The warp rereads that suffix between two barriers and reduces it with
  the same bit tally used for run matches. Both bounds keep the best cap so far.

The probe is inside the seam: a cap cannot be smaller than n − m, so the
live end reaches at least y. At most ⌊m/2⌋ seam bytes follow y, even with
E5's nonretreating end. Their two-bit counts still fit a device length.

## Checked list times (µs, lower is better)

| List | GPU | E5 | Endpoint | E6 | E6 vs E5 |
| --- | --- | ---: | ---: | ---: | ---: |
| Standard, 72 words | RTX 2000E Ada | 41.20 | 40.87 | 40.79 | −1.0% |
| | TITAN RTX | 42.72 | 42.46 | 42.24 | −1.1% |
| | GB10 | 34.46 | 34.40 | 33.94 | −1.5% |
| Mixed heights, 10 words | Ada | 700.11 | 716.37 | 657.24 | −6.1% |
| | TITAN | 819.72 | 819.23 | 795.81 | −2.9% |
| | GB10 | 624.30 | 590.90 | 589.15 | −5.6% |
| Near copies, 4 × 4,097 bytes | Ada | 1,142.34 | 1,063.74 | 858.21 | −24.9% |
| | TITAN | 1,340.63 | 1,219.52 | 1,043.13 | −22.2% |
| | GB10 | 1,019.09 | 877.02 | 773.02 | −24.1% |
| Same lengths, random letters | Ada | 1,142.36 | 1,272.93 | 1,172.65 | +2.7% |
| | TITAN | 1,340.91 | 1,458.59 | 1,425.79 | +6.3% |
| | GB10 | 1,019.17 | 1,045.82 | 1,050.51 | +3.1% |

**Similarity matters, not just length.** On near copies the longest pair
goes from 16,511 scheduled warp ticks to 13,474 (endpoint) to 11,441 (E6).
On random letters it only drops to 15,928. Counting the probe, E6 reads
70,932 seam bytes on near copies but 100,563 on random letters; E5 reads
73,740 on either. These are [modeled ticks including drains and logical byte
counts](work.tsv), not hardware counters. Randomizing the mixed heights also
costs 3.1–6.7% versus E5.

**The standard list never crosses a panel.** An initial endpoint version
(`08276d6`) slowed it by 2.7–8.2%. Changing only the shuffle tree did not.
Specializing on the presence of a seam recovered that loss. The `wide`
control keeps the diagonal algorithm with a 64-bit running score: using
the native length instead saves 6% on Ada's tall lists. Gain arithmetic
stays wide. Registers E5 → E6: 48 → 71, 54 → 63, 48 → 48; no local or stack bytes.

This is **more shared policy, not less private code**. Same attribution as E5:
shared algorithm 438 → 449, CPU 232 → 231, GPU 118 → 129. Shared setup 89
and hybrid-only 3 are unchanged. The shared algorithm fraction excluding setup
is essentially flat (55.4% → 55.3%).

[Builds](builds.tsv) · [rounds](timings.tsv) · [all shapes and CPU results](summary.tsv)
· [precheck-order and team repeats](probes.tsv). Clang 22 native, NVCC with
GCC 15, SM 89/75/121. Each round is the median of three runs of 51 warmed
calls, checked pairwise against scalar Wagner–Fischer. Five standard rounds,
three mixed and near, one per other shape. Reported comparisons use the same
executable and a duplicate E5 control.

Standard serial times changed by less than 1%. The x86 CPU objects have
identical primary `.text`; one i9 team round hit the CPU quota. GB10 with
20 workers was noisy: 28.69 → 35.31 µs initially, **29.06 → 29.07 µs**
in five fresh repeats. Even the duplicate control stalled. Ten X925 cores
gave 33.49 → 33.58 µs. No clear CPU speed change.

On GB10 an independent clipped scalar oracle checked 111 adversarial pairs,
364 panel scores and all 32 lanes' intervals. E6 tightened 177 starts and
44 ends versus E5, scanning 998,398 instead of 1,159,172 text bytes.
33 intermediate scores differed from unrestricted scores; all finals matched.
The [new regression](../../../check.cpp) returns 9, but 10 if either the
whole correction or just its negative bit is dropped. All nine CPU/GPU
checks passed. The 5,542 instrumented CPU rectangles and outgoing masks
were unchanged at logical widths 2, 4 and 8.

## Replay

From a full checkout with [dependencies](../../../docs/reproduce.md#fetch-the-sources):

```bash
python3 results/single-source/e6/replay.py build/e6-src
CC=clang-22 CXX=clang++-22 cmake -S build/e6-src -B build/e6-bin -DCMAKE_BUILD_TYPE=Release \
  -DLEV_BACKEND=serial '-DLEV_COMPARE=e5;e6;point;wide' -DLEV_ALPAKA="$PWD/third_party/alpaka" \
  -DLEV_REFERENCE="$PWD/third_party/languages/levenshtein/c"
cmake --build build/e6-bin -j4
build/e6-bin/bin/compare build/e6-src/near.txt
```

Use a fresh build for OpenMP or CUDA with the [matching toolchain](../).
Substitute `seams.txt`, `shift.txt`, `equal2048.txt` or `equal2049.txt` for `near.txt`.
