"""Validate one manifest and its completed execution directories. Optionally save SQLite or emit a psql import."""
import argparse
import csv
import math
from pathlib import Path
import sqlite3
import sys

from manifest import identity, snapshot, SPLIT


def append(db, folder, table, offset=0):
    # SQLite affinity alone accepts non-numeric text as positive and fractional trial numbers.
    schema = [(name, kind) for _, name, kind, *_ in db.execute(f'PRAGMA table_info({table})')]
    names = [name for name, _ in schema]
    path = folder / f'{table}.tsv'
    records = []
    # Reusing a binary at another team size need not duplicate its build metadata.
    previous = set(db.execute('SELECT * FROM builds')) if table == 'builds' else set()
    with path.open(newline='') as f:
        data = csv.reader(f, delimiter='\t', strict=True)
        header = [x.lower() for x in next(data, [])]
        if table == 'inputs' and set(header) <= set(names) and len(set(header)) == len(header):
            names = header
        if table == 'configs' and 'entry' not in header:  # pre-specialist manifests
            names.remove('entry')
        if header != names:
            raise ValueError(f'Wrong header in {path}')
        bits = {'INTEGER': 31, 'BIGINT': 63}
        integers = [(names.index(name), bits[kind]) for name, kind in schema if name in names and kind in bits]

        def values():
            for row in data:
                if len(row) != len(names):
                    raise ValueError(f'Wrong field count in {path}:{data.line_num}')
                if table == 'configs':
                    key, backend, *values = row
                    settings = {k.upper(): v for k, v in zip(names[2:], values) if v}
                    if backend == 'hybrid':
                        settings.setdefault(SPLIT, '')
                    if identity(backend, settings) != key:
                        raise ValueError(f'Wrong configuration identity in {path}:{data.line_num}')
                row = [v or None for v in row]
                for i, limit in integers:
                    if row[i] is not None:
                        if not row[i].isdecimal() or int(row[i]).bit_length() > limit:
                            raise ValueError(f'Invalid {names[i]} in {path}:{data.line_num}')
                        row[i] = int(row[i])
                if table in ('series', 'samples'):
                    if not row[0]:
                        raise ValueError(f'Invalid series_id in {path}:{data.line_num}')
                    row[0] += offset
                if table == 'samples':
                    row[3] = float(row[3] or 'nan')
                    if not math.isfinite(row[3]) or row[3] <= 0:
                        raise ValueError(f'Invalid trial time in {path}:{data.line_num}')
                elif table in ('builds', 'series'):
                    records.append(dict(zip(names, row)))
                    if table == 'builds' and tuple(row) in previous:
                        continue
                yield row

        places = ','.join('?' for _ in names)
        db.executemany(f'INSERT INTO {table} ({",".join(names)}) VALUES ({places})', values())
    return records


