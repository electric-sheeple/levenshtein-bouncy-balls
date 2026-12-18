"""Rebuild the four E6 comparison sources and their input lists in a fresh directory."""
import csv
import hashlib
from pathlib import Path
import random
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
revision = 'c804b38'


def snapshot(name, ref=revision):
    return subprocess.check_output(['git', 'show', f'{ref}:{name}'], cwd=here).decode()


def endpoint(src):
    # Keep the same specialization and reduction; observe at the text end
    # instead of reading any of the outgoing seam back.
    start = src.index('                    // Recover the gain')
    stop = src.index('                } else if (!lane)', start)
    return src[:start] + '''                    const Length x = rows.first + capacity;
                    path.tighten(x, text.length, Size{x} + text.length - prefix);
''' + src[stop:]


# Reuse the E5 harness and its exact seams, near9 and equal-length controls.
subprocess.run([sys.executable, here.parent / 'e5/replay.py', out], check=True)
for name in ['e4.cpp', 'frame.cpp', 'e123.cpp', 'equal1025.txt', 'equal4096.txt']:
    (out / name).unlink()
with (here / 'builds.tsv').open() as f:
    hashes = {r['variant']: r['source_sha256'] for r in csv.DictReader(f, delimiter='\t')}
with (out / 'experiments/entries.cmake').open('w') as entries:
    print(snapshot('experiments/entries.cmake'), file=entries)
    for name, ref in [('e5', '87f2b62'), ('e6', revision), ('point', revision), ('wide', '3ce2d11')]:
        src = snapshot('levenshtein.cpp', ref)
        if name == 'point':
            src = endpoint(src)
        if hashlib.sha256(src.encode()).hexdigest() != hashes[name]:
            raise ValueError(f'Unexpected source: {name}')
        (out / f'{name}.cpp').write_text(src)
        print(f'set(lev_{name} {name}.cpp)', file=entries)

rng = random.Random(2648)
base = ''.join(rng.choices('acgt', k=4097))
near = []
for k in range(4):
    chars = list(base)
    for j in range(53 * k + 1, len(base), 211):
        chars[j] = 'acgt'[('acgt'.index(chars[j]) + k + 1) % 4]
    near.append(''.join(chars))
(out / 'near.txt').write_text('\n'.join(near) + '\n')
shift = [base[k:] + base[:k] for k in (0, 37, 523, 1061)]
(out / 'shift.txt').write_text('\n'.join(shift) + '\n')
