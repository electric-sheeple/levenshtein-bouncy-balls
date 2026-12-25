"""Expand independent tuning scans without invoking CMake or running workloads."""
import argparse
import csv
from hashlib import sha256
from itertools import product
import json
from pathlib import Path
import re


CPU = ('LEV_CPU_PACKS', 'LEV_CPU_TEXTS', 'LEV_CPU_SORT_SHORT', 'LEV_CPU_TRIM')
PROFILE = 'LEV_GPU_PROFILE'
SPLIT = 'LEV_HYBRID_MIN_WORDS'
RESULTS = Path('results/single-source')
SPECIALISTS = {'multicore': 'multicore.cpp', 'route-a1': 'route_a1.cpp', 'route-a2': 'route_a2.cpp'}


def source(root, flags):
    if 'ENTRY' in flags:
        return root / 'experiments' / SPECIALISTS[flags['ENTRY']]
    return root / 'levenshtein.cpp'


def rows(path):
    with path.open(newline='') as f:
        yield from csv.DictReader(f, delimiter='\t')


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def snapshot(plan, result):
    """Bind local series numbers to one plan and the exact three result files."""
    groups = [(plan, ('inputs', 'configs', 'requests')), (result, ('builds', 'series', 'samples'))]
    return ''.join(f'{digest(folder / (name + ".tsv"))}  {name}.tsv\n'
                   for folder, tables in groups for name in tables)


def cmake(root):
    """Read this project's literal defaults and positional profile table, not general CMake."""
    source = (root / 'CMakeLists.txt').read_text() + '\n' + (root / 'experiments/hybrid/build.cmake').read_text()

    def literal(key):
        value, = re.findall(r'(?m)^set\(' + key + r'\s+([^)]*)\)', source)
        return value.split()

    defaults = {k: literal(k)[0].strip('"') for k in (*CPU[:3], PROFILE, SPLIT)}
    defaults[CPU[3]], = re.findall(r'(?m)^option\(LEV_CPU_TRIM .* (ON|OFF)\)', source)
    if literal('cpu_orders') != ['OFF', 'ON', 'prefix']:
        raise ValueError('CPU order encoding changed')
    keys, = re.findall(r'foreach\(key IN ITEMS (ORDER [^)]+)\)', source)
    axes = ['LEV_GPU_' + x for x in keys.split()]
    profiles = {p: dict(zip(axes, literal('gpu_' + p), strict=True)) for p in literal('gpu_profiles')}
    # Fail closed if the current ORDER, PAIRING, DELAY, PADDING, unroll validation changes shape.
    domains = re.findall(r'set\(domain "([^"]+)"\)', source)
    limits = dict(zip(('ORDER', 'PAIRING', 'DELAY', 'PADDING', 'UNROLL'), domains, strict=True))
    return defaults, profiles, {'LEV_GPU_' + k: limits['UNROLL' if k.endswith('_UNROLL') else k]
                                for k in keys.split()}


def resolve(spec, backend, request):
    defaults, profiles, gpu = spec
    if backend not in ('serial', 'omp', 'cuda', 'hybrid'):
        raise NotImplementedError('backend outside pilot')
    if 'ENTRY' in request:
        entry = request['ENTRY']
        if len(request) != 1:
            raise ValueError('ENTRY is a fixed comparison, not a tuning axis')
        if entry != 'final':
            if (backend == 'hybrid' or entry not in SPECIALISTS
                    or (entry == 'route-a2') != (backend == 'cuda')):
                raise NotImplementedError(f'No specialist {entry} on {backend}')
            return dict(ENTRY=entry)
        request = {}
    settings = {}
    if backend in ('serial', 'omp', 'hybrid'):
        settings.update({k: request.get(k, defaults[k]) for k in CPU})
        if not re.fullmatch('[0-8]', settings[CPU[0]]):
            raise ValueError(CPU[0])
        texts = settings[CPU[1]]
        if texts not in ('auto', 'bounded') and (not re.fullmatch('0|[2-9]|[1-9][0-9]+', texts) or int(texts) > 65536):
            raise ValueError(CPU[1])
        if settings[CPU[2]] not in ('OFF', 'ON', 'prefix'):
            raise ValueError(CPU[2])
        if settings[CPU[3]] not in ('OFF', 'ON'):
            raise ValueError(CPU[3])
    if backend in ('cuda', 'hybrid'):
        name = request.get(PROFILE, defaults[PROFILE])
        if name not in profiles:
            raise ValueError(PROFILE)
        for k, domain in gpu.items():
            settings[k] = request.get(k) or profiles[name][k]
            if not re.fullmatch(domain, settings[k]):
                raise ValueError(k)
    if backend == 'hybrid':
        threshold = settings[SPLIT] = request.get(SPLIT, defaults[SPLIT])
        if threshold and (not re.fullmatch('0|[1-9][0-9]*', threshold) or int(threshold) > 65536):
            raise ValueError(SPLIT)
    allowed = set(settings) | ({PROFILE} if backend in ('cuda', 'hybrid') else set())
    if set(request) - allowed:
        raise NotImplementedError('unmapped axes: ' + ','.join(sorted(set(request) - allowed)))
    return settings


