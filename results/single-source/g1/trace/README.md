# What does the fifth block do?

At 4 × SM count + 1, **one SM received five blocks and their recorded
intervals overlapped** in all 72 sampled launches: 3 GPUs × 2 lengths ×
2 schedules × 2 processes × 3 rounds. This rules out a fifth block waiting
for a previous one to finish in these traces. It does not show simultaneous
instruction issue, identify a stall or establish the uninstrumented schedule.

Plain stream µs/launch, one → two ticks with fixed spacing. Each block
computes one pair, using one warp. B = 4 × SM count.

| GPU | Bytes per word | B blocks | B + 1 blocks |
|---|---:|---:|---:|
| Ada | 750 | 29.34 → 26.71 | 34.69 → 36.22 |
| TITAN | 750 | 31.95 → 29.43 | 39.58 → 41.22 |
| GB10 | 750 | 25.91 → 23.74 | 30.64 → 30.78 |
| Ada | 128 | 9.47 → 8.96 | 10.43 → 10.56 |
| TITAN | 128 | 10.86 → 10.51 | 11.50 → 11.79 |
| GB10 | 128 | 10.20 → 9.69 | 10.04 → 9.72 |

The extra block reversed the observed winner on the discrete GPUs at
both lengths. The 750-byte GB10 winner at B+1 remains unclear. At 128
bytes there wasn't even a comparable time step on GB10. **Don't tune on
trace times:** at 192 blocks the GB10 instrumented comparison was 9.82 →
9.88, opposite in sign to the plain one. The two-tick trace added two
registers per thread on each GPU. All six plain [kernel hashes](builds.tsv)
matched the corresponding [G1 full-list builds](../gpu/).

Run `python3 check.py` here to check coverage and compute the table.
[Events](events.tsv) include 21 batches per round and a plain duplicate of
wide. Take the median within each round and across three rounds, then the
midpoint of the two processes. No cgroup throttling was recorded.
[Ranks](ranks.tsv) join by probe_id: lane zero sampled launch 16 of trial
11. Compare clock ticks only within one SM and one launch; rank is a
pair index, not execution order. Each partial output was checked against
the C oracle and the requested number of scores.

From the repo root, generate a fresh scratch [E11 grid](../../e11/#data-and-replay)
and run `python3 results/single-source/g1/trace/trace.py GRID OUT`. Build
OUT as for E11. Run the same executable from a directory containing the
72-word input named w750s32l72.txt, with B−1 B B+1, then reversed. Save
stdout and ranks.tsv per process. Repeat with E11's w128s32l72.txt in the
same filename slot (128-byte prefixes, checksum 295963 instead of 1701998).
Only the timings and diagnostic counters are measured, not complete solves.
