# F · One text map and one drain bound

[Solver 77beea9](../../../levenshtein.cpp) uses the same strided view to pick
a partner, read its bytes and route its score. The last occupied stage determines
both the sweep drain and active inter-word padding. No policy change. See the
[decision inventory](decisions.tsv) for exposed, derived and diagnostic choices.

**This removes two duplicated decisions, not device-private lines.**
[Source audit](source.tsv): from E12 to F, shared algorithm 454 → 465, setup
94 → 94, CPU 250, GPU 156, hybrid-only 3. Count nonblank, non-comment lines in
the solver, including braces. [Ranges](attribution.tsv) charge private branches
even inside shared helpers; the rest is shared algorithm. Count mixed expressions
once. Exclude the separate hybrid wrapper. E6 = 509f644, E12 = 1424630.

**Exploratory**, standard 72, E12 → F µs per complete checked list call:

| Host | Serial | OpenMP | CUDA |
|---|---:|---:|---:|
| Ryzen / Ada | 73.58 → 73.45 | 16: 11.79 → 11.95 | 40.95 → 40.96 |
| i9 / TITAN | 174.25 → 173.63 | 16: 23.14 → 23.17 | 40.56 → 40.55 |
| GB10 | 242.21 → 242.13 | 10 big: 33.15 → 33.12 | 34.43 → 34.45 |

[Run medians](timings.tsv) from the stock comparison driver; median of all
unthrottled runs above. Three processes for standard, one otherwise; 3 × 51
per input per process. Keep flagged rounds but don't rank them. GB10/20
saw millisecond stalls in preliminary checks; the table uses the big cores,
not a replacement for a clean full-team run. [Fingerprints](builds.tsv)
are Clang 22 native primary object .text or NVCC 13 kernel instructions.
The default CUDA kernels matched exactly. Do not extrapolate to other plans:
on GB10 the E10 steady loop stayed identical but moved by 32 bytes.

**Compiler control.** The rejected [member clock](member.patch) on E12
changed Ada's steady loop from 844 to 939 instructions at the same 64
registers. On the [20-word uneven-height probe](member.tsv) calls went
244.10 → 361.81 µs. F retains the static clock and took 243.95 µs in a
separate matched build. This is code generation sensitivity, not a new
algorithm or a reason to tune delay. Apply the patch to E12 with
`patch -p0 < member.patch` in a scratch directory. The control file contains
the E12, duplicate and member columns from a four-entry exploratory run.

**G1 follow-up (602a71c).** [Prefix ranking](../g1/prefix/) shares the
partition step, and [bounded jobs](../g1/bounded/) extend the CPU split.
The updated G1 rows above count 465 shared algorithm lines, 97 setup,
255 CPU, 155 GPU and 3 hybrid-only. The algorithm share excluding setup
fell from 53.20% to 52.96%. All nine default primary code fingerprints
still match F. The standalone checker passed on all three systems in
serial, OpenMP, CUDA and a one-pack OpenMP build with prefix ranking,
bounded jobs and no diagonal trimming.