def scans(path):
    grouped = {}
    for row in rows(path):
        key = row['scan'], row['backend']
        axes = grouped.setdefault(key, {})
        k = row['setting']
        if k in axes:
            raise ValueError(f'Duplicate {key} {k}')
        axes[k] = row['values'].split(',')
        if len(set(axes[k])) != len(axes[k]):
            raise ValueError(f'Duplicate value in {key} {k}')
    for (scan, backend), axes in grouped.items():
        for values in product(*axes.values()):
            yield scan, backend, dict(zip(axes, values))


def workload(root, name):
    """Use a real list or the metadata for an E9/E10 full list."""
    path = Path(name)
    if path.is_file():
        data = path.read_bytes()
        words = data.removesuffix(b'\n').split(b'\n')
        if len(words) < 2 or any(not w or b'\0' in w for w in words):
            raise ValueError(f'Expected at least two nonempty words without NUL: {name}')
        return dict(input=path.stem, sha256=sha256(data).hexdigest(), words=len(words),
                    pairs=len(words) * (len(words) - 1) // 2, min_bytes=min(map(len, words)),
                    max_bytes=max(map(len, words)),
                    over64=sum(len(w) > 64 for w in words), total_bytes=sum(map(len, words)),
                    runs=sum(len(set(w)) == 1 for w in words),
                    uniform_short=sum(len(w) <= 64 and len(set(w)) == 1 for w in words))
    for study in ('e9', 'e10'):
        for data in rows(root / RESULTS / study / 'inputs.tsv'):
            if data['input'] == name:
                # E9 has total runs, E11 distinguishes short ones on overlapping inputs.
                for meta in rows(root / RESULTS / 'e11/inputs.tsv'):
                    if meta['mode'] == 'full' and meta['sha256'] == data['sha256']:
                        data['uniform_short'] = meta['uniform_short']
                        break
                return data
    raise ValueError(f'No E9/E10 input: {name}')


def context(backend, settings, case, workers):
    """Conservative: absence from inactive does NOT establish a path ran."""
    if 'ENTRY' in settings:
        return settings['ENTRY'], ''
    words, longs = int(case['words']), int(case['over64'])
    inactive = []
    route = backend
    if backend in ('omp', 'serial'):
        if workers == 1 or backend == 'serial':
            inactive.append(CPU[1])
        # Every uniform word is peeled first. Bound nonuniform long count from below.
        short_runs = int(case.get('uniform_short', 0))
        max_long_runs = int(case.get('runs', words)) - short_runs
        # A mixed band can use bounded splitting from 32 ranked short words.
        if words - longs - short_runs < 32 and (longs == words or longs > max_long_runs):
            inactive.append(CPU[1])
        # With even one ranked long word, prefix can still partition an
        # otherwise all-long list. Don't mark it as a dead-code control.
        if not longs and words - short_runs < 2:
            inactive.append(CPU[2])
        if longs == words:
            inactive.extend((CPU[0], CPU[3]))
    elif backend == 'cuda':
        if words - longs < 2:
            inactive.extend(('LEV_GPU_PAIRING', 'LEV_GPU_SHORT_UNROLL'))
        if not longs:
            # DELAY still affects the upload guard even without waves.
            inactive.extend(('LEV_GPU_WAVE_UNROLL', 'LEV_GPU_TAIL_UNROLL'))
    else:
        threshold = settings[SPLIT]
        route = 'three_way' if threshold and words >= int(threshold) else 'original'
        # This is the wrapper choice, not proof either queue received work.
    return route, ','.join(sorted(set(inactive)))


