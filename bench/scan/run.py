"""Build and run small batches from a manifest with the stock comparison driver."""
import argparse
import csv
from hashlib import sha256
import json
import math
import os
import re
from pathlib import Path
import shutil
import statistics
import subprocess as sp

from manifest import cmake, digest, identity, resolve, rows, snapshot, source, write

ROOT = Path(__file__).resolve().parents[2]


def batches(manifest, backend):
    """Deduplicate requests, not settings whose paths happen to be inactive."""
    spec = cmake(ROOT)
    baseline = identity(backend, resolve(spec, backend, {}))
    configs, cases, cells = {}, {}, set()
    for r in rows(manifest / 'requests.tsv'):
        if r['backend'] != backend or r['legality'] != 'legal':
            continue
        flags = resolve(spec, backend, json.loads(r['requested']))
        if (identity(backend, flags), baseline, digest(source(ROOT, flags)), 'call', '3', '51') != tuple(
                r[k] for k in ('config_id', 'baseline_id', 'source_sha256', 'scope', 'runs', 'trials')):
            raise ValueError(f'Stale or unsupported request {r["request_id"]}')
        configs[r['config_id']] = flags
        case = (r['input_sha256'], int(r['processes']), r['workers'])
        cells.add((r['config_id'], r['input']))
        if case[1] < 1 or cases.setdefault(r['input'], case) != case:
            raise ValueError('Inconsistent input or repetitions')
    if not configs:
        raise ValueError('No legal requests for this backend')
    if all('ENTRY' in flags for flags in configs.values()):
        raise ValueError('Include final alongside specialists')
    if len(cells) != len(configs) * len(cases):
        raise ValueError('Run sparse inputs as separate manifests')
    configs.pop(baseline, None)
    # Eight distinct entries at most, plus an alias of the baseline.
    keys = list(configs)
    for start in range(0, max(1, len(keys)), 7):
        yield baseline, {k: configs[k] for k in keys[start:start+7]}, cases


def build(args, folder, configs):
    """Register private source paths via lev_source. Don't modify the checkout."""
    folder.mkdir(parents=True)
    third = args.third.resolve()
    options = ['-DCMAKE_BUILD_TYPE=Release', '-DLEV_RAW_TRIALS=ON', f'-DLEV_BACKEND={args.backend}',
               f'-DLEV_ALPAKA={third}/alpaka', f'-DLEV_REFERENCE={third}/languages/levenshtein/c']
    if args.backend == 'cuda':
        options += [f'-DCMAKE_CUDA_ARCHITECTURES={args.sm}']
    entries = ['final']
    for key, flags in configs.items():
        name = 'v' + key
        path = source(ROOT, flags)
        if 'ENTRY' not in flags:
            macros = {'auto': '-1', 'bounded': '-2', 'OFF': '0', 'ON': '1', 'prefix': '2'}
            prefix = ''.join(f'#define {k} {macros.get(v, v)}\n' for k, v in flags.items())
            copy = folder / (name + '.cpp')
            copy.write_bytes(prefix.encode() + path.read_bytes())
            path = copy
        entries.append(name)
        options.append(f'-Dlev_{name}:FILEPATH={path}')
    options.append('-DLEV_COMPARE=' + ';'.join(entries))
    sp.run(['cmake', '-S', ROOT, '-B', folder, *options], check=True)
    sp.run(['cmake', '--build', folder, '-j', str(args.jobs)], check=True)
    exe = folder / 'bin/compare'
    sp.run([exe], env=dict(os.environ, OMP_NUM_THREADS='1', OMP_DYNAMIC='false', OMP_PROC_BIND='false'), check=True)
    return digest(exe)


