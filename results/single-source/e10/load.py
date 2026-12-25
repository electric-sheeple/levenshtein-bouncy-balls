"""Validate the E10 text tables and optionally materialize a SQLite database."""
import argparse
import csv
from pathlib import Path
import sqlite3
from statistics import median

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('database', type=Path, nargs='?', help='new SQLite file; otherwise check in memory')
args = parser.parse_args()
here = Path(__file__).resolve().parent
db = sqlite3.connect(':memory:')
db.execute('PRAGMA foreign_keys=ON')
db.executescript((here / 'schema.sql').read_text())
for table in ('systems', 'inputs', 'plans', 'builds', 'assembly', 'contrasts',
              'series', 'calls', 'events', 'standard'):
    with (here / f'{table}.tsv').open(newline='') as f:
        rows = csv.reader(f, delimiter='\t')
        names = [col[0] for col in db.execute(f'SELECT * FROM {table} LIMIT 0').description]
        if next(rows) != names:
            raise ValueError(f'Wrong header for {table}')
        placeholders = ','.join('?' for _ in names)
        db.executemany(f'INSERT INTO {table} VALUES ({placeholders})',
                       ([None if v == 'NA' else v for v in row] for row in rows))
db.commit()


def verify(key, table, column, trials, stored):
    medians = []
    for r in (1, 2, 3):
        data = db.execute(f'SELECT trial, {column} FROM {table} WHERE series_id=? AND round=? ORDER BY trial', (key, r))
        values = list(data)
        if [trial for trial, _ in values] != list(range(1, trials + 1)):
            raise ValueError(f'Incomplete trials for {table} series {key}, round {r}')
        medians.append(median(value for _, value in values))
    if median(medians) != stored:
        raise ValueError(f'Wrong median for series {key} {column}')


for key, study, call, prepare, stream in db.execute('SELECT series_id, study, call_us, prepare_us, stream_us FROM series'):
    verify(key, 'calls', 'us', 51, call)
    if study != 'solver':
        verify(key, 'events', 'prepare_us', 21, prepare)
        verify(key, 'events', 'stream_us', 21, stream)
    elif prepare is not None or stream is not None or db.execute('SELECT 1 FROM events WHERE series_id=?', (key,)).fetchone():
        raise ValueError('The solver study has no instrumented run')

plans = {(study, plan): values for study, plan, *values in db.execute('SELECT * FROM plans')}
axes = [c[0] for c in db.execute('SELECT * FROM plans LIMIT 0').description][2:]
for study, a, b, axis in db.execute('SELECT study, baseline, candidate, axis FROM contrasts'):
    changed = [name for name, x, y in zip(axes, plans[study, a], plans[study, b]) if x != y]
    if changed != [axis]:
        raise ValueError(f'{study} {a} -> {b} changes {changed}, expected only {axis}')

if db.execute('''SELECT 1 FROM systems CROSS JOIN contrasts
                 LEFT JOIN effects USING (system, study, input, baseline, candidate)
                 WHERE baseline_id IS NULL''').fetchone():
    raise ValueError('Missing contrast on a measured system')
if db.execute('''SELECT 1 FROM effects JOIN inputs USING (input)
                 WHERE (effect_class IN ('compiler_quirk', 'inactive_control') AND over64 <> words)
                    OR (effect_class IN ('inactive_control', 'algorithm', 'layout') AND NOT same_kernel)
                    OR (effect_class = 'algorithm' AND over64 = words)''').fetchone():
    raise ValueError('Contrast does not isolate the indicated effect')
if db.execute('''SELECT 1 FROM assembly JOIN systems USING (system)
                 GROUP BY system, study, plan
                 HAVING count(DISTINCT ptx_sha256) <> 1
                     OR count(DISTINCT ptx_loop_normalized_sha256) <> 1
                     OR sum(ptxas = nvcc) <> 1''').fetchone():
    raise ValueError('Assembler comparison needs identical PTX and one native build')
if db.execute('''SELECT 1 FROM assembly a JOIN systems USING (system)
                 JOIN builds b USING (system, study, plan)
                 WHERE a.ptxas = nvcc AND (a.code_sha256 <> b.code_sha256
                     OR a.loop_offset_bytes <> b.loop_offset_bytes OR a.loop_sha256 <> b.loop_sha256
                     OR a.registers <> b.registers OR a.shared_bytes <> b.shared_bytes)''').fetchone():
    raise ValueError('Native reassembly differs from the measured build')

for table in ('calls', 'events', 'standard', 'choices', 'assembly', 'effects'):
    print(table, db.execute(f'SELECT count(*) FROM {table}').fetchone()[0])
if args.database:
    args.database.touch(exist_ok=False)
    dest = sqlite3.connect(args.database)
    db.backup(dest)
    dest.close()
db.close()
