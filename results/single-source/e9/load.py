"""Check the E9 TSVs and optionally create a SQLite database from them."""
import argparse
import csv
from pathlib import Path
import sqlite3
from statistics import median

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('database', nargs='?', type=Path, help='new SQLite file (default: validate in memory)')
args = parser.parse_args()
here = Path(__file__).resolve().parent
db = sqlite3.connect(':memory:')
db.execute('PRAGMA foreign_keys=ON')
db.executescript((here / 'schema.sql').read_text())
for table in ('systems', 'inputs', 'variants', 'builds', 'sweep', 'standard', 'series', 'samples'):
    with (here / f'{table}.tsv').open(newline='') as f:
        rows = csv.reader(f, delimiter='\t')
        columns = db.execute(f'SELECT * FROM {table} LIMIT 0').description
        if next(rows) != [col[0] for col in columns]:
            raise ValueError(f'Wrong header for {table}')
        placeholders = ','.join('?' for _ in columns)
        db.executemany(f'INSERT INTO {table} VALUES ({placeholders})',
                       ([None if v == 'NA' else v for v in row] for row in rows))
db.commit()

# Verify every aggregate against the individual sweep trials, including the duplicate control.
query = """SELECT series_id, trials, r1_us, r2_us, r3_us, median_us
           FROM sweep LEFT JOIN series USING (study, system, input, variant, control)"""
for key, trials, *stored in db.execute(query):
    measured = []
    for r in (1, 2, 3):
        data = db.execute('SELECT trial, us FROM samples WHERE series_id=? AND round=? ORDER BY trial', (key, r))
        values = list(data)
        if [trial for trial, _ in values] != list(range(1, trials + 1)):
            raise ValueError(f'Incomplete trials for series {key}, round {r}')
        measured.append(median(us for _, us in values))
    if [*measured, median(measured)] != stored:
        raise ValueError(f'Wrong medians for series {key}')

print('Verified', db.execute('SELECT count(*) FROM calls').fetchone()[0], 'sweep calls')
if args.database:
    args.database.touch(exist_ok=False)
    dest = sqlite3.connect(args.database)
    db.backup(dest)
    dest.close()
db.close()