def identity(backend, settings):
    payload = json.dumps({'backend': backend, **settings}, sort_keys=True)
    return sha256(payload.encode()).hexdigest()[:16]


def plan(root, cases, workers=None, processes=1, path=None):
    if processes < 1 or (workers is not None and workers < 1):
        raise ValueError('Worker and process counts must be positive')
    if len({c['input'] for c in cases}) != len(cases):
        raise ValueError('Input names must be distinct')
    spec = cmake(root)
    default_sha = digest(root / 'levenshtein.cpp')
    configs, requests = {}, []

    def register(backend, settings):
        key = identity(backend, settings)
        config = {'backend': backend, **settings}
        if configs.setdefault(key, config) != config:
            raise RuntimeError('config id collision')
        return key

    for scan, backend, flags in scans(path or root / RESULTS / 'retest.tsv'):
        team = 1 if backend == 'serial' else None if backend == 'cuda' else workers
        row = dict(scan=scan, backend=backend, requested=json.dumps(flags, sort_keys=True, separators=(',', ':')),
                   workers=team, source_sha256=default_sha, baseline_id='', config_id='', legality='legal',
                   reason='', route='', inactive_axes='', processes=processes, runs=3, trials=51,
                   scope='call', observation='unmeasured')
        try:
            settings = resolve(spec, backend, flags)
        except (ValueError, NotImplementedError) as err:
            row.update(legality='invalid' if isinstance(err, ValueError) else 'unsupported',
                       reason=str(err), processes=0)
        else:
            if 'ENTRY' in settings:
                row['source_sha256'] = digest(source(root, settings))
            row['baseline_id'] = register(backend, resolve(spec, backend, {}))
            row['config_id'] = register(backend, settings)
        for case in cases:
            if row['legality'] == 'legal':
                row['route'], row['inactive_axes'] = context(backend, settings, case, team)
            requests.append(dict(request_id=len(requests) + 1, input=case['input'],
                                 input_sha256=case['sha256'], **row))
    if not requests:
        raise ValueError('No requests')
    axes = ('ENTRY', *CPU, *spec[2], SPLIT)
    return [dict(config_id=key, backend=entry['backend'], **{k: entry.get(k) for k in axes})
            for key, entry in configs.items()], requests


def write(out, records):
    fields = dict.fromkeys(k for row in records for k in row)
    # Avoid a trailing tab on rows with an empty last field (e.g. CPU configs).
    last = next(reversed(fields), None)
    quote = csv.QUOTE_ALL if any(r.get(last) in ('', None) for r in records) else csv.QUOTE_MINIMAL
    with out.open('x', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=list(fields), delimiter='\t', lineterminator='\n', quoting=quote)
        writer.writeheader()
        writer.writerows(records)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('out', type=Path, help='new directory')
    parser.add_argument('--input', nargs='+', default=['standard'], help='files or E9/E10 labels')
    parser.add_argument('--workers', type=int, help='OpenMP team size (empty = unknown)')
    parser.add_argument('--processes', type=int, default=1, help='external repetitions per unique cell')
    parser.add_argument('--scans', type=Path, help='alternative retest.tsv')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    cases = [workload(root, name) for name in args.input]
    configs, requests = plan(root, cases, args.workers, args.processes, args.scans)
    args.out.mkdir(parents=True)
    write(args.out / 'inputs.tsv', cases)
    write(args.out / 'configs.tsv', configs)
    write(args.out / 'requests.tsv', requests)
    requested = {r['config_id'] for r in requests if r['config_id']}
    print(f'{len(requests)} requests, {len(requested)} configurations + {len(configs)-len(requested)} extra baselines, '
          f'{sum(r["legality"] != "legal" for r in requests)} invalid/unsupported')
