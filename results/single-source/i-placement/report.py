"""Summarize checked calls per executable, then compare four distinct placements."""

import csv
import sys
from collections import defaultdict
from pathlib import Path
from statistics import median


def read(path):
    with path.open() as f:
        yield from csv.DictReader(f, delimiter='\t')


def key(row):
    return tuple(row[k] for k in ('study', 'machine', 'backend', 'source', 'plan'))


def summarize(builds, times, out):
    layouts = defaultdict(dict)
    for r in builds:
        k = key(r)
        layout = layouts[k]
        if r['place'] in layout:
            raise ValueError(f'Duplicate placement: {k}')
        layout[r['place']] = r
    for k, layout in layouts.items():
        if (
            set(layout) != set('0123')
            or len({r['object_sha256'] for r in layout.values()}) != 1
            or len({r['scan_address'] for r in layout.values()}) != 4
        ):
            raise ValueError(f'Expected the same object at four addresses: {k}')

    samples = defaultdict(dict)
    for r in times:
        k = key(r)
        block = samples[k, r['input'], r['transform'], r['place'], r['process']]
        point = r['run'], r['control']
        if point in block or r['place'] not in layouts[k]:
            raise ValueError(f'Unexpected measurement: {r}')
        block[point] = float(r['us']), int(r['throttles'])

    out.writerow(
        [
            'study',
            'machine',
            'backend',
            'source',
            'plan',
            'input',
            'transform',
            'best_us',
            'median_us',
            'worst_us',
            'spread_pct',
            'worst_control_pct',
            'place0_us',
            'place1_us',
            'place2_us',
            'place3_us',
            'clean_min',
        ]
    )
    expected = {(run, control) for run in '123' for control in '01'}
    for k in layouts:
        second = '1' if k[0] in ('primary', 'paired', 'simplify', 'edges') else '2'
        for name in ('standard', 'train-short256-' + second):
            for transform in ('words', 'letters'):
                values, counts, drift = [], [], []
                for place in '0123':
                    process = []
                    for rep in '123':
                        block = samples.pop((k, name, transform, place, rep), {})
                        if set(block) != expected:
                            raise ValueError(f'Incomplete process: {k} {name} {transform} {place} {rep}')
                        if any(gap for us, gap in block.values()):
                            continue
                        process.append([median(block[run, c][0] for run in '123') for c in '01'])
                    counts.append(len(process))
                    if len(process) >= 2:
                        time, control = map(median, zip(*process))
                        values.append(time)
                        drift.append(abs(control / time - 1))
                    else:
                        values.append(None)
                stats = [None] * 5
                if min(counts) >= 2:
                    best, worst = min(values), max(values)
                    stats = [best, median(values), worst, 100 * (worst / best - 1), 100 * max(drift)]
                out.writerow(
                    [
                        *k,
                        name,
                        transform,
                        *('' if x is None else f'{x:.4f}' for x in stats + values),
                        min(counts),
                    ]
                )
    if samples:
        raise ValueError('Unexpected runs in timings')


if __name__ == '__main__':
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent
    summarize(
        read(path / 'builds.tsv'),
        read(path / 'timings.tsv'),
        csv.writer(sys.stdout, delimiter='\t', lineterminator='\n'),
    )
