# Record E7 paths, not timings

The map consumes static captures of its eight example lists, not a simulator of
the scheduler. The generator inserts observation points into a disposable copy
of `docs/map/levenshtein.cpp`. It checks the source hash and unique anchors;
an E7 edit needs a deliberate review. Neither the solver nor benchmark builds
include the probe. Its additional memory, shuffles and writes make it **unsuitable
for timings**.

From the repo root, with the pinned alpaka headers (516a0d29b), Clang 22,
libomp, hwloc, CUDA 13, Python 3 and Node 22.7+, run **one** command per host:

```sh
bash bench/solver_trace/capture.sh build/capture/0 16 89   # Ryzen / Ada
bash bench/solver_trace/capture.sh build/capture/1 16 75   # i9 / TITAN
bash bench/solver_trace/capture.sh build/capture/2 20 121  # GB10
```

Set `TRACE_CXX`, `NVCC`, `CUDAHOSTCXX`, `ALPAKA_ROOT` or `OMP_PLACES` as needed.
Bring the three directories' `inputs.sha256` and `*.jsonl` together. The collector
checks that the instrumented source and inputs agree with the checkout.

```sh
node bench/solver_trace/collect.mjs collect build/capture > build/paths.json
node bench/solver_trace/check.mjs build/paths.json
cp build/paths.json docs/map/captures.json
node bench/test_solver_map.mjs
```

Each entry is one triangle output in **input order**. Jobs are tile indices
(CPU) or ranks (GPU); workers are logical blocks, not physical cores or SMs.
A job can contribute multiple results. `maskLanes[i]` records the thread that
visited mask item i in the first table build for this tile or panel; cache
hits have none. `positions` lists contributing SIMD elements or warp lanes
across the score, not register numbers. `lane` is the output writer.

Placement and schedule are from the first sweep. Each section is
`[rowBegin,rowEnd,textBegin,textEnd,blocks,bytes,cap,drain]`. Intervals are
half-open and may include padded rows; zero blocks means runtime storage,
zero cap means no pruning. The scalar check replays the rectangles and also
checks full, unclipped distances. Letter playback computes intermediate
prefixes independently. Hardware links and explanations remain authored.
