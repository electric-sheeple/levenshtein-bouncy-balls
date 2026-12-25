"""Measure a 2×2 interaction within each process, executable and fixed setting.

Example: interactions.py PLAN --x LEV_CPU_SORT_SHORT OFF prefix --y LEV_CPU_TEXTS auto bounded
The first digit is x, the second y. All effects are percentage changes in
elapsed time (negative is faster). The no-interaction prediction assumes
multiplicative effects; residual_pct compares the observed 11 to that prediction.
"""
import argparse
from contextlib import closing
import csv
from itertools import groupby
from pathlib import Path
import sqlite3
import sys

from load import load


CALL = ('system backend affinity batch executable_sha256 compiler input input_sha256 '
        'transform scope process status throttles source_sha256').split()


def pct(after, before):
    return 100 * (after / before - 1)


def interactions(db, x, y):
    axes = [r[1] for r in db.execute('PRAGMA table_info(configs)') if r[1].startswith('lev_')]
    a, a0, a1 = x
    b, b0, b1 = y
    a, b = a.lower(), b.lower()
    if a not in axes or b not in axes or a == b or a0 == a1 or b0 == b1:
        raise ValueError('Specify two distinct configuration axes with two levels each')
    fixed = [k for k in axes if k not in (a, b)]
    query = db.cursor()
    query.row_factory = sqlite3.Row
    query.execute(f"""
        SELECT m.*, source_sha256, c.* FROM medians m
        JOIN builds USING (backend,batch,executable_sha256,config_id)
        JOIN configs c USING (backend,config_id)
        WHERE c.entry IS NULL
        ORDER BY {','.join(CALL)},entry_index
    """)
    levels = [(a0, b0), (a1, b0), (a0, b1), (a1, b1)]
    for key, group in groupby(query, lambda r: tuple(r[k] for k in CALL)):
        base, duplicate, *others = group  # Order and completeness checked by load().
        cells = {}
        for r in [base, *others]:
            level = str(r[a]), str(r[b])
            if level in levels:
                fixed_values = tuple(r[k] for k in fixed)
                cells.setdefault(fixed_values, {})[level] = r
        for settings, cell in cells.items():
            if len(cell) != 4:
                continue  # Never fill a missing corner from a different batch.
            corners = [cell[level] for level in levels]
            t00, t10, t01, t11 = (r['median_us'] for r in corners)
            predicted = t10 * t01 / t00
            yield dict(zip(CALL, key), x=a, x0=a0, x1=a1, y=b, y0=b0, y1=b1,
                       **dict(zip(fixed, settings)),
                       **{'id_' + k: r['config_id'] for k, r in zip(('00', '10', '01', '11'), corners)},
                       us_00=t00, us_10=t10, us_01=t01, us_11=t11,
                       x_at_y0_pct=pct(t10, t00), x_at_y1_pct=pct(t11, t01),
                       y_at_x0_pct=pct(t01, t00), y_at_x1_pct=pct(t11, t10),
                       combined_pct=pct(t11, t00), predicted_us=predicted, residual_pct=pct(t11, predicted),
                       baseline_id=base['config_id'], duplicate_pct=pct(duplicate['median_us'], base['median_us']),
                       max_round_span_pct=max(r['round_span_pct'] for r in [base, duplicate, *corners]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('plan', type=Path)
    for axis in ('--x', '--y'):
        parser.add_argument(axis, nargs=3, required=True, metavar=('AXIS', 'FROM', 'TO'))
    args = parser.parse_args()
    results = sorted(p.parent for p in args.plan.glob('*/series.tsv'))
    with closing(load(args.plan, results)) as db:
        writer = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
        n = 0
        for n, row in enumerate(interactions(db, args.x, args.y), 1):
            if n == 1:
                writer.writerow(['study', *row])
            writer.writerow([args.plan, *row.values()])
        if not n:
            parser.error('No complete 2×2 contrast in a single batch')