def validate(db, builds, series):
    # One runner output covers one target and every legal request for its backend.
    targets = {(s['system'], s['backend'], s['compiler'], s['affinity']) for s in series}
    if len(targets) != 1:
        raise ValueError('Expected exactly one target per directory')
    _, backend, _, affinity = targets.pop()
    cpus = list(map(int, affinity.split(',')))
    if len(set(cpus)) != len(cpus) or min(cpus) < 0 or (backend != 'omp' and len(cpus) != 1):
        raise ValueError('Invalid affinity')
    requests = db.execute("""SELECT config_id, baseline_id, source_sha256, input, input_sha256,
                             processes, workers, runs, trials, scope, entry, c.backend
                             FROM requests r LEFT JOIN configs c USING (config_id)
                             WHERE r.backend=? AND legality='legal' ORDER BY request_id""", (backend,))
    sources, cases, cells, defaults, solver = {}, {}, set(), set(), set()
    for key, base, source, name, sha, repeats, workers, runs, trials, scope, entry, mode in requests:
        if mode != backend or not base or repeats < 1 or (runs, trials, scope) != (3, 51, 'call'):
            raise ValueError('Invalid request')
        if workers is not None and workers != len(cpus):
            raise ValueError('Worker count disagrees with affinity')
        if cases.setdefault(name, (sha, repeats)) != (sha, repeats):
            raise ValueError('Inconsistent input or process count')
        if sources.setdefault(key, source) != source:
            raise ValueError('Inconsistent source')
        cells.add((key, name))
        defaults.add(base)
        if not entry:
            solver.add(source)
    if len(defaults) != 1 or len(solver) != 1 or len(cells) != len(cases) * len(sources):
        raise ValueError('Inconsistent or sparse requests')
    base, = defaults
    sources[base], = solver

    # As in run.batches, independently of the current checkout's defaults or solver SHA.
    keys = [k for k in sources if k != base]
    batches = {i // 7 + 1: [base, base, *keys[i:i+7]] for i in range(0, max(1, len(keys)), 7)}
    binaries = {}
    seen = {(b['batch'], b['config_id']) for b in builds}
    if len(builds) != len(keys) + len(batches) or len(seen) != len(builds):
        raise ValueError('Incomplete builds')
    for b in builds:
        batch, exe = b['batch'], b['executable_sha256']
        if (b['backend'] != backend or b['source_sha256'] != sources.get(b['config_id']) or batch not in batches
                or b['config_id'] not in batches[batch] or binaries.setdefault(batch, exe) != exe):
            raise ValueError('Unexpected build for this manifest')

    # UNIQUE + exact domains + expected count also catch an entirely missing process, list or transform.
    expected = 2 * sum(n for _, n in cases.values()) * sum(map(len, batches.values()))
    total, = db.execute('SELECT count(*) FROM series').fetchone()
    if len(series) != expected or max(s['series_id'] for s in series) != total:
        raise ValueError('Incomplete series')
    if len({s['status'] for s in series if s['throttles'] == 0}) > 1:
        raise ValueError('Mixed timing modes')
    invocations = {}
    for s in series:
        batch, name, rep = s['batch'], s['input'], s['process']
        index, gap, status = s['entry_index'], s['throttles'], s['status']
        if (binaries.get(batch) != s['executable_sha256'] or name not in cases
                or cases[name][0] != s['input_sha256'] or rep > cases[name][1]
                or index > len(batches[batch]) or batches[batch][index - 1] != s['config_id']):
            raise ValueError('Unexpected series for this manifest')
        allowed = ('exploratory', 'reserved') if gap == 0 else ('noisy',)
        if status not in allowed or invocations.setdefault((batch, name, rep), (gap, status)) != (gap, status):
            raise ValueError('Inconsistent timing status')


def load(plan, results):
    db = sqlite3.connect(':memory:')
    db.execute('PRAGMA foreign_keys=ON')
    db.executescript(Path(__file__).with_name('schema.sql').read_text())
    append(db, plan, 'inputs')
    append(db, plan, 'configs')
    append(db, plan, 'requests')
    offset = 0
    for folder in results:
        receipt = folder / 'receipt.sha256'
        if not receipt.is_file() or receipt.read_text() != snapshot(plan, folder):
            raise ValueError(f'Missing or mismatched receipt in {folder}')
        builds = append(db, folder, 'builds')
        series = append(db, folder, 'series', offset)
        validate(db, builds, series)
        append(db, folder, 'samples', offset)
        offset += len(series)

    db.commit()
    def count(table):
        return db.execute(f'SELECT count(*) FROM {table}').fetchone()[0]

    if not offset or offset != count('medians'):
        raise ValueError('Missing trials')
    effects = count('effects')
    if effects != db.execute('SELECT count(*) FROM series WHERE entry_index>2').fetchone()[0]:
        raise ValueError('Incomplete controls')
    print(offset, 'series,', count('samples'), 'trials,', effects, 'matched effects', file=sys.stderr)
    return db


def postgres(db):
    print(r'\set ON_ERROR_STOP on')
    print('BEGIN; CREATE SCHEMA scan; SET LOCAL search_path = scan;')
    print(Path(__file__).with_name('schema.sql').read_text())
    writer = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    for table in ('inputs', 'configs', 'requests', 'builds', 'series', 'samples'):
        print(f"COPY {table} FROM STDIN WITH (FORMAT csv, DELIMITER E'\\t');")
        writer.writerows(db.execute(f'SELECT * FROM {table}'))
        print(r'\.')
    print('COMMIT;')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('plan', type=Path)
    parser.add_argument('results', nargs='+', type=Path)
    output = parser.add_mutually_exclusive_group()
    output.add_argument('--sqlite', type=Path, help='new database')
    output.add_argument('--postgres', action='store_true', help='pipe into psql -X')
    args = parser.parse_args()
    db = load(args.plan, args.results)
    if args.sqlite:
        args.sqlite.touch(exist_ok=False)
        dest = sqlite3.connect(args.sqlite)
        db.backup(dest)
        dest.close()
    if args.postgres:
        postgres(db)
    db.close()
