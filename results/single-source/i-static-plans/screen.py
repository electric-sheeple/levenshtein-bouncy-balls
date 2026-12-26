"""Screen one fixed configuration per target or per three-machine cohort, on training only."""
from collections import defaultdict
from contextlib import closing
from pathlib import Path
from statistics import geometric_mean, median
import sys

from designs import GPU, KEPT, PRIMARY, inputs, manifest
from load import load

TRAIN = PRIMARY[1:]
PINS = inputs('team') | inputs('traversal')
DESIGNS = (*KEPT, 'gpu-layout', 'gpu-traversal', 'cross-prefix', 'cross-e8')


def pct(ratio):
    return round(100 * (ratio - 1), 6) if ratio is not None else None


def paired(rows, ids):
    """Median of within-process ratios, once with each copy of the default."""
    samples = defaultdict(lambda: defaultdict(list))
    drift, span = [], defaultdict(list)
    for name, key, us, base, copy, spread, base_spread in rows:
        samples[name][key].append((us / base, us / copy))
        if name in PRIMARY:
            drift.append(abs(copy / base - 1) * 100)
            span[ids[0]].append(base_spread)
            span[key].append(max(spread, base_spread))
    tables = [{key: {} for key in ids} for _ in range(2)]
    for name, configs in samples.items():
        if configs.keys() != set(ids[1:]) or len({len(v) for v in configs.values()}) != 1:
            raise ValueError(f'Unmatched entries: {name}')
        if len(configs[ids[1]]) < 2:
            continue
        for i, table in enumerate(tables):
            table[ids[0]][name] = 1.
            for key, values in configs.items():
                table[key][name] = median(v[i] for v in values)
    return tables, round(max(drift), 6) if drift else None, {k: round(max(v), 6) for k, v in span.items()}


def mean(row, names):
    if all(k in row for k in names):
        return geometric_mean(row[k] for k in names)


def choose(tables, ids, cap):
    """One ID, standard cap on EACH machine, equal log weight per training list and machine."""
    allowed = [key for key in ids if all(t[key]['standard'] <= 1 + cap / 100 for t in tables)]
    scores = {key: geometric_mean(t[key][name] for t in tables for name in TRAIN) for key in allowed}
    best = min(allowed, key=scores.get)
    return best if scores[best] <= .99 else ids[0]


def decisions(study, target, pairs, ids, kept):
    main, copy = zip(*pairs)
    if any(set(PRIMARY).difference(t[ids[0]]) for t in main):
        return
    # Optimistic bound, NOT a practical selector. Never use it to pick the fixed plan.
    oracle = geometric_mean(min(t[k][name] for k in ids) for t in main for name in TRAIN)
    for cap in (0, 1, 2):
        pick = choose(main, ids, cap)
        other = choose(copy, ids, cap)
        ratio = geometric_mean(t[pick][name] for t in main for name in TRAIN)
        yield dict(study=study, target=target, standard_cap_pct=cap, full_id=pick,
                   shortlist_id=choose(main, kept, cap), copy_pick_id=other,
                   worst_standard_pct=pct(max(t[pick]['standard'] for t in main)),
                   train_pct=pct(ratio), worst_train_pct=pct(max(t[pick][n] for t in main for n in TRAIN)),
                   hindsight_pct=pct(oracle), fixed_vs_hindsight_pct=pct(ratio / oracle))


def scores(study, target, ids, kept, tables, drift, span):
    main, copy = tables
    for key in ids:
        row = main[key]
        missing = [k for k in PRIMARY if k not in row]
        yield dict(study=study, target=target, config_id=key, retained=int(key in kept),
                   missing=','.join(missing), standard_pct=pct(row.get('standard')),
                   train_pct=pct(mean(row, TRAIN)),
                   seed1_pct=pct(mean(row, TRAIN[::2])), seed2_pct=pct(mean(row, TRAIN[1::2])),
                   copy_standard_pct=pct(copy[key].get('standard')), copy_train_pct=pct(mean(copy[key], TRAIN)),
                   worst_duplicate_pct=drift, worst_round_span_pct=span.get(key),
                   one65_pct=pct(row.get('one65')), one1024_pct=pct(row.get('one1024')))


def screen(plan, results):
    study = plan.name
    for row in manifest.rows(plan / 'inputs.tsv'):
        if PINS.get(row['input']) != row['sha256']:
            raise ValueError(f'Not an archived training input: {row["input"]}')
    ids = [r['config_id'] for r in manifest.rows(plan / 'configs.tsv')]
    kept = [k for k in ids if k in KEPT.get(study, GPU)]
    if len(ids) < 2 or ids[0] not in kept:
        raise ValueError('Expected the retained default and its challengers')
    records, picks, targets = [], [], {}
    with closing(load(plan, results)) as db:
        if len(db.execute('SELECT DISTINCT batch, source_sha256 FROM builds').fetchall()) != 1:
            raise ValueError('Compare one solver in one batch only')
        if set(db.execute('SELECT DISTINCT config_id FROM series WHERE entry_index=1')) != {(ids[0],)}:
            raise ValueError('Default not first in plan')
        db.execute('''CREATE TEMP TABLE eligible AS
            SELECT system, affinity, executable_sha256, input, config_id, median_us, baseline_us,
                   duplicate_us, round_span_pct, max(baseline_span_pct, duplicate_span_pct) AS control_span
            FROM effects WHERE status='reserved' AND transform='words' ''')
        for system, affinity, exe in db.execute('''
                SELECT DISTINCT system, affinity, executable_sha256 FROM series ORDER BY 1, 2'''):
            target = f'{system}/{len(affinity.split(","))}'
            if target in targets:
                raise ValueError('Do not pool binaries, affinities or sessions')
            rows = db.execute('''
                SELECT input, config_id, median_us, baseline_us, duplicate_us, round_span_pct, control_span
                FROM eligible WHERE system=? AND affinity=? AND executable_sha256=?''', (system, affinity, exe))
            tables, drift, span = paired(rows, ids)
            targets[target] = tables
            records.extend(scores(study, target, ids, kept, tables, drift, span))
            picks.extend(decisions(study, target, [tables], ids, kept))
    for workers, spark in ([(15, 10), (16, 10)] if study == 'team' else [(1, 1)]):
        group = [f'freyja/{workers}', f'i9/{workers}', f'GB10/{spark}']
        if all(t in targets for t in group):
            picks.extend(decisions(study, f'common/{workers},{workers},{spark}',
                                   [targets[t] for t in group], ids, kept))
    return records, picks


def report(root, out):
    records, picks = [], []
    for name in DESIGNS:
        plan = root / name
        results = sorted(f.parent for f in plan.glob('*/series.tsv'))
        if results:
            candidates, choices = screen(plan, results)
            records.extend(candidates)
            picks.extend(choices)
    if not records:
        raise ValueError('No completed training scans')
    out.mkdir(parents=True)
    manifest.write(out / 'scores.tsv', records)
    if picks:
        manifest.write(out / 'choices.tsv', picks)


if __name__ == '__main__':
    report(*map(Path, sys.argv[1:]))
