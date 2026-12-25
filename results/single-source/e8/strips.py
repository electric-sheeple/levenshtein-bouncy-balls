"""Generate the two E8 GPU diagnostics without modifying the solver in the checkout."""
from pathlib import Path


def probe(source, out, mode):
    # Reuse the comparison driver's reference, input timer, rotation and boundary cases.
    driver = out / 'bench/compare.cpp'
    bench = driver.read_text()
    driver.write_text(bench[:bench.index('/// Each trial')] +
                      bench[bench.index('void randomize'):bench.index('int main(')] +
                      f'constexpr bool streams_probe = {str(mode == "stream").lower()};\n' +
                      Path(__file__).with_name('gpu_compare.cpp').read_text())

    def replace(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError(f'Expected a unique match for {old!r}')
        source = source.replace(old, new)

    # In the stream experiment 1 is a sentinel for an uncapped, unpaired strip.
    streams = mode == 'stream'
    replace('namespace warps {', '''// Only full short triangles are subdivided.
struct Options { bool reverse, bulk; Index cap; };
Options options{};
namespace warps {''')
    replace('    Band strips;\n', '    Band strips;\n    Index cap;\n' + ('    bool pair;\n' if streams else ''))
    if streams:
        replace('Strip strip, Alphabet used = {}) {', 'Strip strip, Alphabet used = {}, bool pair = true) {')
        replace('const Size n = streams(texts.subspan(i), Slots, V::width(), stride);',
                'const Size n = pair ? streams(texts.subspan(i), Slots, V::width(), stride) : 1;')
    replace('        const Band columns{covered, strips.first};', '''        if (!strips.first) {
            // Text chunk t owns patterns t+1 .. end-1. No empty blocks.
            Index t = 0, k = rank;
            while (k >= strips.end - 1 - t) {
                k -= strips.end - 1 - t;
                t += cap;
            }
            const Index n = std::min(cap, k + 1);
            const Strip strip{{words + t, n}, {words + t + k + 1, 1}};
            return short_row<Simd<Wide, 1>, 1>(acc, result, strip@pair@);
        }
        const Band columns{covered, strips.first};'''.replace('@pair@', ', {}, pair' if streams else ''))
    replace('    const Index blocks = work.columns.count() + (work.strips.first + 1) * shorts - (shorts != 0);',
            '''    const Index cap = options.cap@solo@ ? options.cap : result.count;
    Index blocks = work.columns.count() + (work.strips.first + 1) * shorts - (shorts != 0);
    if (!work.strips.first)
        for (Index t = cap; t + 1 < shorts; t += cap) blocks += shorts - 1 - t;'''.replace('@solo@', ' > 1' if streams else ''))
    replace('bytes, longest, work.strips};',
            'bytes, longest, work.strips, cap' + (', options.cap != 1' if streams else '') + '};')
    replace('    launch(blocks, jobs, scores.data());', '''    auto* staging = options.bulk
        ? &persistent(count, [&](Size n) { return onHost::alloc<long>(queue.getDevice(), n); })
        : nullptr;
    launch(blocks, jobs, staging ? staging->data() : scores.data());
    if (staging) onHost::memcpy(queue, scores, *staging, count);''')
    replace('if (!cpu || std::ranges::any_of(ranked, tall)) std::ranges::sort(ranked, std::greater{}, &Word::length);',
            '''if (!options.reverse || std::ranges::any_of(ranked, tall)) std::ranges::sort(ranked, std::greater{}, &Word::length);
    else std::ranges::reverse(ranked);''')
    return source + '''
extern "C" void e8_configure(bool reverse, bool bulk, unsigned cap) {
    options = {reverse, bulk, cap};
}
'''


def reverse_steps(path):
    """Model short_row by logical lane iteration, not by GPU instruction issue."""
    sizes = [len(w) for w in path.read_bytes().splitlines()][::-1]
    doubles = mixed = steps = 0
    for end in range(1, len(sizes)):
        active = range(min(32, end))
        while active:
            widths = [2 if i + 32 < end and sizes[i] == sizes[i + 32] else 1 for i in active]
            doubles += widths.count(2)
            steps += 1
            mixed += min(widths) != max(widths)
            active = [i + 32 * n for i, n in zip(active, widths) if i + 32 * n < end]
    return len(sizes), doubles, steps, mixed


if __name__ == '__main__':
    import sys
    print('list', 'words', 'two_text_calls', 'steps', 'mixed_steps', sep='\t')
    for name in ('short', 'n64', 'n128', 'n256', 'n512', 'n1024', 'n2048', 'w256', 'w512', 'w1024'):
        print(name, *reverse_steps(Path(sys.argv[1]) / (name + '.txt')), sep='\t')
