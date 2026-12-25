# Does one extra byte change the whole list?

**Yes.** One nonuniform word crossing 64 bytes activates both a length
sort of the short suffix and byte-budget jobs. The GPU already knows how
to sort just the long prefix. `-DLEV_CPU_SORT_SHORT=prefix` reuses that
step on CPU, without reversing traversal. It does **not** bypass the
caller-order stores. Run peeling and first-fit packing can still reorder
words.

Exploratory OpenMP µs, original lists, one non-run word of 65 bytes, default
→ prefix-only. First / second process, median of three 51-trial medians.

| Host | 256 words | 1,024 words |
|---|---:|---:|
| Ryzen / 16 | 31.47 / 31.58 → 39.28 / 39.31 | 233.21 / 233.94 → 148.51 / 147.44 |
| i9 / 16 | 78.54 / 78.81 → 84.58 / 84.61 | 412.12 / 411.64* → 285.79 / 289.07* |
| GB10 / 10 | 39.44 / 39.84 → 21.62 / 21.55 | 796.08 / 662.77 → 122.13 / 121.49 |

\* Quota hit. Keep flagged processes, don't rank them.

**Keep the default.** Standard 72 serial cost about 8–11% more with
prefix-only. At 1,024 words on GB10 it took just 120 µs at 64 bytes and
121–122 µs at 65; the default rose to 663–796 µs. See the [destination
control](../locality/). At 256 words the x86 teams lost. Look at granularity
too: even **before** the boundary, forcing byte budgets alone on Ryzen
raised 12.8 to 41.2 µs (process 1). And keep inactive controls: on i9 the
two builds differed by 12% at 1,024 words with **no** long prefix.

## Reproduce

Run [E9 replay](../../e9/replay.py) in a scratch directory, then
`python3 inputs.py E9_DIR INPUTS` here. `edge64/one65` and
`edge1024/one1024` are one-byte changes at positions 128 and 512
(zero-based). `fixed65` holds the other lengths at eight bytes.
Use the [runner](../../../../bench/scan/) with `--scans scan.tsv
--input INPUTS/*.txt --processes 2` and the recorded core lists.
From the root:

```sh
p=results/single-source/g1/prefix
python3 bench/scan/load.py "$p" "$p/"*-*/ --sqlite build/prefix.sqlite
```

Filter `effects JOIN configs USING (config_id,backend)` by
`backend='omp' AND transform='words' AND lev_cpu_texts='auto'
AND lev_cpu_sort_short='prefix'`. The 115,668 observations are full
calls. [All nine default code fingerprints](defaults.tsv) match the
[preflight](../../i-preflight/) (CPU primary .text or CUDA kernel,
not whole binaries). F accounting: +1 CPU line for a typed order, −1
GPU-only line net as the partition moves into common setup, +3 setup
lines. Shared algorithm 465, setup 97, CPU 251, GPU 155, hybrid 3.
