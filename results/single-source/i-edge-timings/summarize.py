"""Recompute the checked 51-call medians; compare entries within a process."""
import csv
import math
import sys
from collections import defaultdict
from itertools import product
from pathlib import Path
from statistics import median

HERE = Path(__file__).resolve().parent
ENTRIES = ('cut', 'cut-control', 'score', 'walk', 'top')


def read(file):
    with (HERE / file).open() as f:
        rows = csv.reader(f, delimiter='\t')
        next(rows)
        yield from rows


def measurements():
    samples = defaultdict(list)
    for key, trial, us in read('samples.tsv'):
        if int(trial) != len(samples[key]) + 1 or not 0 < float(us) < math.inf:
            raise ValueError(f'Bad trial in row {key}')
        samples[key].append(float(us))

    cells = defaultdict(dict)
    for key, layout, machine, backend, name, rep, transform, run, entry, us, gap in read('timings.tsv'):
        trials = samples.pop(key)
        if len(trials) != 51 or not math.isclose(median(trials), float(us), rel_tol=5.1e-6):
            raise ValueError(f'Bad median in row {key}')
        cell = cells[layout, machine, backend, name, transform]
        point = int(rep), int(run), entry
        if point in cell:
            raise ValueError(f'Duplicate measurement in row {key}')
        cell[point] = median(trials), int(gap)
    if samples:
        raise ValueError('Unreferenced trials')
    return cells


def summarize(cells, out):
    out.writerow(['layout', 'machine', 'backend', 'input', 'transform', *ENTRIES, 'clean', 'total',
                  'control_abs_pct', 'top_vs_cut_pct', 'top_vs_walk_pct'])
    for key, cell in cells.items():
        layout, machine, backend, name, transform = key
        total = 6 if layout != 'main' else 9 if backend == 'omp' and name != 'panels' else 3
        reps = range(1, total + 1)
        if set(product(reps, (1, 2, 3), ENTRIES)) != cell.keys():
            raise ValueError(f'Incomplete comparison: {key}')
        dirty = {rep for (rep, _, _), (_, gap) in cell.items() if gap}
        clean = [rep for rep in reps if rep not in dirty]
        values = {entry: [median(cell[p, r, entry][0] for r in (1, 2, 3)) for p in clean] for entry in ENTRIES}

        def summary(xs):
            return f'{median(xs):.4f}' if len(clean) >= 2 else ''

        def change(entry, base, absolute=False):
            changes = [100 * (y / x - 1) for x, y in zip(values[base], values[entry])]
            return summary(map(abs, changes) if absolute else changes)

        out.writerow([*key, *(summary(v) for v in values.values()), len(clean), total,
                      change('cut-control', 'cut', True), change('top', 'cut'), change('top', 'walk')])


if __name__ == '__main__':
    summarize(measurements(), csv.writer(sys.stdout, delimiter='\t', lineterminator='\n'))
