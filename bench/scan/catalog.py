"""Export checked H comparisons across studies without pooling baselines."""
import argparse
from contextlib import closing
import csv
from pathlib import Path
import sys

from load import load
from manifest import RESULTS, rows


def export(index, out, processes=False):
    """Emit one row per contrast or, with processes, per external repetition."""
    level = 'effects' if processes else 'comparison_checks'
    writer = csv.writer(out, delimiter='\t', lineterminator='\n')
    seen = set()
    for study in rows(index):
        name = study['study']
        if name in seen:
            raise ValueError(f'Duplicate study: {name}')
        plan = index.parent / name
        results = sorted(p.parent for p in plan.glob('*/series.tsv'))
        with closing(load(plan, results)) as db:
            cols = [c[1] for c in db.execute('PRAGMA table_info(configs)') if c[1].startswith('lev_')]
            query = db.execute(f"""
                SELECT q.*, i.words, i.over64, i.total_bytes, i.runs AS source_runs,
                       i.uniform_short AS source_uniform_short, b.arch, b.toolchain, b.source_sha256,
                       b.region, b.code_sha256, a.source_sha256 AS baseline_source_sha256,
                       a.code_sha256 AS baseline_code_sha256, coalesce(c.entry, 'final') AS entry,
                       {', '.join('c.' + col for col in cols)}
                FROM {level} q JOIN configs c USING (backend,config_id)
                JOIN inputs i ON i.input=q.input AND i.sha256=q.input_sha256
                JOIN builds b USING (backend,batch,executable_sha256,config_id)
                JOIN builds a ON a.backend=q.backend AND a.batch=q.batch
                     AND a.executable_sha256=q.executable_sha256 AND a.config_id=q.baseline_id
                ORDER BY q.system,q.backend,q.affinity,q.batch,q.executable_sha256,
                         q.input,q.transform,q.config_id{',q.process' if processes else ''}
            """)
            if not seen:
                writer.writerow([*study, *(c[0] for c in query.description)])
            seen.add(name)
            writer.writerows((*study.values(), *record) for record in query)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--processes', action='store_true', help='per-process times instead of repeat checks')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    export(root / RESULTS / 'scans.tsv', sys.stdout, args.processes)