def fingerprints(folder, backend, batch, baseline, configs, exe):
    """Distinguish a generated plan from an emitted kernel or CPU code section."""
    cuda = backend == 'cuda'
    compiler = 'CMAKE_CUDA_COMPILER' if cuda else 'CMAKE_CXX_COMPILER'
    cache = (folder / 'CMakeCache.txt').read_text()
    path = Path(re.search(rf'^{compiler}:[^=]+=(.*)$', cache, re.M)[1])
    version = sp.check_output([path, '--version'], text=True).splitlines()
    for entry, key in [('final', baseline)] + [('v'+k, k) for k in configs]:
        library = folder / f'libentry_{entry}.a'
        if cuda:
            sass = sp.check_output([path.with_name('cuobjdump'), '-sass', library], text=True)
            if sass.count('Function :') != 1:
                raise ValueError('Select one GPU architecture for the single kernel')
            arch = re.search(r'arch = (sm_\w+)', sass)[1]
            halves = re.findall(r'/\* 0x([0-9a-f]{16}) \*/', sass)
            code = b''.join(int(n, 16).to_bytes(8, 'little') for n in halves)
        else:
            arch = os.uname().machine + '-native'
            obj, = (folder / 'CMakeFiles' / f'entry_{entry}.dir').rglob('*.cpp.o')
            sp.run(['objcopy', '-O', 'binary', '-j', '.text', obj, folder / 'primary.text'], check=True)
            code = (folder / 'primary.text').read_bytes()
        if not code:
            raise ValueError(f'No code fingerprint for {entry}')
        yield dict(backend=backend, batch=batch, executable_sha256=exe, source_sha256=digest(source(ROOT, configs.get(key, {}))),
                   config_id=key, arch=arch, toolchain=version[-1 if cuda else 0],
                   region='kernel' if cuda else 'primary_text', code_bytes=len(code), code_sha256=sha256(code).hexdigest())


def parse(text, entries, team):
    """Require the checked, complete output and independently recompute the medians."""
    lines = text.splitlines()
    if '# Boundary checks passed.' not in lines:
        raise ValueError('Missing boundary checks')
    if team:
        cpus = '# CPUs: ' + ' '.join(map(str, sorted(team)))
        if f'# Threads: {len(team)}' not in lines or cpus not in lines:
            raise ValueError('Unexpected OpenMP placement')
    raw, summary = {}, {}
    for line in lines:
        if line.startswith('# trials\t'):
            _, label, run, name, *times = line.split('\t')
            key = label, int(run), name
            values = list(map(float, times))
            if key in raw or len(values) != 51 or not all(math.isfinite(x) and x > 0 for x in values):
                raise ValueError(f'Bad trials for {key}')
            raw[key] = values
        elif line.startswith(('words\t', 'letters\t')):
            label, run, name, us = line.split('\t')
            key = label, int(run), name
            if key in summary:
                raise ValueError(f'Duplicate summary for {key}')
            summary[key] = float(us)
    expected = {(label, r, name) for label in ('words', 'letters') for r in (1, 2, 3) for name in entries}
    if raw.keys() != expected or summary.keys() != expected:
        raise ValueError('Incomplete comparison')
    for key, values in raw.items():
        if not math.isclose(statistics.median(values), summary[key], rel_tol=5.1e-6):
            raise ValueError(f'Median mismatch for {key}')
    return raw


def throttles():
    counters = Path('/sys/fs/cgroup/cpu.stat')
    if counters.exists():
        return int(dict(line.split() for line in counters.read_text().splitlines()).get('nr_throttled', -1))
    return -1


def sources(configs):
    """Reject reuse after any compared implementation or the timing driver changes."""
    paths = {source(ROOT, f) for f in configs.values()}
    paths.update(ROOT / p for p in ('levenshtein.cpp', 'bench/compare.cpp', 'bench/list.hpp',
                                    'bench/compare.cmake', 'CMakeLists.txt', 'experiments/entries.cmake'))
    return {str(p.relative_to(ROOT)): digest(p) for p in sorted(paths)}


