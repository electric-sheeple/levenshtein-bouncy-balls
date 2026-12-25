"""Generate the matched E8/E9 comparison and its 20 inputs in a new directory."""
import argparse
import csv
import hashlib
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
repo = here.parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('out', type=Path)
parser.add_argument('--sweep', action='store_true', help='use the list sweep instead of the stock driver')
args = parser.parse_args()
out = args.out
out.mkdir(parents=True)


def snapshot(name, commit='f70ef51'):
    return subprocess.check_output(['git', 'show', f'{commit}:{name}'], cwd=repo, text=True)


for path in ('CMakeLists.txt', 'bench/compare.cmake', 'bench/list.hpp', 'experiments/entries.cmake'):
    (out / path).parent.mkdir(exist_ok=True)
    (out / path).write_text(snapshot(path))
with (out / 'experiments/entries.cmake').open('a') as entries:
    for variant, commit in [('e8', '606d3b5'), ('e9', 'f70ef51')]:
        (out / f'{variant}.cpp').write_text(snapshot('levenshtein.cpp', commit))
        print(f'set(lev_{variant} {variant}.cpp)', file=entries)
driver = snapshot('bench/compare.cpp')
if args.sweep:
    driver = driver[:driver.index('int main(')] + (here / 'sweep.inc').read_text()
(out / 'bench/compare.cpp').write_text(driver)

with (here / 'inputs.tsv').open() as f:
    inputs = list(csv.DictReader(f, delimiter='\t'))
# Reuse the exact E8 length profiles and random streams.
with tempfile.TemporaryDirectory(prefix='levenshtein-e9-') as tmp:
    source = Path(tmp) / 'e8'
    subprocess.run([sys.executable, here.parent / 'e8/replay.py', source], check=True)
    for row in inputs:
        path = source / (row['input'] + '.txt')
        if path.exists():
            shutil.copyfile(path, out / path.name)
shutil.copyfile(repo / 'third_party/languages/levenshtein/levenshtein-words.txt', out / 'standard.txt')


def write(name, words):
    (out / f'{name}.txt').write_text(''.join(w + '\n' for w in words))


rng = random.Random(92001)


def word(n):
    return ''.join(rng.choices('abcdefghijklmnopqrstuvwxyz', k=n))


short = (out / 'n256.txt').read_text().splitlines()
fixed = [word(8) for _ in range(256)]
write('fixed256', fixed)
write('bylength', sorted(short, key=len, reverse=True))
one = word(65)
write('one65', short[:128] + [one] + short[129:])
write('fixed65', fixed[:128] + [one] + fixed[129:])
write('edge64', short[:128] + [one[:64]] + short[129:])
write('skew', [word(64 if i % 16 == 0 else 4) for i in range(256)])
for row in inputs:
    name = row['input']
    if not name.endswith('-letters'):  # Driver randomizes these in memory.
        data = (out / f'{name}.txt').read_bytes()
        if hashlib.sha256(data).hexdigest() != row['sha256']:
            raise ValueError(f'Input mismatch: {name}')
if args.sweep:
    print(' '.join(row['input'] for row in inputs))
