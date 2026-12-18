# E5: the same pruning bound in two directions

E5 (`87f2b62`) advances a rectangle along one axis and keeps a live interval on
the other. At prefix (x,y) let gain = x+y−distance(x,y). For lengths a,b the
cost through that point is at least **max(b−a+2x, a−b+2y) − gain**: add the
length difference of the remaining suffixes to the prefix distance.
`Corridor` inverts this bound; `Frontier::walk` advances the live interval.

- CPU: advance along text, measure gain at pattern-block boundaries. The same
  5,542 rectangles and outgoing masks as [E4](../e4/README.md) at logical SIMD
  widths 2/4/8, including 4,492 partial-height sweeps.
- CUDA: advance down pattern panels. Gain ≤ 2 min(x,y) needs no reduction.
  For m pattern rows and n text bytes (m ≤ n on multi-panel pairs), a panel
  [r,q) needs only [max(0,r−⌊m/2⌋), min(n,q+n−⌈m/2⌉)). Read just the overlap
  with the previous panel, extend missing differences by +1, mask pre-start
  matches and leave the one-panel loop alone.

This shares a decision, not just a loop. It does **not** reduce private code:
E4 → E5 shared algorithm 410 → 438, setup 89 → 89, CPU 232 → 232, GPU 110 → 118,
hybrid-only 3 → 3. Same nonblank, noncomment attribution as E4, excluding the wrapper.

## Matched list time (µs, lower is better)

| Workload | Target | E4 | E4 again | Full-width frontier | E5 | E5 vs E4 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 72 words | Ryzen 9950X3D / 1 | 73.29 | 73.31 | 73.72 | 73.59 | +0.41% |
| | Ryzen / 16 | 11.77 | 11.70 | 11.75 | 11.72 | −0.42% |
| | RTX 2000E Ada | 41.36 | 41.30 | 43.64 | 41.09 | −0.66% |
| | i9-10980XE / 1 | 180.27 | 181.38 | 181.89 | 183.03 | +1.54% |
| | i9 / 16 | 23.89 | 23.71 | 23.83 | 23.75 | −0.59% |
| | TITAN RTX | 43.76 | 43.80 | 42.25 | 42.46 | −2.96% |
| | GB10 / 1 X925 | 241.74 | 241.38 | 241.82 | 241.86 | +0.05% |
| | GB10 / 20 (repeat) | 29.01 | 28.77 | 28.82 | 28.85 | −0.55% |
| | GB10 GPU | 34.22 | 34.21 | 34.56 | 34.58 | +1.03% |
| 10 tall words | Ada | 851.33 | 851.27 | 886.61 | 701.15 | −17.64% |
| | TITAN | 1050.90 | 1050.89 | 1048.70 | 809.24 | −23.00% |
| | GB10 GPU | 771.74 | 771.82 | 810.77 | 624.26 | −19.11% |

**The standard list never crosses a GPU panel.** Its longest word has 750 bytes;
do not attribute timing shifts there to skipped columns. The `frame` control uses
the new traversal without clipping. Its CPU object `.text` matches E5 byte for byte.
The GB10 team initially stalled for milliseconds even on duplicate controls; the
table uses five separate repeats. Small team differences are inconclusive.

On `seams` (1,025–3,105 bytes), all 45 pairs cross panels. Scheduled warp ticks
including drains fell 8.8% overall, but 20.5% for the longest pair (12,513 → 9,952).
These are schedule counts, not hardware counters. The [probes](probes.tsv) show why
length matters: four 2,048-byte words skip nothing (Ada +2.3%); at 2,049 bytes,
the mostly empty third panel can skip 1,024 columns (Ada −13.4%, TITAN −19.1%,
GB10 −15.0%). Reversing the pre-timing checks preserved all three tall-list wins.

[Builds](builds.tsv), [rounds](timings.tsv), [summary including E123](summary.tsv).
Clang 22 native, NVCC with GCC 15, SM 89/75/121. Each round is the median of
three runs of 51 warmed, reference-checked list calls. Five standard rounds,
three for `near9` and `seams`, one for each other shape, each repeated with random
letters. All nine targets passed. On GB10, 400,705 live and 201,771 untouched seam
bytes matched a scalar clipped oracle. 27 of 199 panel scores differed from the
unrestricted prefix; every final distance matched unrestricted Wagner–Fischer.

[Replay](replay.py) from a full checkout with [dependencies](../../../docs/reproduce.md#fetch-the-sources):

```bash
python3 results/single-source/e5/replay.py build/e5-src
CC=clang-22 CXX=clang++-22 cmake -S build/e5-src -B build/e5-bin -DCMAKE_BUILD_TYPE=Release \
  -DLEV_BACKEND=serial '-DLEV_COMPARE=e4;e5;frame;e123' -DLEV_ALPAKA="$PWD/third_party/alpaka" \
  -DLEV_REFERENCE="$PWD/third_party/languages/levenshtein/c"
cmake --build build/e5-bin -j4
build/e5-bin/bin/compare build/e5-src/near9.txt
```

Use a fresh build for OpenMP or CUDA with the [matching toolchain](../).
Substitute the standard list, `seams.txt` or `equal2049.txt` for `near9.txt`.
