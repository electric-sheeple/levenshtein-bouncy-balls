"""Generate the E11 CUDA comparison from the integrated solver and E10 driver."""
import argparse
from pathlib import Path
import random
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('out', type=Path)
mode = parser.add_mutually_exclusive_group()
mode.add_argument('--events', action='store_true')
mode.add_argument('--grid', type=int, help='SM count for the all-long grid probe')
args = parser.parse_args()
if args.grid is not None and args.grid < 1:
    parser.error('--grid needs a positive SM count')
out = args.out
e10 = Path(__file__).resolve().parent.parent / 'e10'
subprocess.run([sys.executable, e10 / 'replay.py', out, '--study', 'solver',
                *(['--events'] if args.events or args.grid else [])], check=True)


def edit(file, before, after):
    path = out / file
    text = path.read_text()
    if text.count(before) != 1:
        raise ValueError(f'not a unique anchor: {before}')
    path.write_text(text.replace(before, after))


# d2 and wide have identical uploads. The benchmark plans E9 and E10 are unmodified.
edit('CMakeLists.txt', '''set(LEV_COMPARE "gpu-e8;gpu-e9;gpu-e10")
set(gpu_profiles e8 e9 e10)''', '''set(LEV_COMPARE "gpu-e9;gpu-tight;gpu-wide;gpu-d2;gpu-e10")
set(gpu_profiles e9 tight wide d2 e10)
set(gpu_tight reverse off 4 32 4 1 active)
set(gpu_wide  reverse off 4 32 4 1 full)
set(gpu_d2    reverse off 4 32 4 2 full)''')
edit('CMakeLists.txt', '    set(values ${gpu_${profile}})', '''    set(values ${gpu_${profile}})
    if(profile STREQUAL "wide")
        target_compile_definitions(${target} PRIVATE FIXED_LAYOUT)
    endif()''')
edit('levenshtein.cpp', '    const Index guard = lanes * gpu.delay;', '''#ifdef FIXED_LAYOUT
    const Index guard = lanes * 2;
#else
    const Index guard = lanes * gpu.delay;
#endif''')

if args.grid or args.events:
    driver = 'bench/compare.cpp'
    edit('levenshtein.cpp', '    const Index blocks = work.columns.count()', '    Index blocks = work.columns.count()')

if args.grid:
    # Vary only the launch extent of the all-long list. Compute its oracle once.
    edit('CMakeLists.txt', 'gpu-e9;gpu-tight;gpu-wide;gpu-d2;gpu-e10', 'gpu-wide;gpu-d2')
    edit('levenshtein.cpp', 'extern double preparation, device_us;',
         'extern double preparation, device_us;\nextern unsigned grid_limit;')
    edit('levenshtein.cpp', '    std::memcpy(packed.data(), words.data(), table);', '''    if (grid_limit) {
        blocks = grid_limit;
        std::fill_n(scores.data(), count, -1L);
    }
    std::memcpy(packed.data(), words.data(), table);''')
    edit(driver, 'double preparation, device_us;', 'double preparation, device_us;\nunsigned grid_limit;')
    edit(driver, '        if (!result || !result->distances || !std::cmp_equal(result->count, expected.size())', '''        if (grid_limit) {
            if (!result || !result->distances || !std::cmp_equal(result->count, expected.size()))
                throw std::runtime_error("Bad grid result.");
            Size written = 0;
            for (Size i = 0; i < expected.size(); ++i) {
                if (result->distances[i] == -1) continue;
                if (result->distances[i] != expected[i]) throw std::runtime_error("Bad grid score.");
                ++written;
            }
            if (written != grid_limit) throw std::runtime_error("Bad grid coverage.");
            return elapsed;
        }
        if (!result || !result->distances || !std::cmp_equal(result->count, expected.size())''')
    edit(driver, '''    std::vector<std::unique_ptr<Sample>> cases;
    for (int i = 1; i < argc; ++i) cases.emplace_back(std::make_unique<Sample>(argv[i]));''', '''    Sample sample("w750s32l72");
    std::vector<unsigned> cases;
    for (int i = 1; i < argc; ++i) {
        const auto n = std::stoul(argv[i]);
        if (!n || n > sample.input.expected.size()) throw std::invalid_argument("Invalid grid size.");
        cases.push_back(n);
    }''')
    edit(driver, 'cases.front()->input.run', 'sample.input.run')
    edit(driver, '        for (auto& sample : cases) sample->measure(r);', '''        for (auto blocks : cases) {
            grid_limit = blocks;
            sample.name = std::to_string(blocks);
            sample.measure(r);
        }''')

