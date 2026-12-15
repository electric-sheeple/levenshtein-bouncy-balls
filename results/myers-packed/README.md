# MyersPacked: changed and repeated lists

These are matched runs of [PR #9 at `bcc35ce`](https://github.com/electric-sheeple/levenshtein-bouncy-balls/pull/9/commits/bcc35ce246d4c602761aaf40b045917cae36a311)
and the other entries in each TSV, not the timings reported in the PR. Only the checked
warm-up immediately before each timed call changes. The [driver](../../bench/compare.cpp)
always times the original `words` or `letters` list and checks every call against the C reference.

- [Changed](changed.tsv) (`LEV_REVERSE_WARMUP=1`): reverse the bytes of each warm-up word.
  Lengths, alphabets and distances stay the same, but MyersPacked must rebuild its plan.
  This is not a cold process or a hardware cache flush.
- [Repeat](repeat.tsv) (`0`): warm up with identical bytes. MyersPacked validates and reuses
  the plan and masks. Its GPU path also restores saved shortcut distances on the host;
  this is a reuse experiment, not an entry under the [GPU race rules](../../docs/method.md#timing).

## Reproduce

After [fetching dependencies](../../docs/reproduce.md#fetch-the-sources), run in Bash from
this revision's repository root. Overlay the PR runtime and its registration in a scratch
tree, keeping this branch's driver and Route C. Configure only the backend you need.

```bash
pr=bcc35ce246d4c602761aaf40b045917cae36a311
git fetch origin "$pr"
mkdir -p build
src=$(mktemp -d build/myers-packed.XXXXXXXX)
git archive HEAD CMakeLists.txt check.cpp levenshtein.cpp bench experiments | tar -x -C "$src"
git archive "$pr" experiments/runtime | tar -x -C "$src"
git diff cb530d6 "$pr" -- experiments/entries.cmake | git apply --directory="$src"

words=$PWD/third_party/languages/levenshtein/levenshtein-words.txt
opts=(-DCMAKE_BUILD_TYPE=Release -DLEV_ALPAKA="$PWD/third_party/alpaka" -DLEV_REFERENCE="${words%/*}/c")
CC=clang-22 CXX=clang++-22 cmake -S "$src" -B "$src/omp" "${opts[@]}" -DLEV_BACKEND=omp \
  -DLEV_COMPARE='runtime-myers-packed;route-c;final;multicore;route-a1;route-a2'
# Set CUDA_HOME and choose 89 (Ada), 75 (TITAN RTX) or 121 (GB10).
CC=gcc-15 CXX=g++-15 cmake -S "$src" -B "$src/cuda" "${opts[@]}" -DLEV_BACKEND=cuda \
  -DCMAKE_CUDA_ARCHITECTURES=89 -DCMAKE_CUDA_COMPILER="$CUDA_HOME/bin/nvcc" \
  -DCMAKE_CUDA_HOST_COMPILER=g++-15 -DLEV_COMPARE='runtime-myers-packed;route-c;final;route-a2'

# Example: one OpenMP worker or one CUDA host thread on CPU 0.
backend=omp                           # or cuda
cmake --build "$src/$backend" -j3
export OMP_NUM_THREADS=1 OMP_DYNAMIC=false OMP_PROC_BIND=close OMP_PLACES='{0}'
for changed in 1 0; do
  LEV_REVERSE_WARMUP=$changed taskset -c 0 "$src/$backend/bin/compare" "$words"
done
```

For a team, match `workers` and `cpus` in the TSV, listing one OpenMP place per CPU in
the recorded order. Each row is a run median of 51 calls in µs/list. Take the median of
three runs per round, then the median of four rounds per protocol (changed first in rounds
1 and 4). Discard quota-throttled attempts. The `-control` entry repeats MyersPacked.
