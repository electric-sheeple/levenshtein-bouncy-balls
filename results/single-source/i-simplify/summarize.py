"""Summarize the interleaved team and device runs. Serial uses i-placement/report.py."""

import csv
import sys
from collections import defaultdict
from pathlib import Path
from statistics import median

entries = ('base', 'readable', 'simple', 'skip', 'cut', 'base-control')
expected = {(rep, run, name) for rep in '123' for run in '123' for name in entries}


def summarize(rows, out):
    cells = defaultdict(dict)
    for machine, backend, name, rep, transform, run, entry, us, throttles in rows:
        cell = cells[machine, backend, name, transform]
        point = rep, run, entry
        if point in cell:
            raise ValueError(f'Duplicate measurement: {point}')
        cell[point] = float(us), int(throttles)

    out.writerow(['machine', 'backend', 'input', 'transform', *entries, 'clean'])
    for key, cell in cells.items():
        if cell.keys() != expected:
            raise ValueError(f'Incomplete comparison: {key}')
        dirty = {rep for (rep, _, _), (_, gap) in cell.items() if gap}
        clean = [p for p in '123' if p not in dirty]
        times = []
        for entry in entries:
            if len(clean) < 2:
                times.append('')
            else:
                us = median(median(cell[p, run, entry][0] for run in '123') for p in clean)
                times.append(f'{us:.4f}')
        out.writerow([*key, *times, len(clean)])


if __name__ == '__main__':
    with Path(__file__).with_name('timings.tsv').open() as f:
        rows = csv.reader(f, delimiter='\t')
        next(rows)
        summarize(rows, csv.writer(sys.stdout, delimiter='\t', lineterminator='\n'))
