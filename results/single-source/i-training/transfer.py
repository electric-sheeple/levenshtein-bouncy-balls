"""Cross-predict between the two independent training seeds; never read holdout."""
from collections import defaultdict
from contextlib import closing
import csv
from itertools import product
from math import prod
from pathlib import Path
import re
import sqlite3
from statistics import median
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / 'bench/scan'))
from load import load
from manifest import rows

STUDIES = ('team', 'serial', 'traversal', 'layout')


def select(times, order):
    """Fit multiplicative interactions up to this order, without reading higher corners."""
    factors, costs = {}, {}
    for point in sorted(times):
        lower = prod(f for subset, f in factors.items() if all(a <= b for a, b in zip(subset, point)))
        if sum(point) <= order:
            costs[point] = times[point]
            factors[point] = times[point] / lower
        else:
            costs[point] = lower
    return min(costs, key=costs.get)


def configurations(study):
    """Use the first two levels of each varying axis, in scan order."""
    axes = {}
    for row in rows(HERE / (study + '.tsv')):
        values = row['values'].split(',')
        if len(values) > 1:
            axes[row['setting']] = values[:2]
    choices = {}
    for config in rows(HERE / study / 'configs.tsv'):
        if study == 'traversal' and config['LEV_GPU_SHORT_UNROLL'] != '2':
            continue  # E9 control, not a corner of the E8 square.
        if all(config[k] in values for k, values in axes.items()):
            point = tuple(values.index(config[k]) for k, values in axes.items())
            if point in choices:
                raise ValueError(f'Uncontrolled axis in {study}')
            choices[point] = config['config_id']
    if set(choices) != set(product((0, 1), repeat=len(axes))):
        raise ValueError(f'Incomplete {study} design')
    return choices


def summarize(records, keys):
    usable = [r for r in records if r['status'] == 'reserved']
    n = len({r['process'] for r in usable})
    if not n:
        return (0, None, None), {}
    times = {key: median(r['median_us'] for r in usable if r['config_id'] == key and not r['control'])
             for key in keys}
    controls = {(r['process'], r['entry_index']): r['median_us'] for r in usable if r['entry_index'] <= 2}
    drift = max(abs(controls[p, 2] / t - 1) * 100 for (p, i), t in controls.items() if i == 1)
    span = max(r['round_span_pct'] for r in usable)
    return (n, drift, span), times


def transfer(study, db):
    ids = configurations(study)
    groups = defaultdict(lambda: defaultdict(list))
    db.row_factory = sqlite3.Row
    for r in db.execute("SELECT * FROM medians WHERE transform='words' ORDER BY system,affinity,input,process"):
        m = re.fullmatch(r'train-(\w+)-([12])(-b6[45])?', r['input'])
        if m:
            key = (r['system'], r['affinity'], r['batch'], r['executable_sha256'], m[1] + (m[3] or ''))
            groups[key][m[2]].append(r)
    for key, seeds in groups.items():
        stats = {seed: summarize(data, ids.values()) for seed, data in seeds.items()}
        for a, b in [('1', '2'), ('2', '1')]:
            train, times = stats[a]
            test, measured = stats[b]
            fields = []
            if min(train[0], test[0]) >= 2:
                costs = {point: times[k] for point, k in ids.items()}
                origin = measured[ids[min(ids)]]
                for order in (1, 2, len(min(ids))):
                    plan = ids[select(costs, order)]
                    fields.extend([plan, measured[plan], 100 * (measured[plan] / origin - 1)])
            else:
                origin, fields = None, [None] * 9
            yield [study, *key, a, b, *train, *test, origin, *fields]


if __name__ == '__main__':
    out = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    out.writerow(['study', 'system', 'affinity', 'batch', 'executable_sha256', 'shape', 'train_seed', 'test_seed',
                  *(f'{side}_{metric}' for side in ('train', 'test') for metric in ('n', 'dup_pct', 'max_span_pct')),
                  'origin_us', *(f'{model}_{metric}' for model in ('singles', 'pairs', 'full')
                                 for metric in ('id', 'us', 'pct'))])
    for study in sys.argv[1:] or STUDIES:
        if study not in STUDIES:
            raise ValueError(study)
        plan = HERE / study
        with closing(load(plan, sorted(p.parent for p in plan.glob('*/series.tsv')))) as db:
            out.writerows(transfer(study, db))
