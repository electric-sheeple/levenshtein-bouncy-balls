"""Recreate the E5 comparison project and targeted lists in a new directory."""
import csv
import hashlib
from pathlib import Path
import random
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
out.mkdir(parents=True)
revision = '87f2b62'


def snapshot(name, ref=revision):
    return subprocess.check_output(['git', 'show', f'{ref}:{name}'], cwd=here).decode()


def full_width(src):
    # Same frontier, but every panel sees the full text and its original padding.
    def replace(start, stop, replacement=''):
        nonlocal src
        i = src.index(start)
        src = src[:i] + replacement + src[src.index(stop, i):]

    replace('                        // A clipped panel', '                        return table.get')
    replace('        // Advance down the pattern.', '        Frontier::walk(extent,', '''        auto project = [&](Length, Length, Frontier) ALPAKA_LAMBDA_INLINE -> Frontier {
            return {0, text.length};
        };
''')
    replace('                // Extend a truncated', '                const Seam seam')
    return src


for name in ['CMakeLists.txt', 'bench/compare.cmake', 'bench/compare.cpp', 'bench/list.hpp', 'experiments/entries.cmake']:
    (out / name).parent.mkdir(exist_ok=True)
    (out / name).write_text(snapshot(name))

with (here / 'builds.tsv').open() as f:
    hashes = {r['variant']: r['source_sha256'] for r in csv.DictReader(f, delimiter='\t')}
with (out / 'experiments/entries.cmake').open('a') as entries:
    for name, ref in [('e5', revision), ('frame', revision), ('e123', '1d9035a'), ('e4', '8c11ea3')]:
        src = snapshot('levenshtein.cpp', ref)
        if name == 'frame':
            src = full_width(src)
        if hashlib.sha256(src.encode()).hexdigest() != hashes[name]:
            raise ValueError(f'Unexpected source: {name}')
        (out / f'{name}.cpp').write_text(src)
        print(f'set(lev_{name} {name}.cpp)', file=entries)

rng = random.Random(8401)
lengths = [1025, 1057, 1248, 1537, 2047, 2048, 2049, 2079, 3073, 3105]
(out / 'seams.txt').write_text(''.join(''.join(rng.choices('acgt', k=n)) + '\n' for n in lengths))
for n in (1025, 2048, 2049, 4096):
    rng = random.Random(30156 + n)
    (out / f'equal{n}.txt').write_text(''.join(''.join(rng.choices('acgt', k=n)) + '\n' for _ in range(4)))

rng = random.Random(144664)
base = ''.join(rng.choice('acgt') for _ in range(769))
words = [base]
for i in range(1, 9):
    cut, gap = 64 * i - 1, 1 + i % 3
    word = base[:cut] + base[cut + gap:704] + base[:gap] + base[704:]
    for j in [19 * i, 48 * i - 1, 64 * i, 767, 768]:
        word = word[:j] + ('c' if word[j] == 'a' else 'a') + word[j + 1:]
    words.append(word)
(out / 'near9.txt').write_text('\n'.join(words) + '\n')
