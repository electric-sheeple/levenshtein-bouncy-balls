# Can we share ownership without sharing every scheduling decision?

**Exploratory; no default changes.** Separate which pairs belong together
from how to visit them. Extending a prefix of length a by n words adds
T(n) + a × n pairs. Both GPU bands have this shape. Only the local triangle
changes: T(n) cooperative pairs for long words, or max(n−1, 0) broadcast
rows for short words. No synthetic first row, no division to decode a short
strip. The same formula gives the launch size.

A CPU group faces the rest of the list in the opposite direction. Its local
triangle also fits a circle: each owner gets its next floor(n/2) neighbours,
with opposite pairs assigned only to the first half. A warp inverts one rank;
a CPU can instead visit the owners directly. **Don't force the same batching.**
CPU full packs face the entire suffix, while a partial pack swaps the axes
and groups its partners by height. The GPU cross rectangle stays pairwise.

| Probe | Change | Solver lines | Shared incl. setup |
|---|---|---:|---:|
| [base](https://github.com/electric-sheeple/levenshtein-bouncy-balls/tree/7503dafd615b4bb5c55772fdb809a436c0eaf2fa) | Training solver | 975 | 57.64% |
| [band](https://github.com/electric-sheeple/levenshtein-bouncy-balls/commit/6b6f01b925aa7f7eeea155baddac692a8fbf21fc) | One band decoder, CPU still takes a whole row by its first rank | 977 | 58.14% |
| [direct](https://github.com/electric-sheeple/levenshtein-bouncy-balls/commit/3c804d0c98d398521b0cc9463481c227e2e3a5aa) | Share circular rows, skip rank decoding on CPU | 973 | 56.42% |
| [readable](https://github.com/electric-sheeple/levenshtein-bouncy-balls/commit/8fc0e526ec4b4706e2a0da13a17ed81ca015f2fe) | On direct: separate packing, grouping and a word/byte budget | 989 | 55.51% |
| [named](https://github.com/electric-sheeple/levenshtein-bouncy-balls/commit/b186b28c6ad6942b9b71271d4b0b2c6d0fc27b9d) | On direct: extract just the two generators (i9 serial control) | 980 | 56.02% |

[F counting convention](../f/): same attribution outside the changed regions.
Charge the whole packs and warps namespaces to their respective backends.
In Band, replace the three GPU-only lines of base by lines 432–433 and
435–436 in band, or the code in 413–434 in direct and its derivatives.
The latter decoder is no longer used for serial or OpenMP. Fewer total
lines need not improve sharing.

## Why not reject readable?

On i9 serial, 256 short words, readable initially looked **11.74%** slower.
But band, with the **same CPU object .text** as base, looked 7.54% slower.
[Relinking the very same libraries](link.tsv) while keeping driver call order
fixed moved band from +7.67% to −4.40% in two repeats with different link
orders. One [solver per executable](single.tsv) left readable at +4.53%.

All five i9 objects have the same [54,038 bytes of Tile::scan](scanbytes.tsv)
before relocation. Insert 0, 16, 32 or 48 unexecuted bytes before each solver
archive at link time. Compare at the **observed** scan address modulo 64
([builds](placement.tsv)), not equal padding. Times in µs:

| Offset | Standard base | Standard readable | Short 256 base | Short 256 readable |
|---:|---:|---:|---:|---:|
| 0 | 176.05 | 173.82 | 145.71 | 146.16 |
| 16 | 172.97 | 171.47 | 141.98 | 141.39 |
| 32 | 174.34 | 175.15 | 138.91 | 140.69 |
| 48 | 174.25 | 173.36 | 132.82 | 130.87 |

The short-list spread **within the same readable object** is 11.69% of its
minimum. At matched offsets, the difference between sources is at most 1.47%
in either direction. This tests placement, not why a particular address
wins: **other code moved too**. No solver alignment rule follows from it.

## Recheck

[Run medians](timings.tsv) from the stock [checked driver](../../../bench/compare.cpp),
51 warmed calls per row. Release Clang 22 native or NVCC 13; [fingerprints](builds.tsv)
are primary CPU object .text or device instructions. Matched: three processes
per [training list](../i-training/team/inputs.tsv), both transforms, serial,
OpenMP (16/16/10 big) and CUDA (Ada/TITAN/GB10). On standard words all three
variants were within 0.71% of base on each GPU. No claim of a speedup.
Use the [same CPU affinities](../i-training/team/) as training (cores 0, 0,
18 serial and 0, 0, 14 for CUDA host threads, respectively).

Only i9 serial for link (three processes per order), single, helpers and
placement (four rounds each). Single runs base, band, direct and readable
separately. Helpers compares base to named; placement compares base to readable.
Layout identifies link order or scan offset;
order is the standalone invocation position. Each control repeats the same
entry. Take the median of each process's three run medians, then the median
over processes. Omit whole comparisons with quota throttling; report blanks
below two clean processes. Only i9 OpenMP short 1024 fell below quota.
No holdout inputs.

From the root after fetching the review branches:

```sh
p=results/single-source/i-ownership
mkdir -p build
git show 7503daf:levenshtein.cpp > build/base.cpp
git show 8fc0e52:levenshtein.cpp > build/readable.cpp
python3 "$p/summarize.py" > build/summary.tsv
bash "$p/verify.sh" build/readable.cpp
bash "$p/placement.sh" build/base.cpp build/readable.cpp  # Linux/ELF, Clang 22
```

The [ownership check](ownership.cpp) compares device rank order on the host
and counts actual CPU stores by caller ID, including omitted hybrid bands.
1,918 schedules per logical SIMD width (2, 4, 8); 651,386 single stores and
68,257 excluded pairs each. Width 4 uses one pack, prefix ordering, bounded
jobs and no trimming. Also checked the real hybrid build on GB10.
