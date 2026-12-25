"""Check the E12 trials, emit paired contrasts as TSV and optionally save SQLite."""
import argparse
import csv
from pathlib import Path
import sqlite3
from statistics import median
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('database', type=Path, nargs='?', help='new SQLite file; otherwise check in memory')
args = parser.parse_args()
here = Path(__file__).resolve().parent
db = sqlite3.connect(':memory:')
db.execute('PRAGMA foreign_keys=ON')
db.executescript((here / 'schema.sql').read_text())
for table in ('systems', 'plans', 'inputs', 'series', 'samples'):
    folder = here.parent / 'e11' if table in ('systems', 'plans') else here
    with (folder / f'{table}.tsv').open(newline='') as f:
        rows = csv.reader(f, delimiter='\t')
        names = [col[0] for col in db.execute(f'SELECT * FROM {table} LIMIT 0').description]
        if next(rows) != names:
            raise ValueError(f'Wrong header for {table}')
        placeholders = ','.join('?' for _ in names)
        db.executemany(f'INSERT INTO {table} VALUES ({placeholders})',
                       ([None if v == 'NA' else v for v in row] for row in rows))
db.commit()

# Verify the rotation against the actual candidate list in the E11 driver.
variants = ['e9', 'e9-control', 'tight', 'wide', 'd2', 'e10']
for key, scope, plan, control in db.execute('SELECT series_id,scope,plan,control FROM series'):
    trials = 51 if scope == 'call' else 21
    entries = ['wide', 'wide-control', 'd2'] if scope == 'grid' else variants
    n = len(entries)
    rows = db.execute('SELECT round,trial,position,prepare_us FROM samples WHERE series_id=? ORDER BY round,trial', (key,))
    for i, (r, t, pos, prep) in enumerate(rows):
        if (r-1, t-1) != divmod(i, trials) or not 1 <= pos <= n or (prep is None) != (scope == 'call'):
            raise ValueError(f'Bad trial in series {key}')
        step = pos//2 if pos % 2 else n - pos//2
        offset = step if (i//n) % 2 == 0 else n-1-step
        if entries[(i+offset) % n] != plan + '-control' * control:
            raise ValueError(f'Wrong candidate in series {key}')
if db.execute('SELECT count(*) FROM samples').fetchone()[0] != 50058:
    raise ValueError('Incomplete samples')

values = {}
for system, scope, name, blocks, p, plan, control, r, us in db.execute(
        'SELECT system,scope,input,blocks,pass,plan,control,round,us FROM rounds'):
    key = system, scope, name, blocks
    values.setdefault(key, {}).setdefault(plan + '-control' * control, {})[p, r] = us


def change(a, b):
    return 100 * (b/a - 1)


def report(key, data, a, b, control):
    def passes(label):
        return [median(data[label][p, r] for r in (1, 2, 3)) for p in (1, 2)]

    before, after = passes(a), passes(b)
    drift = list(map(change, passes(control), passes(control + '-control')))
    delta = list(map(change, before, after))
    overall = change(median(before), median(after))
    sign = 1 if overall > 0 else -1
    agree = sum(sign * (data[b][i] - data[a][i]) > 0 for i in data[a])
    clear = agree >= 5 and all(sign*d > max(1, abs(c)) for d, c in zip(delta, drift))
    outcome = ('slower' if sign > 0 else 'faster') if clear else 'unclear'
    metrics = (median(before), median(after), overall, *delta, *drift)
    writer.writerow([*key, a, b, *(f'{x:.3f}' for x in metrics), agree, outcome])


writer = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
writer.writerow('system scope input blocks baseline candidate before_us after_us delta_pct pass1_pct pass2_pct control1_pct control2_pct agreeing_rounds screen'.split())
if len(values) != 45:
    raise ValueError('Missing workload')
for key, data in sorted(values.items()):
    if key[1] == 'grid':
        report(key, data, 'wide', 'd2', 'wide')
    else:
        for plan in variants[2:]:
            report(key, data, 'e9', plan, 'e9')
        report(key, data, 'wide', 'd2', 'e9')
        report(key, data, 'd2', 'e10', 'e9')

if args.database:
    args.database.touch(exist_ok=False)
    dest = sqlite3.connect(args.database)
    db.backup(dest)
    dest.close()
db.close()
