"""Rebuild the E8 inputs and CPU controls with the full checked comparison driver."""
import argparse
from pathlib import Path
import random
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('out', type=Path)
args = parser.parse_args()
out = args.out
out.mkdir(parents=True)


def snapshot(path, commit='e378c0e'):
    return subprocess.check_output(['git', 'show', f'{commit}:{path}'],
                                   cwd=Path(__file__).parent, text=True)


def write(name, words):
    (out / f'{name}.txt').write_text(''.join(w + '\n' for w in words))


for path in ['CMakeLists.txt', 'bench/compare.cpp', 'bench/compare.cmake', 'bench/list.hpp', 'experiments/entries.cmake']:
    (out / path).parent.mkdir(exist_ok=True)
    (out / path).write_text(snapshot(path))

e8 = snapshot('levenshtein.cpp', '606d3b5')
# Same earlier-text strips but no concatenation of patterns within a slot.
start = e8.index('        std::array<Byte, flat_packs')
end = e8.index('        shorts = shorts.subspan', start)
single = e8[:start] + '''        const Size used = std::min<Size>(flat_packs * lanes, shorts.size());
        for (Size i = 0; i < used; ++i) shorts[i].slot = i;
        const Strip strip = Strip::before(texts.data(), shorts.first(used));
''' + e8[end:]


def narrow(source):
    return source.replace('short_row<Pack, N * lanes>', 'short_row<Simd<Wide, 1>, N * lanes>')


sources = dict(e7=snapshot('levenshtein.cpp'), e8=e8, single=single,
               lane=narrow(e8), both=narrow(single), novec=narrow(single))
with (out / 'experiments/entries.cmake').open('a') as entries:
    for name, source in sources.items():
        (out / f'{name}.cpp').write_text(source)
        print(f'set(lev_{name} {name}.cpp)', file=entries)
cmake = out / 'CMakeLists.txt'
include = '        include(bench/compare.cmake)'
cmake.write_text(cmake.read_text().replace(include, include + '''
        if(TARGET entry_novec)
            target_compile_options(entry_novec PRIVATE -fno-vectorize -fno-slp-vectorize)
        endif()'''))

corpus = snapshot('README.md') + '\n' + snapshot('docs/algorithm.md')
pool = sorted(set(re.findall(r'\b[a-z]{3,15}\b', corpus.lower())))
short = random.Random(7581).sample(pool, 256)
write('short', short)
rng = random.Random(2361)
write('mixed', (''.join(rng.choices('abcdefghijklmnopqrstuvwxyz', k=rng.randint(8, 160))) for _ in range(96)))


def word(length):
    while True:
        s = ''.join(rng.choices('abcdefghijklmnopqrstuvwxyz', k=length))
        if len(set(s)) > 1:  # Runs bypass the packed path.
            return s


shapes = list(map(len, short))
rng = random.Random(82671)
for prefix, sizes in [('n', shapes), ('w', list(range(8, 33)))]:
    seq = [word(sizes[i % len(sizes)]) for i in range(4096)]
    for n in (16, 32, 48, 64, 96, 128, 192, 256, 384, 512, 1024, 2048):
        write(f'{prefix}{n}', seq[:n])
for i in range(5):
    rng = random.Random(82672 + i)
    sizes = shapes.copy()
    rng.shuffle(sizes)
    seq = [word(length) for length in sizes]
    for n in (16, 24, 32, 40, 48, 56, 64, 72, 80, 96, 128, 256):
        write(f'r{i}n{n}', seq[:n])