def measure(args, compiled):
    files = {digest(p): p for p in args.input}
    cpus = list(map(int, args.cpus.split(',')))
    team = cpus if args.backend == 'omp' else []
    if len(set(cpus)) != len(cpus) or not set(cpus) <= os.sched_getaffinity(0) or (not team and len(cpus) != 1):
        raise ValueError('Supply distinct allowed cores, one for serial or CUDA')
    env = dict(os.environ, OMP_NUM_THREADS=str(len(cpus)), OMP_DYNAMIC='false',
               OMP_PROC_BIND='close', OMP_PLACES=','.join('{%d}' % c for c in cpus))
    if args.built:
        args.out.mkdir(parents=True)
        shutil.copyfile(args.built / 'builds.tsv', args.out / 'builds.tsv')
    if any((args.out / name).exists() for name in ('series.tsv', 'samples.tsv', 'receipt.sha256')):
        raise FileExistsError('Refusing to overwrite a measurement')
    series = []
    partial = args.out / 'samples.partial'
    with partial.open('w') as out:
        writer = csv.writer(out, delimiter='\t', lineterminator='\n')
        writer.writerow(['series_id', 'round', 'trial', 'us'])
        for batch, (base, configs, cases) in enumerate(compiled, 1):
            folder = (args.built or args.out) / str(batch)
            exe = folder / 'bin/compare'
            info = json.loads((folder / 'batch.json').read_text())
            mapping = {'final': base, 'final-control': base, **{'v'+k: k for k in configs}}
            if (info['entries'] != list(mapping) or info['sha256'] != digest(exe)
                    or info['baseline'] != base or info['sources'] != sources(configs)):
                raise ValueError('Batch or binary changed since build')
            for name, (sha, repeats, workers) in cases.items():
                if sha not in files or (workers and int(workers) != len(cpus)):
                    raise ValueError(f'Missing matching input or wrong CPU count: {name}')
                for rep in range(1, repeats + 1):
                    before = throttles()
                    text = sp.check_output(['taskset', '-c', args.cpus, exe, files[sha]], env=env, text=True)
                    after = throttles()
                    gap = after - before if 0 <= before <= after else None
                    data = parse(text, mapping, team)
                    compiler, = [l.removeprefix('# Toolchain: ') for l in text.splitlines() if l.startswith('# Toolchain: ')]
                    for label in ('words', 'letters'):
                        for position, (entry, key) in enumerate(mapping.items(), 1):
                            sid = len(series) + 1
                            series.append(dict(series_id=sid, system=args.system, backend=args.backend, batch=batch,
                                               executable_sha256=info['sha256'], compiler=compiler, affinity=args.cpus,
                                               input=name, input_sha256=sha, transform=label, process=rep,
                                               entry_index=position, config_id=key, control=int(entry=='final-control'),
                                               scope='call', throttles=gap, status=args.timing if gap == 0 else 'noisy'))
                            for r in (1, 2, 3):
                                writer.writerows((sid, r, j, us) for j, us in enumerate(data[label, r, entry], 1))
                    print(f'{args.system} {args.backend} batch {batch} {name} process {rep}: checked, throttles={gap}')
    partial.rename(args.out / 'samples.tsv')
    write(args.out / 'series.tsv', series)
    with (args.out / 'receipt.sha256').open('x') as out:
        out.write(snapshot(args.manifest, args.out))


def execute(args):
    args.out = args.out.resolve()
    compiled = list(batches(args.manifest, args.backend))
    if args.stage == 'build':
        args.out.mkdir(parents=True)
        builds = []
        for i, (base, configs, _) in enumerate(compiled, 1):
            folder = args.out / str(i)
            sha = build(args, folder, configs)
            builds.extend(fingerprints(folder, args.backend, i, base, configs, sha))
            meta = dict(baseline=base, sources=sources(configs), sha256=sha,
                        entries=['final', 'final-control'] + ['v'+k for k in configs])
            (folder / 'batch.json').write_text(json.dumps(meta))
        write(args.out / 'builds.tsv', builds)
    else:
        measure(args, compiled)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', choices=['build', 'measure'])
    parser.add_argument('manifest', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--backend', required=True, choices=['omp', 'serial', 'cuda'])
    parser.add_argument('--third', type=Path, default=ROOT / 'third_party')
    parser.add_argument('--sm', default='native')
    parser.add_argument('-j', '--jobs', type=int, default=2)
    parser.add_argument('--cpus', help='comma-separated core IDs in binding order')
    parser.add_argument('--built', type=Path, help='reuse binaries from this build; measure into a fresh output')
    parser.add_argument('--input', nargs='+', type=Path)
    parser.add_argument('--system')
    parser.add_argument('--timing', choices=['exploratory', 'reserved'], default='exploratory')
    args = parser.parse_args()
    if args.stage == 'measure' and not (args.input and args.cpus and args.system):
        parser.error('measure needs --input, --cpus and --system')
    if args.stage == 'build' and args.built:
        parser.error('--built only applies to measure')
    if (args.stage == 'build' or args.built) and args.out.exists():
        parser.error('use a new output directory')
    try:
        execute(args)
    except (ValueError, sp.CalledProcessError) as exc:
        if args.out.is_dir():
            record = dict(backend=args.backend, stage=args.stage, status='failed', reason=str(exc))
            with (args.out / 'failures.tsv').open('a') as f:
                writer = csv.DictWriter(f, fieldnames=list(record), delimiter='\t', lineterminator='\n')
                if not f.tell():
                    writer.writeheader()
                writer.writerow(record)
        raise


if __name__ == '__main__':
    main()
