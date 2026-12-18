#!/usr/bin/env python3
"""Build the single-source site's evidence model, or verify it offline with --check.

--refresh imports the pinned E7 source and result tables from a checkout with
the experiment/e7-edge-observations history. A normal site clone only needs
the archived TSVs. The displayed times are list-call medians, never path costs.
"""

import argparse
import csv
import hashlib
import io
import json
import re
import subprocess
from collections import defaultdict
from decimal import Decimal
from pathlib import Path
from statistics import median

ROOT = Path(__file__).resolve().parents[1]
SITE = ROOT / 'docs/map'
EVIDENCE = SITE / 'evidence'
SOLVER = SITE / 'levenshtein.cpp'
OUTPUT = SITE / 'measurements.json'
REVISION = '33b88ffbbaef22fd11a0b79ce4b7a89854da6c37'
RESULTS = 'e378c0ed17bf054e290b4cbef87c0d9dd9aa3924'
SOURCE_SHA = '8eb61173a8df9bbca4e5222e44b281539f4f6337bef158144ae1c5eb0a1e5292'
HOSTS = {
    # CPU name, team workers, logical width of a 64-bit register, GPU name.
    'freyja': ('ryzen', 16, 8, 'ada'),
    'i9': ('i9', 16, 8, 'titan'),
    'gb10': ('gb10', 20, 2, 'spark'),
}
LISTS = {
    'standard': dict(words=72, pairs=2556, min=3, max=750),
    'short': dict(words=256, pairs=32640, min=3, max=15),
    'mixed': dict(words=96, pairs=4560, min=11, max=160),
}
INPUTS = ('words', 'letters')
TABLES = ('unified', 'teams', 'unified-builds', 'policy', 'work', 'timings', 'builds')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def refresh():
    """Publish only the GPU baseline from the earlier four-way comparisons."""
    def snapshot(ref, path):
        return subprocess.check_output(['git', 'show', f'{ref}:{path}'], cwd=ROOT)

    source = snapshot(REVISION, 'levenshtein.cpp')
    require(hashlib.sha256(source).hexdigest() == SOURCE_SHA, 'Unexpected solver revision')
    EVIDENCE.mkdir(exist_ok=True)
    SOLVER.write_bytes(source)
    for name in TABLES:
        raw = snapshot(RESULTS, 'results/single-source/e7/' + name + '.tsv')
        if name in ('timings', 'builds'):
            rows = csv.DictReader(io.StringIO(raw.decode()), delimiter='\t')
            keys = [k for k in rows.fieldnames if k not in ('once_us', 'joint_us', 'e5_us')]
            subset = io.StringIO()
            writer = csv.DictWriter(subset, keys, delimiter='\t', lineterminator='\n', extrasaction='ignore')
            writer.writeheader()
            if name == 'timings':
                writer.writerows(r for r in rows if r['backend'] == 'cuda' and r['list'] in LISTS)
            else:
                writer.writerows(r for r in rows if r['variant'] == 'e6')
            raw = subset.getvalue().encode()
        (EVIDENCE / (name + '.tsv')).write_bytes(raw)


def records(name):
    with (EVIDENCE / (name + '.tsv')).open(newline='') as f:
        yield from csv.DictReader(f, delimiter='\t')


def unique(name, *keys):
    result = {}
    for row in records(name):
        key = tuple(row[k] for k in keys)
        require(key not in result, f'{name}: duplicate {key}')
        result[key] = row
    return result


def checked_time(row, key):
    value = Decimal(row[key + '_us'])
    require(value.is_finite() and value > 0, f'Invalid time: {row}')
    return value


def coverage():
    """Forced widths are serial routing probes, not measured hardware utilization."""
    rows = unique('work', 'width', 'list', 'input', 'policy')
    result = {}
    for width in ('2', '8'):
        result[width] = {}
        for name, info in LISTS.items():
            result[width][name] = {}
            for sample in INPUTS:
                modes = [rows[width, name, sample, p] for p in ('none', 'fixed', 'unified')]
                final = modes[-1]
                routes = {k: int(final[k]) for k in ('runs', 'packed', 'staged', 'disjoint', 'plain', 'eligible')}
                require(min(routes.values()) >= 0 and sum(routes.values()) == info['pairs'], f'Bad pair count: {final}')
                for row in modes:
                    require(int(row['pairs']) == info['pairs'] and all(row[k] == final[k] for k in routes),
                            f'Policy changed the route mix: {row}')
                full, fixed, active = (int(row['block_bytes']) for row in modes)
                require(0 <= active <= fixed <= full, f'Bad clipping volume: {final}')
                inspected, probes, tightened = (int(final[k]) for k in ('inspected', 'probes', 'tightened'))
                require(0 <= tightened <= probes <= inspected, f'Bad probe counts: {final}')
                result[width][name][sample] = dict(
                    routes, pairs=info['pairs'], blockBytes=active, fixedBlockBytes=fixed,
                    unprunedBlockBytes=full, inspected=inspected, probes=probes, tightened=tightened)
    return result


