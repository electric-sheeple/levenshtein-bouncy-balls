# Tuning

The [original `levenshtein.cpp`](https://github.com/electric-sheeple/levenshtein-bouncy-balls/blob/f734c9c45f0a8e79ac87d361942d6bf30ef1427d/levenshtein.cpp) has one switch of the build and several constants in the source.
[algorithm.md](algorithm.md) describes the parts that they control.

## Warps of a thread block on a GPU

`LEV_WARPS_PER_BLOCK` is a cache variable of [`CMakeLists.txt`](../CMakeLists.txt). Its default is 1.
The CMake file gives it to the source as a compile definition of the same name. The source has the same default.
It sets the most warps of a thread block. An executor with smaller thread blocks gets fewer.
If the list has two or more words above one panel, each thread block holds one warp.

```bash
cmake -S . -B build/cuda -DLEV_EXPERIMENT=blocks -DLEV_WARPS_PER_BLOCK=4 …
bench/build.sh gpu -DLEV_EXPERIMENT=blocks -DLEV_WARPS_PER_BLOCK=4
```

µs for one list of the 72 words, with the same build except the switch:

| GPU | 1 warp | 2 warps | 4 warps | 8 warps |
| --- | ---: | ---: | ---: | ---: |
| NVIDIA GB10 | 44.5 | 44.4 | 44.0 | 51.4 |
| NVIDIA TITAN RTX | 71.9 | 74.2 | 74.4 | 92.9 |
| NVIDIA RTX 2000E Ada | 75.5 | 79.8 | 84.3 | 118.9 |

- On the GB10, four warps are the fastest, by 1 %.
- On the TITAN RTX, one warp is the fastest. Four warps take 3 % more.
- On the RTX 2000E Ada, one warp is the fastest. Four warps take 12 % more.
- The default follows two of the three GPUs.
- These are paired measurements in one process (300 rounds), not race results.
- The table is from the program before the text of a pair went to shared memory. That change lowers each time.

## Unroll count of the tick loop on a GPU

`#pragma unroll 64` requests the unroll of the tick loop in `warps::differences`.
Without this request, the 72 words take 36 % longer on the GB10.
A change needs an edit of the source.

## Constants of the CPU placement

Each constant is in `namespace packs`. A change needs an edit of the source.

| Constant | Value | What it controls |
| --- | --- | --- |
| `section_steps` | 3 for one lane, 5 for two lanes, 1 for eight or more lanes, 2 else | The text bytes of one call of `columns`. Adjacent text bytes overlap their updates. |
| `interval` | 48 for eight or more lanes, 20 else | The text bytes between two updates of the limits of the bounded scan. |
| `capacity` | Eight registers for one-block patterns. For more blocks: the native width, and at least 8 for two or three blocks, at least 4 above. | The patterns that one scan of a text compares. |
| `max_height` | 20 | The block counts with an instance of their own. A longer pattern uses a loop over its blocks and the full matrix. |

The lanes are 64-bit lanes of the native SIMD width of the build target.
The source states that the values of `section_steps` come from measurements for each pack width.
