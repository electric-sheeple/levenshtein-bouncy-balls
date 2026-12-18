"""Recreate the E7 comparison project and deterministic lists in a new directory."""
import argparse
import csv
import hashlib
from pathlib import Path
import random
import re
import subprocess

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('out', type=Path)
parser.add_argument('--test', choices=['unified', 'policy', 'gpu'], default='unified')
args = parser.parse_args()
out = args.out


def snapshot(name, ref='509f644'):
    return subprocess.check_output(['git', 'show', f'{ref}:{name}'], cwd=here).decode()


def write(name, words):
    (out / f'{name}.txt').write_text(''.join(word + '\n' for word in words))


def policy_test(src):
    # Keep one machine-code body even for the short-list negative controls.
    src = src.replace('namespace packs {', '''namespace packs {
// Diagnostic only: invocations never overlap. One switch for the whole call,
// written before the team starts and read once per candidate columns tile.
static volatile int policy;''')
    src = src.replace('const bool prune = Dual || (cpu_width <= 2 && staged(height));',
                      '''const int mode = Dual || (cpu_width <= 2 && staged(height)) ? policy : 0;
        const bool prune = mode != 0;''')
    src = src.replace('Dual ? 0 : path.probe(j, bits)', 'mode == 2 ? path.probe(j, bits) : 0')
    src = src.replace('extern "C" distances_result_t* distances(',
                      '[[gnu::noinline]] static distances_result_t* shared(')
    for mode, name in [(1, 'distances'), (2, 'entry_adaptive'), (0, 'entry_none')]:
        src += f'''
extern "C" distances_result_t* {name}(char** words, int count) noexcept {{
    packs::policy = {mode};
    return shared(words, count);
}}
'''
    return src


revisions = {'e6': 'c804b38'}
if args.test == 'gpu':
    revisions.update(once='572a22d', joint='88324ed', e5='87f2b62')
elif args.test == 'unified':
    revisions['unified'] = '33b88ff'
with (here / ('builds.tsv' if args.test == 'gpu' else 'unified-builds.tsv')).open() as f:
    hashes = {r['variant']: r['source_sha256'] for r in csv.DictReader(f, delimiter='\t')}
sources = {name: snapshot('levenshtein.cpp', ref) for name, ref in revisions.items()}
for name, src in sources.items():
    if hashlib.sha256(src.encode()).hexdigest() != hashes[name]:
        raise ValueError(f'Unexpected source: {name}')

out.mkdir(parents=True)
for path in ['CMakeLists.txt', 'bench/compare.cmake', 'bench/compare.cpp', 'bench/list.hpp']:
    (out / path).parent.mkdir(exist_ok=True)
    content = snapshot(path)
    if args.test == 'policy' and path == 'bench/compare.cmake':
        content = content.replace('file(CONFIGURE OUTPUT', r'''foreach(name IN ITEMS adaptive none)
    string(APPEND declarations "extern \"C\" decltype(distances) entry_${name};\n")
    string(APPEND entries "    {\"${name}\", entry_${name}, \"\"},\n")
endforeach()
file(CONFIGURE OUTPUT''')
    (out / path).write_text(content)
if args.test == 'policy':
    sources = {'fixed': policy_test(sources['e6'])}
(out / 'experiments').mkdir()
with (out / 'experiments/entries.cmake').open('w') as entries:
    print(snapshot('experiments/entries.cmake'), file=entries)
    for name, src in sources.items():
        (out / f'{name}.cpp').write_text(src)
        print(f'set(lev_{name} {name}.cpp)', file=entries)

corpus = snapshot('README.md') + '\n' + snapshot('docs/algorithm.md')
pool = sorted(set(re.findall(r'\b[a-z]{3,15}\b', corpus.lower())))
write('short', random.Random(7581).sample(pool, 256))

rng = random.Random(2361)
for name, count, low, high in [('mixed', 96, 8, 160), ('bands', 18, 350, 800)]:
    write(name, (''.join(rng.choices('abcdefghijklmnopqrstuvwxyz', k=rng.randint(low, high))) for _ in range(count)))

rng = random.Random(8401)
lengths = [1025, 1057, 1248, 1537, 2047, 2048, 2049, 2079, 3073, 3105]
write('seams', (''.join(rng.choices('acgt', k=n)) for n in lengths))
