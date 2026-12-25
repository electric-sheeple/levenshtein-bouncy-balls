"""Recompute the four-block boundary contrasts. No cross-SM clock comparisons."""
from collections import Counter, defaultdict
import csv
from pathlib import Path
from statistics import median

here = Path(__file__).resolve().parent
sms = {'freyja': 22, 'i9': 72, 'GB10': 48}


def rows(path):
    with (here / path).open(newline='') as f:
        yield from csv.DictReader(f, delimiter='\t')


# Plain launches must reproduce the code from the full-list G1 scan.
ids = {r['LEV_GPU_DELAY']: r['config_id'] for r in rows('../gpu/configs.tsv') if r['LEV_GPU_PADDING'] == 'wide'}
for r in rows('builds.tsv'):
    if int(r['traced']):
        continue
    config = ids['1' if r['plan'] == 'wide' else '2']
    build, = (b for b in rows('../gpu/' + r['system'] + '-cuda/builds.tsv') if b['config_id'] == config)
    if r['code_sha256'] != build['code_sha256']:
        raise ValueError(f'Unmatched kernel {config}')

groups = defaultdict(dict)
for r in rows('ranks.tsv'):
    rank, sm = int(r['rank']), int(r['first_sm'])
    start, end = int(r['start_tick']), int(r['end_tick'])
    ranks = groups[int(r['probe_id'])]
    if sm != int(r['last_sm']) or start >= end or rank in ranks:
        raise ValueError(f'Invalid rank or changed SM: {r}')
    ranks[rank] = sm, start, end

times = defaultdict(lambda: defaultdict(dict))
spans = defaultdict(list)
for r in rows('events.tsv'):
    host, length, blocks = r['system'], int(r['bytes']), int(r['blocks'])
    delta = blocks - 4 * sms[host]
    plan, traced = r['plan'], int(r['traced'])
    label = 'control' if int(r['control']) else plan + ('_trace' if traced else '')
    p, rd, trial = int(r['pass']), int(r['round']), int(r['trial'])
    series = times[host, length, delta, label][p, rd]
    if trial in series or float(r['stream_us']) <= 0:
        raise ValueError(f'Bad trial: {r}')
    series[trial] = float(r['stream_us'])
    if traced and trial == 11:
        ranks = groups.pop(int(r['probe_id']))
        if ranks.keys() != set(range(blocks)):
            raise ValueError(f'Bad rank coverage: {r}')
        local = defaultdict(list)
        for sm, start, end in ranks.values():
            local[sm].append((start, end))
        if Counter(map(len, local.values())) != Counter([4] * (sms[host]-1) + [4+delta]):
            raise ValueError(f'Unexpected assignment: {r}')
        for intervals in local.values():
            starts, ends = zip(*intervals)
            if max(starts) >= min(ends):
                raise ValueError(f'No common interval: {r}')
            if delta == 1 and len(starts) == 5:
                spans[host, length, plan].append(max(ends) - min(starts))

if groups or len(times) != 90:
    raise ValueError('Unmatched data')


def summarize(series):
    def one(p, rd):
        values = series[p, rd]
        if values.keys() != set(range(1, 22)):
            raise ValueError('Incomplete round')
        return median(values.values())
    return median(median(one(p, rd) for rd in (1, 2, 3)) for p in (1, 2))


print('system bytes offset wide_us duplicate_us d2_us wide_trace_us d2_trace_us wide_5_cycles d2_5_cycles')
for host in sms:
    for length in (750, 128):
        for delta in (-1, 0, 1):
            values = [summarize(times[host, length, delta, k])
                      for k in ('wide', 'control', 'd2', 'wide_trace', 'd2_trace')]
            span = [median(spans[host, length, k]) if delta == 1 else 'NA' for k in ('wide', 'd2')]
            print(host, length, delta, *(f'{x:.3f}' for x in values), *span)