if args.events:
    # The prefix grid drops only the final L*S cross blocks. Keep the kernel,
    # input, output indices and allocation intact. Check holes as well as scores.
    edit('levenshtein.cpp', 'extern double preparation, device_us;',
         'extern double preparation, device_us;\nextern bool omit_cross, force_wave;')
    edit('levenshtein.cpp', '    std::memcpy(packed.data(), words.data(), table);', '''    if (omit_cross) {
        blocks -= work.strips.first * shorts;
        std::fill_n(scores.data(), count, -1L);
    }
    if (force_wave)
        for (auto& word : words) word.uniform = false;
    std::memcpy(packed.data(), words.data(), table);''')
    edit(driver, 'double preparation, device_us;', '''double preparation, device_us;
bool omit_cross, force_wave;''')
    edit(driver, '    static Words load(const std::string& name) {', '''    void mode() const {
        omit_cross = name.starts_with("omit_");
        force_wave = name == "forced";
    }

    static Words load(std::string name) {
        if (name.starts_with("omit_")) name.erase(0, 5);
        if (name == "forced") name = "standard";''')
    edit(driver, 'words(load(name)), input(words) {', '''words(load(name)), input(words) {
        mode();
        if (omit_cross) {
            Size k = 0;
            for (Size i = 0; i < words.size(); ++i)
                for (Size j = i + 1; j < words.size(); ++j, ++k)
                    if ((words[i].size() > 64) != (words[j].size() > 64)) input.expected[k] = -1;
        }''')
    edit(driver, '    void measure(Size round) {', '    void measure(Size round) {\n        mode();')
    edit(driver, '    do {\n        for (auto v : experiments) cases.front()', '''    cases.front()->mode();
    do {
        for (auto v : experiments) cases.front()''')

# Nested, spread-out promotions; each position always uses the same stream of letters.
rng = random.Random(11072)
bank = [bytes(rng.choices(b'abcdefghijklmnopqrstuvwxyz', k=750)) for _ in range(72)]
ranks = rng.sample(range(72), 72)
cases = ['standard', 'standard-letters', 'mixed']
for length, short, counts in [
    (750, 32, [0, 1, 2, 4, 8, 9, 12, 16, 20, 24, 32, 36, 48, 56, 64, 71, 72]),
    (128, 32, [1, 2, 4, 8, 16, 24, 36, 48, 64, 72]),
    *((750, s, [1, 9, 16, 36]) for s in (12, 31, 33, 63, 64)),
]:
    name_prefix = f'w{length}s{short}l'
    for count in counts:
        name = name_prefix + str(count)
        words = [word[:length if rank < count else short] for word, rank in zip(bank, ranks)]
        assert all(len(set(w)) > 1 for w in words) and len(set(words)) == 72
        (out / (name + '.txt')).write_bytes(b'\n'.join(words) + b'\n')
        cases.append(name)
        if args.events and length == 750 and short == 32 and count in (1, 2, 9, 16, 24, 36):
            cases.append('omit_' + name)
if args.events:
    cases[3:3] = ['omit_standard', 'forced', 'omit_standard-letters', 'omit_mixed']
if args.grid:
    blocks = {1, 28, 36, 66, 120, 190, 276, 630, 2556}
    blocks.update(args.grid * n for n in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 32) if args.grid * n <= 2556)
    cases = list(map(str, sorted(blocks)))
(out / 'cases').write_text('\n'.join(cases) + '\n')
if args.grid:
    n = args.grid
    edge = []
    for multiple in (4, 5, 8, 12):
        edge.extend([multiple * n - 1, multiple * n, multiple * n + 1])
        if multiple == 4:
            edge.extend(4 * n + delta for delta in (2, n // 4, n // 2, n * 3 // 4))
    (out / 'edge').write_text(''.join(f'{b}\n' for b in sorted(set(edge)) if b <= 2556))
