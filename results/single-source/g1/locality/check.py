"""Validate the store diagnostic. Print one row per binary, process and list."""
import csv
from itertools import product
from math import isfinite
from pathlib import Path
from statistics import median
import sys

HERE = Path(__file__).resolve().parent
MODES = ('original', 'packed', 'shuffled')


def rows(path):
    with path.open(newline='') as f:
        yield from csv.DictReader(f, delimiter='\t')


def check(host, team):
    inputs = {r['input']: r['sha256'] for r in rows(HERE.parent / 'cpu/inputs.tsv')}
    runs, builds, quota = {}, {}, {}
    for r in rows(HERE / (host + '.tsv')):
        n = len(set(r['affinity'].split(',')))
        group = n, r['input'], r['transform'], r['sort'], int(r['process'])
        key = *group, r['layout'], int(r['control']), int(r['round'])
        trials = [float(r['us' + str(i)]) for i in range(1, 52)]
        if (key in runs or r['system'] != host or inputs[r['input']] != r['sha256']
                or not all(isfinite(x) and x > 0 for x in trials)
                or builds.setdefault(r['sort'], r['executable_sha256']) != r['executable_sha256']
                or quota.setdefault(group, r['throttles']) != r['throttles']):
            raise ValueError(f'Bad trial group: {key}')
        runs[key] = median(trials)
    for group in product((1, team), ('n64', 'n256', 'n1024'), ('words', 'letters'), ('OFF', 'ON'), (1, 2)):
        times, drift = [], []
        for mode in MODES:
            value, repeat = (median(runs.pop((*group, mode, c, i)) for i in (1, 2, 3)) for c in (0, 1))
            times.append(value)
            drift.append(100 * (repeat / value - 1))
        yield host, *group, *times, *(round(x, 2) for x in drift), quota[group]
    if runs or len(set(builds.values())) != 2:
        raise ValueError('Unexpected runs or reused executable')


if __name__ == '__main__':
    out = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    out.writerow(['system', 'threads', 'input', 'transform', 'sort', 'process', *MODES,
                  *(m + '_dup_pct' for m in MODES), 'throttles'])
    for host, team in [('GB10', 10), ('freyja', 16), ('i9', 16)]:
        out.writerows(check(host, team))
