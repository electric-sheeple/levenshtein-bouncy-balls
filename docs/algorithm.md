# Algorithm

[`levenshtein.cpp`](../levenshtein.cpp) is one program for a GPU and for a CPU.
The backend selected at runtime decides how the program places the algorithm on the hardware.

## The block update

[Myers (1999)](https://doi.org/10.1145/316542.316550) keeps one column of the edit matrix as bit vectors.
Adjacent cells of the matrix differ by −1, 0 or +1.
A block holds the differences of 32 or 64 rows of a pattern, with one bit for each row.
One text byte advances a block with one addition and a few logical operations.
The sum of the vertical differences in the last column, plus the text length, gives the distance.

The function `advance` states the update once. Both placements call it.
The type `Changes` holds the vertical differences as the rows with +1 and the rows with −1.
The type `Carry` holds the horizontal differences as the rows with at most 0 and the rows with −1.
The bit selection in `advance` follows the [gist of can1357](https://gist.github.com/can1357/e3ed79b1e56221e1588f693117c8c3c9).
The program adds the carry as a term of the addition.

## Two parallel dimensions

The patterns of a text are independent of each other.
The blocks of a pattern form a chain: each block needs the carry of the block above it.
A backend has lanes that advance in step: the threads of a warp on a GPU, the lanes of a SIMD pack on a CPU.
The constant `blocks_across_lanes` selects the dimension that goes across the lanes.
A CPU puts the patterns across its lanes. Every other device puts the blocks across its lanes.

| | GPU (`namespace warps`) | CPU (`namespace packs`) |
| --- | --- | --- |
| Across the lanes | The blocks of one pattern | The patterns of one text |
| In a loop | The text bytes | The blocks of a pattern and the text bytes |
| Across the threads | One pair for each warp | One text for each grid thread of the executor |
| Block | 32 bits | 64 bits |

## The GPU placement

- One warp compares one pair. A lane holds one block of 32 pattern bytes.
- Lane k processes text byte t − k at tick t. A shuffle then gives its horizontal differences to lane k + 1.
- A lane before its text receives a difference of zero and keeps its column.
- A lane after its text continues the shuffles and commits no change.
- A text of at most one panel goes to shared memory before the first tick. A tick then reads no global memory.
- A panel holds 32 pattern bytes for each lane: 1,024 bytes on a warp of 32 lanes.
- The next panel takes the horizontal differences of the last lane: two bits for each text byte, in a boundary buffer.
- Two boundary buffers alternate. A barrier of the thread block separates consecutive panels.
- If the list has two or more words above one panel, each thread block holds one warp. Else `makeFrameSpec` chooses up to `LEV_WARPS_PER_BLOCK` warps per block from the device properties.
- The longer word is the pattern if one panel holds it. The shorter text then gives fewer ticks.
- A shuffle reduction gives the sum of the warp to lane zero. Lane zero writes the distance in the input order.
- The program sorts the words by decreasing length. The first pair ranks hold the longest words.
- The device gets every word. A preparation on the host costs more time than the pairs that it removes.

The match masks of a lane are in shared memory.
Two sets of 16 masks replace 256 masks: one set for the low half of a byte, one set for the high half.
A bit survives the intersection only if both halves of the byte match.
The masks of a thread are `workers` entries apart. Lane k then uses only bank k of the shared memory.
With adjacent masks, the 72 words of the benchmark take twice the time.

Before each word, the packed list has one zero byte for each lane.
Before and after its text, a lane reads such a zero byte. A zero byte matches no byte of a null-terminated word.

The program has one host-to-device transfer and one kernel launch:

- The device reads the word descriptors and the bytes from its own copy of the packed list.
- The device writes the distances to mapped host memory.
- The storage persists between calls. It grows when a call needs more.

## The CPU placement

- The patterns of a text go across the lanes of an `alpaka::Simd` pack. The blocks of a pattern stay in a loop.
- One scan of a text compares it with all patterns of a pack.
- The texts go across the grid threads of the executor, the longest texts first. Each thread takes the next free text.
- In the CPU race, the serial executor of alpaka runs all texts on one thread.

The program prepares the list in one pass over its bytes:

1. A word of one repeated byte needs no matrix: distance(xᵏ, w) = max(k, |w|) − min(k, count of x in w).
   Each word settles its pairs with such words from a count of its own bytes.
2. The other words get dense byte numbers. A small alphabet gives small tables of match masks.
3. The other words form bands of equal block count, in order of length. A band has one table of match masks.
4. A table row repeats its first lanes at the end. A circular range of patterns is then one contiguous load.

Each text scans the bands that own its pairs:

- A text of the same band scans the next half of the band in circular order. Each pair then has one owner.
- Each word sets one of 64 bits for each of its byte values modulo 64.
  An empty intersection of two such sets proves that no byte matches. The distance is then max(m, n).
- A pattern of one block needs no carry. Up to eight registers advance in one pass over the text.
- On a CPU with fewer than eight 64-bit lanes, a pattern of at most 32 bytes uses a 32-bit lane.
- On a CPU with eight 64-bit lanes, a pack of short 32-bit patterns shares the text loop with the 64-bit packs.
- Patterns of 2 to 20 blocks have one instance of the scan for each block count.
  A call of `columns` advances `section_steps` text bytes. Adjacent text positions have independent carries, so their updates overlap.
- Patterns of six or more blocks update only the blocks that an optimal path can cross. See below.
- On a CPU with eight 64-bit lanes, two adjacent texts of one band with equal lengths can share a register.
  Each text uses half the lanes for its own patterns.
- A pattern of more than 20 blocks uses a loop over its blocks and the full matrix.

### The bounded scan

Let S(i,j) = i + j − distance(i,j) at row i and column j. S never decreases along a row or a column.
The sum of the vertical differences gives S without a second matrix.
The pattern has length m and the text has length n.
A path through (i,j) costs at least max(m − n + 2j, n − m + 2i) − S(i,j).
Substitutions and the necessary length change give the upper bound max(m,n).

- A block can retire when every lane excludes its last row and all rows above it.
- A text byte increases S by at most two. This limits the last row that a path can reach in the next section of text.
- A pack uses the least restrictive limits over its lanes.
- A completion of a path by substitutions and the necessary length change can reduce the upper bound.
  The scan probes the complete block nearest the diagonal that reaches the last cell.
- The scan updates the limits once for each section of `interval` text bytes, not for each byte.

## Sources of the design

The two placements follow two other entries of the races.
This program adds one statement of the block update for both placements, and runtime selection of the placement from the enabled backends.

The CPU placement takes these parts from the [gist of can1357](https://gist.github.com/can1357/e3ed79b1e56221e1588f693117c8c3c9/e0ee2081299ee3ba486e0239f078d4aa9ae0a866):

- the patterns of a text in the lanes of a vector, with one pass over the text for all of them;
- vectors without carries for the patterns of one block, from one table of match masks;
- stacked blocks with a carry for longer patterns, adjacent text columns that overlap, and one instance for each height;
- dense numbers for the bytes of the list;
- the horizontal differences as the rows with at most 0 and the rows with −1, so that a select gives the new column;
- the distance from the bit counts of the last column;
- half of a group of equal lengths as the texts of the other half.

The program adds these parts on a CPU:

- the closed form for a word of one repeated byte;
- bands with one table each, so that no text needs a table of its own;
- the bounded scan;
- the test of the byte sets of two words;
- 32-bit lanes for short patterns, and two texts in one register on a CPU with eight 64-bit lanes.

The GPU placement takes these parts from the [gist of SandSnip3r](https://gist.github.com/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/948186dbcb12ef287ee56af678b3cc6cd3ad4813):

- the wavefront of a warp for one pair: one 32-bit block for each lane, and shuffles for the horizontal differences;
- the match masks in shared memory, with one bank for each lane;
- zero bytes around a text, so that a lane reads without a condition;
- sections of 1,024 pattern bytes for longer patterns;
- the sum of the lanes by shuffles, and the result in mapped host memory.

The program differs from that gist on a GPU:

- The wavefront serves every pair. The gist has a second scheme for patterns of at most 64 bytes, with several patterns in one warp.
- Two sets of 16 masks serve a lane. The gist has one mask for each byte value.
- The list reaches the device in one transfer. The gist passes a short list in the parameters of the kernel.

## Size

A line of code is a line that is not blank and not a comment.

| Program | Devices | Lines of code |
| --- | --- | ---: |
| [`levenshtein.cpp`](../levenshtein.cpp) | CPU and GPU | 627 |
| The shared part of it | | 91 |
| The GPU placement of it | | 158 |
| The CPU placement of it | | 378 |
| can1357, `levenshtein_vec.cpp` | CPU | 329 |
| SandSnip3r, `levenshtein_cuda.cu` | GPU | 773 |
| bitemyapp, `src/` | CPU | 2,117 |
| eliancode, `lev_cpu.cpp`, `lev_cpu.h` and `gen_cpu_kernels.py` | CPU | 549 |

The shared part holds the block update with its two types, the order of the result, the backend registry and the C function.
`levenshtein.cpp` builds one shared library per CMake-enabled Alpaka API. The host API library uses the CPU placement; the other API libraries use the GPU placement. The dispatcher selects one backend tuple at runtime.
`levenshtein.cpp` uses alpaka for its packs, its kernels and its backends.
The other four programs state their vector code or their CUDA code themselves.
[`bench/fetch.sh`](../bench/fetch.sh) names the revision of each program.
