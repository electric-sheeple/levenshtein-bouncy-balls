# Method

The driver [`bench/compare.cpp`](../bench/compare.cpp) runs one race.
[`bench/build.sh`](../bench/build.sh) builds it for the CPU race or for the GPU race.
The [original benchmark rules](bddicken-rules.md) use a different timer and runner.

## Task and interface

Each entry computes the exact byte Levenshtein distance of every pair of a list.
A substitution, an insertion and a deletion each cost one edit.
The interface is `distances_result_t* distances(char** words, int count)` of [bddicken/languages](https://github.com/bddicken/languages/tree/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/c).
The words are null-terminated byte strings.
The result holds one `long` for each pair in the order (0,1), (0,2), …, (1,2), … .
The caller frees the distance array and then the result.

## Inputs

- `words`: the 72 words of [`levenshtein-words.txt`](https://github.com/bddicken/languages/blob/48fce55eef1aab3d88cbc969ae0824d6fca31fcc/levenshtein/levenshtein-words.txt). The 2,556 distances sum to 554,324.
- `letters`: the same lengths. A `std::mt19937` with seed 61 replaces each byte with `'a' + rng() % 26`. The distances sum to 544,808.

26 of the 72 words repeat one byte. `letters` changes these words. Some entries handle such words with a shortcut.
The animations and the README table use `words`.

## Checks

The C function `levenshtein_distance` of bddicken/languages gives the expected distances.
The driver compares every distance of every call with it, in input order. It also checks the number of pairs.
A wrong distance stops the driver.

Before the races, the driver checks the alpaka entry on lists that test the boundaries of the algorithm:

- empty words, repeated words, high bytes and words of one repeated byte;
- lengths at both sides of 32, 64 and 1,024 bytes, and words up to 2,345 bytes;
- partial packs, shifted words, near copies and the bounds of the diagonal search.

The CPU race also checks the StringZilla adapter on two words of disjoint single-byte alphabets.
The GPU race also checks the GPU adapters at both sides of each pattern width.

## Timing

- Each entry gets one checked call before the first run.
- A race has three runs. A run has 51 trials. A trial calls every entry once.
- The order of the entries changes from trial to trial. In 2n trials of n entries, each entry follows every other entry twice.
- Each timed pass follows a warm-up pass of the same function. The driver also checks the warm-up pass.
- `std::chrono::steady_clock` measures the call from its start to its return.
- The timer includes all work in the call: the allocation of the result, the preparation of tables, transfers, kernels, synchronization and the copy into the result.
- The timer excludes file input, the check and the release of the result.
- The driver prints the median of the 51 timed passes of each run.
- The tables give the median of the three run medians.
- The entry `alpaka-control` calls the alpaka function a second time. Its difference to `alpaka` shows the noise of the measurement.
- `taskset` pins the driver to one core. In the GPU race, that core runs the host thread.
- In the GPU race, the CUDA context exists before the first timed pass. An entry can keep storage between calls, but no distance.

## Entries of the CPU race

Each entry uses one thread. An entry can use SIMD instructions and can share work between the pairs of a call.

| Entry | Source | Adapter |
| --- | --- | --- |
| alpaka | [`levenshtein.cpp`](../levenshtein.cpp) | None. The serial executor of alpaka runs it. |
| bitemyapp | [fast-levenshtein](https://github.com/bitemyapp/fast-levenshtein/tree/28cfc1ea3b31ac939de82478198a16d855f65a53) | None. Its C function `distances` gets another name. |
| eliancode | [`lev_cpu.cpp`](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_cpu.cpp) | `SHORTCUTS=1` and `LEV_THREADS=1`. |
| can1357 | [gist](https://gist.github.com/can1357/e3ed79b1e56221e1588f693117c8c3c9/e0ee2081299ee3ba486e0239f078d4aa9ae0a866) | None. Its C function `distances` gets another name. |
| JuliaScript | [LLVM IR gist](https://gist.github.com/julia-script/8b600f17e5d745cd982b7a8b9b596b25/54e6019929822779cf7dceed67efa25c21069a57) | The pair adapter. |
| Nekrolm | [unsafe Rust gist](https://gist.github.com/Nekrolm/1186cc82c8dadb43bfa54c796246dc61/cd6464e507aea87868cfe41e56b9833ee7398917) | The pair adapter and a C function in [`bench/nekrolm.rs`](../bench/nekrolm.rs). |
| StringZilla | [StringZilla](https://github.com/ashvardanian/StringZilla/tree/71e4ca7a5c6bd88504654bb17799cd408674cccb) | One query for each row. See below. |
| RapidFuzz | [rapidfuzz-cpp](https://github.com/rapidfuzz/rapidfuzz-cpp/tree/a8127f1acfd8815b0c8f618bfbd35bacbb1ed9ae) | One `CachedLevenshtein` for each row. |
| Edlib | [Edlib](https://github.com/Martinsos/edlib/tree/ec2310eda1841ab48c14cd3d866778a4f5eb1491) | The pair adapter. Global distance mode. |

- The pair adapter calls a function of one pair for each pair of the list. It pays for the list traversal, the byte lengths and the result.
- RapidFuzz and StringZilla compute only the upper triangle. [`bench/cpu_adapters.cpp`](../bench/cpu_adapters.cpp) holds both adapters.
- The StringZilla adapter sorts the words by decreasing length. Each query scores only the words that follow it.
- The StringZilla adapter gives the query length as the upper bound of the distance. The candidates are not longer than the query.
- The StringZilla adapter calls the SIMD implementation of the build target: NEON, Ice Lake, Skylake or Haswell.
- eliancode reads its thread count from `LEV_THREADS`. The driver sets it to 1.
- The Nekrolm gist uses the unstable Rust feature `portable_simd`. `RUSTC_BOOTSTRAP` permits it for that crate only.

## Entries of the GPU race

Each entry uses one GPU. Each adapter gets the host list and returns a new host result.

| Entry | Source | Adapter |
| --- | --- | --- |
| alpaka | [`levenshtein.cpp`](../levenshtein.cpp) | None. The CUDA backend of alpaka runs it. |
| SandSnip3r | [gist](https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/948186dbcb12ef287ee56af678b3cc6cd3ad4813) | None. Its C function `distances` gets another name. |
| StringZilla warp | [`simt.cuh`](https://github.com/ashvardanian/StringZilla/blob/71e4ca7a5c6bd88504654bb17799cd408674cccb/include/stringzilla/levenshtein/simt.cuh) | A triangular schedule. See below. |
| eliancode striped | [`lev_gpu_shortcuts.cu`](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu_shortcuts.cu) | `SPLIT=1` and `LANES=384`. One list for each call. |
| eliancode packed | [`lev_gpu.cu`](https://github.com/eliancode/levenshtein/blob/2150da1d037c110f7dff9b27005dbee7df9013a8/src/lev_gpu.cu) | `SPLIT=1`. One list for each call. |
| SeqBlaze | [`levenshtein.cuh`](https://github.com/astding/seqblaze/blob/9da79632109bf28d515e9849141d25cbd3516cb6/crates/seqblaze-cuda/kernels/levenshtein.cuh) | The kernel `sb_lev_warp1_raw` in global mode. See below. |
| karims | [`gpu_myers.cuh`](https://github.com/karims/editdist-bench/blob/a785d0744539d4f7227a158a2602ae84fdb9b7bd/csrc/gpu_myers.cuh) | The function `text_distance_peq` without a threshold. See below. |
| jacobgeisen | [`competing_baselines.cu`](https://github.com/jacobgeisen/cuda-edit-distance-wavefront/blob/03399dd0c8efac01a8348c159c4136e6aaafbb69/competing_baselines.cu) | Baseline B with an ASCII alphabet. See below. |

[`bench/gpu_adapters.cu`](../bench/gpu_adapters.cu) and [`bench/eliancode_gpu.cpp`](../bench/eliancode_gpu.cpp) hold the adapters.

- The adapters of `bench/gpu_adapters.cu` build the index and the match tables in every call. They keep only storage and the ASCII map.
- The StringZilla adapter sorts the words by length. Four warps of a block share the masks of the longer pattern. Each warp calls the group scorer of StringZilla for one text.
- The SeqBlaze adapter gives each warp the longer word as the pattern. The timer includes the construction of the pair list. The kernel builds and clears its match masks in each call.
- The karims adapter shares one pattern in each block and selects up to 16 mask words for long words.
- The jacobgeisen kernel uses a protein alphabet that aliases upper and lower case. The build expands it to 128 entries and reserves 16 words for each column. Each thread builds its own masks.
- The build removes an unused x86 header from the striped eliancode source. It puts the packed eliancode source in a namespace of its own, because both sources use the same names.
- The driver accepts at most 72 nonempty ASCII words of at most 768 bytes. The eliancode kernels pack columns of at most 768 bits.

## Entries that need a feature

The build leaves out an entry that the machine cannot run. It states each entry that it leaves out.

- eliancode in the CPU race needs x86-64 with AVX2. Its kernels are x86 assembly.
- JuliaScript needs x86-64 with AVX-512 F and VL. The IR calls AVX-512 intrinsics.
- StringZilla warp needs a GPU of compute capability 8.0 or later. Its lane sum uses the `redux` instruction.
