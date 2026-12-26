"""Smallest menus in the four *measured* training designs, not a deployment rule."""
from collections import defaultdict
from contextlib import closing
import csv
from itertools import combinations
from pathlib import Path
from statistics import median
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / 'bench/scan'))
from load import load
from manifest import rows

STUDIES = ('team', 'serial', 'traversal', 'layout')


def cells(db, ids):
    """Keep process controls paired. Never fill in a corner from another run."""
    raw = defaultdict(lambda: defaultdict(dict))
    for *key, proc, status, config, us in db.execute("""
        SELECT system, affinity, batch, executable_sha256, input, input_sha256, transform,
               process, status, config_id, median_us
        FROM medians WHERE control=0 ORDER BY system, affinity, input, transform, process
    """):
        group = raw[tuple(key)]
        if status == 'reserved':
            group[proc][config] = us
    for key, group in raw.items():
        if any(set(p) != set(ids) for p in group.values()):
            raise ValueError(f'Incomplete process: {key}')
        values = [median(p[i] for p in group.values()) for i in ids] if len(group) >= 2 else []
        yield key, len(group), values


def loss(row, menu):
    best = min(row)
    return 100 * (min(row[i] for i in menu) - best) / best


def frontier(times):
    """For each budget, minimize worst loss vs the full menu; always include default."""
    if not times:
        raise ValueError('No eligible observations')
    n = len(times[0])

    def worst(menu):
        return max(loss(row, menu) for row in times)

    for budget in range(1, n + 1):
        choices = ((0, *extra) for extra in combinations(range(1, n), budget - 1))
        keep = min(choices, key=worst)  # Tie-break by plan order.
        yield keep, worst(keep)


def transfer(study, observations, ids, out):
    """Re-select on two machines. Test on the third, still using training inputs."""
    for machine in sorted({key[0] for key, _, _ in observations}):
        train = [v for key, _, v in observations if v and key[0] != machine]
        test = [(key, v) for key, _, v in observations if v and key[0] == machine]
        menu = next(menu for menu, gap in frontier(train) if gap <= 1)
        key, worst = max(test, key=lambda x: loss(x[1], menu))
        out.writerow([study, machine, len(menu), ','.join(ids[i] for i in menu), len(test),
                      sum(loss(v, menu) > 1 for _, v in test), key[4], key[6], f'{loss(worst, menu):.6f}'])


def report(study, out, detail, transfers):
    plan = HERE.parent / 'i-training' / study
    ids = [r['config_id'] for r in rows(plan / 'configs.tsv')]
    with closing(load(plan, sorted(s.parent for s in plan.glob('*/series.tsv')))) as db:
        if set(db.execute('SELECT DISTINCT config_id FROM series WHERE entry_index=1')) != {(ids[0],)}:
            raise ValueError('First configuration is not the repeated default')
        observations = list(cells(db, ids))
    times = [v for _, _, v in observations if v]
    chosen = None
    for menu, gap in frontier(times):
        if chosen is None and gap <= 1:
            chosen = menu
        out.writerow([study, len(times), len(observations) - len(times), len(ids), len(menu),
                      int(menu == chosen), ','.join(ids[i] for i in menu), f'{gap:.6f}'])
    if transfers:
        transfer(study, observations, ids, transfers)
    if detail:
        for key, n, v in observations:
            fields = [None] * 5
            if v:
                best = min(range(len(v)), key=v.__getitem__)
                kept = min(chosen, key=v.__getitem__)
                fields = [ids[best], v[best], ids[kept], v[kept], loss(v, chosen)]
            detail.writerow([study, *key, n, *fields, 'eligible' if v else 'insufficient'])


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cells', type=argparse.FileType('w'), help='TSV for the first menu within 1%%')
    parser.add_argument('--transfer', type=argparse.FileType('w'), help='TSV leaving one machine out')
    args = parser.parse_args()
    out = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    out.writerow('study eligible skipped full_size budget within_1pct_first ids worst_loss_pct'.split())
    detail = None
    if args.cells:
        detail = csv.writer(args.cells, delimiter='\t', lineterminator='\n')
        detail.writerow('study system affinity batch executable_sha256 input input_sha256 transform '
                        'processes best_id best_us retained_id retained_us loss_pct status'.split())
    transfers = None
    if args.transfer:
        transfers = csv.writer(args.transfer, delimiter='\t', lineterminator='\n')
        transfers.writerow('study excluded_system budget ids eligible over_1pct worst_input transform worst_loss_pct'.split())
    for name in STUDIES:
        report(name, out, detail, transfers)
