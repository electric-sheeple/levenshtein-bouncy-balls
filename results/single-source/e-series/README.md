# E1–E3: which pairs, which positions, which edges?

These are independent experiments off D4 (`ebe4629`, called `final` here), not a new default.
Each branch contains one standalone solver and this comparison. The four combinations
are straight applications of the individual patches, without combination-specific tuning.

| Branch under `experiment/` | Solver commit | What it expresses |
| --- | --- | --- |
| `e1-pair-domain` | `fe25079` | A band [a,b) owns T(b) − T(a) pairs by later ranked endpoint. CPU pushes grouped rows, CUDA pulls ranks, hybrid takes the complement. |
| `e2-placement-map` | `25ccd68` | A position (stream, stage, owner) maps to a lane and back. Mask reads, predecessor routing and scoring use the same coordinates. |
| `e3-fragments` | `4ff80ee` | A rectangular sweep transforms left/top edges into right/bottom edges. The clock and edge transport are separate from the recurrence. |
| `e12`, `e13`, `e23`, `e123` | `6e79f4b`, `dc806a4`, `deacb41`, `1d9035a` | All two- and three-way combinations. |

**More explicit, not less private yet.** [Source counts](source.tsv) for `levenshtein.cpp`
exclude comments and blanks, count mixed lines once as in D3, and charge private paths
even inside shared helpers. D4 → E123: shared algorithm 344 → 390, setup 89 → 89,
CPU 226 → 231, GPU 110 → 108, hybrid-only 0 → 3. This includes CPU section slicing,
GPU nonzero band offsets and the hybrid complement, not the separate hybrid wrapper.
The two-line GPU reduction includes formatting. The next test is whether a position
can *derive* a fragment's active rows and score range, replacing independent index math.

## Exploratory 72-word list time (µs, lower is better)

| Target | D4 | Same function | E1 | E2 | E3 | E12 | E13 | E23 | E123 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ryzen 9950X3D / 1 | 73.61 | 73.62 | 73.68 | 73.56 | 73.55 | 73.72 | 73.56 | 73.50 | 73.70 |
| Ryzen / 16 | 11.81 | 11.68 | 11.87 | 11.99 | 11.51 | 11.85 | 11.68 | 11.88 | 11.81 |
| RTX 2000E Ada | 41.30 | 41.24 | 41.20 | 41.30 | 42.24 | 41.27 | 42.15 | 42.32 | 42.30 |
| i9-10980XE / 1 | 184.62 | 184.84 | 191.70 | 192.64 | 190.52 | 193.98 | 190.96 | 187.78 | 192.33 |
| i9 / 16 | 25.60 | 23.81 | 24.13 | 24.98 | 23.86 | 24.33 | 23.67 | 23.79 | 23.81 |
| TITAN RTX | 42.88 | 43.06 | 43.20 | 43.27 | 43.27 | 43.30 | 43.26 | 43.34 | 43.44 |
| GB10 / 1 X925 | 241.70 | 241.73 | 242.09 | 241.86 | 241.74 | 241.82 | 242.08 | 241.81 | 241.58 |
| GB10 / 20 | 29.47 | 35.54 | 28.62 | 28.78 | 28.53 | 28.64 | 28.61 | 28.56 | 28.62 |
| GB10 GPU | 35.52 | 35.42 | 35.86 | 35.78 | 35.98 | 35.44 | 35.68 | 35.68 | 35.71 |

Do not rank the i9 or GB10 teams: even duplicate controls diverged and some GB10 calls
stalled for milliseconds. The i9 serial E123 gap also vanished in a separate five-round
repeat (184.64 vs 184.54 µs). [Probes](probes.tsv) retain those rounds separately,
including one throttled i9 team round. No quiet-machine or hybrid timing claims.

## Effects that survive looking at the implementation

- **E1** changed reported GB10 registers/thread from 48 to 40 in every pairing, yet
  the standard list did not get faster. No kernel used stack or local storage.
- **E2** left the CUDA instruction encodings identical for all four matched pairs on
  Ada and TITAN, not GB10. On TITAN's short-heavy `spill` list E2 first looked 12.7%
  slower. In a separate binary changing only the pre-timing boundary check order
  (normal, swap E2 partners, swap, normal), E2 vs D4 was +10.1%, −3.3%, −2.8%, +8.7%.
  The timed loop stayed fixed. That is order sensitivity, not evidence against E2.
- **E3** increased Ada kernel size by 4,096 bytes alone and 3,968 with E1.
  All four E3 variants took about 2–2.5% longer than D4 on Ada words. TITAN registers
  rose from 50 to 52. **E2 + E3** reduced serial CPU object `.text` by 912 bytes on
  Ryzen and 944 on i9, versus 176 and 656 from adding the individual changes.
  The effect also appeared in OpenMP. This is a code size interaction, not a speedup.

[Builds](builds.tsv) fingerprints each source and the single CUDA kernel's encoded
instructions (including scheduling bits), not its host stub. CPU sizes are the primary
object `.text` only. Release Clang 22 native CPU, NVCC with GCC 15 host, SM 89/75/121.
[Timings](timings.tsv): each cell is the median of three run medians of 51 warmed,
reference-checked list calls in the repository comparison driver. The table above takes
the median of three rounds. Each input also runs with randomized letters, same lengths.
Single-round probes: `bands` (20 lengths, 65–2049), `circle35` (35 × 321), `spill`
(4 × 433, 65 × 33, 65 × 29). No hybrid in this matrix.

All eight sources passed serial, OpenMP and CUDA comparisons on all three systems.
E1 host geometry matched D4's 5,268,774 ordered CPU tiles across logical widths 2/4/8.
E123 matched D4's per-pair routes and scores on both standard inputs at 1/20 workers
on GB10 (including logical widths 4/8 and CUDA). Its three-way hybrid also passed
randomized, queue, long-pattern and changing-list checks and CUDA memcheck.
