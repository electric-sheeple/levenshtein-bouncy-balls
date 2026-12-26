# One incoming edge, two directions

**Untimed.** Compared with [cut](../i-simplify/) (b6aa6b2), `score` (9294493)
uses one stream/owner loop to read each stripe's vertical differences. A
complete column adds the text length. A staged panel reduces the differences
across lanes and carries a prefix into the next panel.

`walk` (68b40fa) samples the incoming edge **before** projecting the next
rectangle. CPU columns sample pattern-block boundaries. A linked panel
recovers the probe from its predecessor's seam and uses gain ≤ 2x at row x.
Given an upper bound g, gain can grow by at most 2n in n steps. Both use

    end = floor((longest + cap − along + g) / 2) + n

The walker clips in bytes before rounding up to blocks (CPU) or bytes
(panel), never retracting the previous end. The panel case g = 2x reproduces
the old x + n + margin; the intermediate can exceed 32 bits. Retirement and
edge storage still differ. Unpruned calls take the whole cross axis.

- [Source attribution](attribution.tsv): shared algorithm 444 → 452, setup 98,
  CPU 276 → 274, GPU 167 → 168, hybrid 3. Total 988 → 995; shared including
  setup 54.86% → 55.28%. Only **one fewer private line**.
- [GB10 Release builds](builds.tsv): primary CPU object .text or device
  instruction bytes. Score traversal alone kept CUDA instructions identical.
  With the new walker the kernel grew 140,032 → 142,208 bytes, still 48
  registers and zero stack. Recheck performance with quiet hosts, including
  a multi-panel input: standard words stop at 750 bytes, below a 1,024-byte
  panel.

From the repository root, `bash results/single-source/i-edges/verify.sh`
compares the old and new CPU rectangles (origin, remaining extent, step,
interval and previous end) on the checker and standard list. All matched:
6,626 / 1,179 / 1,030 visits at logical widths 2 / 4 / 8. The [projection
test](panels.cpp) also checks 25,165,926 synthetic panel steps with 32-bit
coordinates against wide arithmetic, without allocating giant words.
