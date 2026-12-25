# G1 · Which switches interact?

**Exploratory; no default changes.** [The scan runner](../../../bench/scan/)
made 205,632 checked list measurements. All three builds use F (77beea9),
except for a separate [launch-binding diagnostic](binding.patch).
[Partial grid probes](trace/) are **not** list times.

## CPU: a smaller tile can win the wrong comparison

256 independent short words, no sort. Change the maximum number of SIMD
packs in a short tile from native to one; negative is faster. Jobs are
actual scheduler outputs, not the number of threads.

| Team | Adaptive jobs | Jobs before → after | Byte budget instead | Jobs before → after |
|---|---:|---:|---:|---:|
| Ryzen / 16 | +19.6% | 16 → 42 | −46.5% | 3 → 6 |
| i9 / 16 | −19.7%* | 16 → 42 | −50.2%* | 3 → 6 |
| GB10 / 10 big | +9.4% | 17 → 51 | −23.8% | 6 → 20 |

\* The i9 team hit its CPU quota in at least one process on **each** random
list. Keep those cells for retest, not for selecting a plan.

On Ryzen the smaller tile cut a byte-budget call from 41.03 to 21.96 µs;
the default still took only 12.71 µs. Serial is different again: one pack
saved 5.8% there, but **cost 15.9% on standard**. On the 64-word x86 case
both capacities produced the same jobs. Requested capacity isn't occupancy.

On GB10 with native capacity and adaptive jobs, sorting 1,024 random words
cost 4.5% serial and **571%** on ten cores. The [job census](census.tsv)
shows 151 → 129 jobs and 104,128 → 112,384 pack-bytes. Look beyond the
operation count: [output stores](locality/) still target the caller's original order.
The [first long word](prefix/) also changes the job budget.
[Crossing both decisions](bounded/) reverses the x86 order result on 256 words.

## GPU: is the difference from using the path or compiling it?

Disable pairing in the E9 traversal. On TITAN's nine long words pairing
**cannot run**. Two static builds differed by −2.1% (−2.2%, −2.1%); passing
the same switch at launch instead made the kernels byte-identical and the
difference +0.05%. This is a compiler-quirk control, not a pairing speedup.
On the random 256, static → launch binding preserved the large benefit of
turning pairing off: −90.3% → −90.2% Ada, −54.7% → −54.0% TITAN,
−13.8% → −14.2% GB10. Do not compare across separate binaries as if paired.

## Reproduce

From the repository root:

```sh
g=results/single-source/g1
python3 "$g/summary.py" > build/g1-effects.tsv
python3 bench/scan/load.py "$g/cpu" "$g/cpu/"*-*/ --sqlite build/g1-cpu.sqlite
python3 bench/scan/load.py "$g/gpu" "$g/gpu/"*-*/ --postgres | psql -X -d DB
```

Use one database/schema per study: [cpu](cpu/), [gpu](gpu/) or
[binding](binding/). Each contains its plan and one directory per measured
target. The process median is the median of three medians of 51 trials.
`summary.py` reports both paired process changes, their geometric mean ratio
as a percentage change, and duplicate drift. Axes: packs native → 1,
texts auto → byte budget, sort off → on, pairing equal stride → off,
delay 1 → 2. Context lists the other axes in CPU (packs, texts, sort)
or GPU (order, pairing, delay, padding) order. Length and reverse here
are **different presets**, including unrolling; compare within one.

For fresh builds, use [E8 replay](../e8/replay.py) for n64/n256/n1024 and
[E10 solver replay](../e10/replay.py) for standard/long9/long16. Use
`--scans "$g/cpu.tsv" --processes 2 --input ...` with these files in the
order in each inputs.tsv. Likewise for gpu.tsv and binding.tsv; for the
latter apply `patch -p0 < "$g/binding.patch"` in a scratch F checkout
before generating its manifest. The ordinary solver has no profiling hooks.

The separate [census](census.inc) replaces launch, not scheduling. In a
scratch copy, replace everything from `// The caller frees` onward with
that file. Compile with the corresponding OpenMP entry's definitions,
includes and native architecture (Clang 22, -O1, link OpenMP and hwloc
where enabled). Set the measured team size and pass the three original
short lists. It verifies pair counts, not scores. Ticks count one shared
text step per single or dual stream; pack-bytes count text bytes × packs
used, counting both streams. These are work counts, not hardware counters.
