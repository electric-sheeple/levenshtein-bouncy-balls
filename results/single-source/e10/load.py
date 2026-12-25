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
for table in ('inputs', 'plans', 'builds', 'series', 'calls', 'events', 'standard'):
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

for table in ('calls', 'events', 'standard', 'choices'):
    print(table, db.execute(f'SELECT count(*) FROM {table}').fetchone()[0])
if args.database:
    args.database.touch(exist_ok=False)
    dest = sqlite3.connect(args.database)
    db.backup(dest)
    dest.close()
db.close()
