"""Median of process medians per solver; duplicate calls never participate in ranking."""
from collections import defaultdict
import csv
from pathlib import Path
from statistics import median
import sys

HERE = Path(__file__).resolve().parent
STUDIES = {
    # Number of processes and solver names, in printing order.
    'matched': (3, 'base band direct readable'),
    'link': (3, 'base band direct readable'),
    'single': (4, 'base band direct readable'),
    'helpers': (4, 'base named'),
    'placement': (4, 'base readable'),
}


def summarize(rows, out):
    cells = defaultdict(lambda: defaultdict(dict))
    for study, layout, machine, backend, name, transform, proc, run, variant, control, _, us, skipped in rows:
        key = study, layout, machine, backend, name, transform
        entry = variant + ('-control' if int(control) else '')
        batch = cells[key][int(proc)]
        if (entry, run) in batch:
            raise ValueError(f'Duplicate measurement in {key}')
        batch[entry, run] = float(us), int(skipped)

    out.writerow('study layout machine backend input transform processes variant us delta_pct'.split())
    for key, processes in cells.items():
        count, names = STUDIES[key[0]]
        controls = names.split() if key[0] in ('single', 'helpers', 'placement') else ['base']
        entries = names.split() + [name + '-control' for name in controls]
        expected = {(e, r) for e in entries for r in '123'}
        if set(processes) != set(range(1, count + 1)) or any(set(p) != expected for p in processes.values()):
            raise ValueError(f'Incomplete comparison in {key}')
        clean = [p for p in processes.values() if all(gap == 0 for _, gap in p.values())]
        values = {}
        for e in entries:
            if len(clean) < 2:
                out.writerow([*key, len(clean), e, '', ''])
                continue
            values[e] = median(median(p[e, r][0] for r in '123') for p in clean)
            delta = 100 * (values[e] / values['base'] - 1)
            out.writerow([*key, len(clean), e, f'{values[e]:.4f}', f'{delta:.3f}'])


if __name__ == '__main__':
    with (HERE / 'timings.tsv').open() as f:
        records = csv.reader(f, delimiter='\t')
        next(records)
        summarize(records, csv.writer(sys.stdout, delimiter='\t', lineterminator='\n'))