def build():
    require(hashlib.sha256(SOLVER.read_bytes()).hexdigest() == SOURCE_SHA, 'Solver does not match E7')
    builds = unique('unified-builds', 'host', 'backend', 'variant')
    measured = unique('builds', 'host', 'variant')
    policy = unique('policy', 'host', 'backend', 'list', 'input')
    runs = defaultdict(list)
    for table in ('unified', 'teams', 'timings'):
        for row in records(table):
            runs[table, row['host'], row['backend'], row['list'], row['input']].append(row)

    targets = {}
    for host, (cpu, workers, width, gpu) in HOSTS.items():
        for backend, target, count in (('serial', cpu + '-1', 1), ('omp', f'{cpu}-{workers}', workers),
                                       ('cuda', gpu, 1)):
            current = builds[host, backend, 'unified']
            baseline = builds[host, backend, 'e6']
            require(current['source_sha256'] == SOURCE_SHA and re.fullmatch('[a-f0-9]{64}', current['sha256']),
                    f'Wrong E7 build: {target}')
            code = dict(bytes=int(current['bytes']), sha256=current['sha256'], baselineSha256=baseline['sha256'])
            is_gpu = backend == 'cuda'
            if is_gpu:
                # The timing belongs to E6, not a second run with the E7 entry.
                timed = measured[host, 'e6']
                require(timed['cuda_code_sha256'] == baseline['sha256'] == current['sha256']
                        and timed['source_sha256'] == baseline['source_sha256']
                        and int(timed['cuda_code_B']) == int(baseline['bytes']) == code['bytes'],
                        f'Timed kernel does not match E7: {target}')
            times, controls = {}, {}
            targets[target] = dict(backend=backend, workers=count, width=32 if is_gpu else width,
                                   code=code, times=times, policy=controls)
            for name in LISTS:
                times[name] = {}
                repeated = backend == 'omp' and name == 'standard'
                table = 'timings' if is_gpu else 'teams' if repeated else 'unified'
                rounds = (5 if name == 'standard' else 3) if is_gpu else 8 if repeated else 4
                for sample in INPUTS:
                    key = (host, backend, name, sample)
                    rows = sorted(runs[(table,) + key], key=lambda r: int(r['round']))
                    require([int(r['round']) for r in rows] == list(range(1, rounds + 1)), f'Missing rounds: {key}')
                    require(all(r['workers'] == ('-' if is_gpu else str(count)) and int(r['throttles']) == 0
                                for r in rows), f'Worker count or throttling: {key}')
                    if not is_gpu:
                        order = ''.join({'e6': 'A', 'unified': 'B'}[r['link_first']] for r in rows)
                        require(order == ('ABBABAAB' if repeated else 'ABBA'), f'Wrong link order: {key}')
                    values = [checked_time(r, 'e6' if is_gpu else 'unified') for r in rows]
                    note = ''
                    if is_gpu:
                        note = 'Measured E6 call. Its CUDA kernel has the same instruction bytes as E7.'
                    elif repeated:
                        note = 'Fresh team repeats, separate from the initial four rounds.'
                        if host == 'gb10' and sample == 'words':
                            note += ' Includes a stall near 3 ms, also seen in the duplicate control.'
                        if host == 'freyja' and sample == 'words':
                            note += ' The initial comparison changed sign on repeat; treat it as a tie.'
                    elif target == 'i9-1' and name == 'short':
                        note = 'Sensitive to library link order. These short rows never use pruning.'
                    times[name][sample] = dict(us=float(median(values)), rounds=rounds, samples=list(map(float, values)),
                                               source=f'map/evidence/{table}.tsv', note=note)
                    if backend == 'serial' or repeated:
                        row = policy[key]
                        require(int(row['workers']) == count and int(row['throttled']) == 0
                                and int(row['rounds']) == (5 if name == 'standard' else 3), f'Bad control: {key}')
                        control = {k: float(checked_time(row, k)) for k in ('none', 'fixed', 'adaptive')}
                        controls.setdefault(name, {})[sample] = dict(
                            control, control=float(checked_time(row, 'fixed-control')), rounds=int(row['rounds']))
    # Include the provenance of the downloadable tables, even fields not drawn by the site.
    files = {f'map/evidence/{name}.tsv': hashlib.sha256((EVIDENCE / (name + '.tsv')).read_bytes()).hexdigest()
             for name in TABLES}
    return dict(revision=REVISION[:7], sha256=SOURCE_SHA, results=RESULTS, lists=LISTS, targets=targets,
                coverage=coverage(), files=files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true', help='verify checked-in files without git or network')
    mode.add_argument('--refresh', action='store_true', help='import the pinned source and TSVs from git')
    args = parser.parse_args()
    if args.refresh:
        refresh()
    output = json.dumps(build(), ensure_ascii=False, indent=2) + '\n'
    if args.check:
        require(OUTPUT.read_text() == output, 'Stale measurements.json; regenerate with bench/solver_map.py')
    else:
        OUTPUT.write_text(output)


if __name__ == '__main__':
    main()
