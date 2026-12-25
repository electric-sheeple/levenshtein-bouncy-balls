"""Validate one manifest and its completed execution directories. Optionally save SQLite or emit a psql import."""
import argparse
import csv
from pathlib import Path
import sqlite3
import sys


def load(plan, results):
    db = sqlite3.connect(':memory:')
    db.execute('PRAGMA foreign_keys=ON')
    db.executescript(Path(__file__).with_name('schema.sql').read_text())
    offsets = []
    for table in ('configs', 'requests', 'builds', 'series', 'samples'):
        names = [c[0] for c in db.execute(f'SELECT * FROM {table} LIMIT 0').description]
        places = ','.join('?' for _ in names)
        for i, folder in enumerate([plan] if table in ('requests', 'configs') else results):
            with (folder / f'{table}.tsv').open(newline='') as f:
                data = csv.reader(f, delimiter='\t')
                if [x.lower() for x in next(data)] != names:
                    raise ValueError(f'Wrong header for {table} in {folder}')
                if table == 'series':
                    # Each output numbers its own series from 1.
                    offsets.append(db.execute('SELECT coalesce(max(series_id),0) FROM series').fetchone()[0])

                def records():
                    for row in data:
                        if table in ('series', 'samples'):
                            row[0] = int(row[0]) + offsets[i]
                        yield [v if v != '' else None for v in row]

                db.executemany(f'INSERT INTO {table} VALUES ({places})', records())
    db.commit()
    def count(table):
        return db.execute(f'SELECT count(*) FROM {table}').fetchone()[0]

    if db.execute('''SELECT 1 FROM series s GROUP BY system, backend, batch, executable_sha256, compiler,
                    affinity, input, input_sha256, transform, process
                    HAVING count(*) <> 1+(SELECT count(*) FROM builds b WHERE b.backend=s.backend
                      AND b.batch=s.batch AND b.executable_sha256=s.executable_sha256)''').fetchone():
        raise ValueError('Missing entry in a measured batch')
    if not count('series') or count('series') != count('medians'):
        raise ValueError('Missing trials')
    expected = db.execute('SELECT count(*) FROM series WHERE entry_index>2').fetchone()[0]
    if count('effects') != expected or db.execute('''SELECT 1 FROM series GROUP BY system, backend,
        batch, executable_sha256, compiler, affinity, input, input_sha256, transform, process
        HAVING sum(control) <> 1 OR min(entry_index) <> 1 OR max(entry_index) <> count(*)
        OR count(DISTINCT config_id) <> count(*)-1''').fetchone():
        raise ValueError('Incomplete controls')
    if db.execute('''SELECT 1 FROM series JOIN builds USING(backend,batch,executable_sha256,config_id)
        WHERE NOT EXISTS (SELECT 1 FROM requests r WHERE r.backend=series.backend
          AND r.source_sha256=builds.source_sha256 AND r.input=series.input AND r.input_sha256=series.input_sha256
          AND r.processes>=series.process AND r.legality='legal'
          AND (CASE WHEN entry_index<=2 THEN r.baseline_id ELSE r.config_id END)=series.config_id)''').fetchone():
        raise ValueError('Unexpected series for this manifest')
    print(count('series'), 'series,', count('samples'), 'trials,', count('effects'), 'matched effects', file=sys.stderr)
    return db


def postgres(db):
    print(r'\set ON_ERROR_STOP on')
    print('BEGIN; CREATE SCHEMA scan; SET LOCAL search_path = scan;')
    print(Path(__file__).with_name('schema.sql').read_text())
    writer = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    for table in ('configs', 'requests', 'builds', 'series', 'samples'):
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
