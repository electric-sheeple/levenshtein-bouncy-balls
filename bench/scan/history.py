"""Offline examples, run from the repo root. Compare within each row, never across screens."""
import csv
from contextlib import closing
from pathlib import Path
import sqlite3

RESULTS = Path('results/single-source')
TEAMS = [('freyja', '16'), ('i9', '16'), ('GB10', '10')]


def rows(path):
    with (RESULTS / path).open(newline='') as f:
        yield from csv.DictReader(f, delimiter='\t')


def query(study, tables, sql):
    """Use each study's own SQL views, loading just their dependencies."""
    with closing(sqlite3.connect(':memory:')) as db:
        db.execute('PRAGMA foreign_keys=ON')
        db.executescript((RESULTS / study / 'schema.sql').read_text())
        for table in tables:
            names = [c[0] for c in db.execute(f'SELECT * FROM {table} LIMIT 0').description]
            fields = ','.join('?' for _ in names)
            records = rows(f'{study}/{table}.tsv')
            db.executemany(f'INSERT INTO {table} VALUES ({fields})',
                           ([None if r[k] == 'NA' else r[k] for k in names] for r in records))
        return db.execute(sql).fetchall()


def pair(a, b):
    a, b = float(a), float(b)
    return f'{a:.3f} -> {b:.3f} ({b/a - 1:+.1%})'


def cpu():
    print('E8 CPU controls, n256, checked call µs: old -> split, native tile, trim off')
    for host, team in TEAMS:
        table = 'controls' if host == 'GB10' else 'x86-controls'
        r, = (r for r in rows(f'e8/{table}.tsv') if r.get('host', 'GB10') == host
              and r['words'] == '256' and r['workers'] == team)
        print(f"  {host}/{team} texts/job≤{r['text_cap']}: sorted {pair(r['e7_us'], r['split_us'])}; "
              f"skip sort {pair(r['skip_sort_us'], r['split_order_us'])}")
    # No crossed measurements of capacity × split × order in the historical files.
    print('E8 slots, separate r0n256 sample, checked call µs: packed default -> 8 slots, E8 schedule')
    for host, team in TEAMS:
        r, = (r for r in rows('e8/slots.tsv') if r['list'] == 'r0n256'
              and r['host'] == host and r['workers'] == team)
        print(f"  {host}/{team}: {pair(r['e8_us'], r['packed8_us'])}"
              f"  default control {float(r['e8-control_us']):.3f}")


def compiler():
    print('E10 order/long9, stream µs: e8 -> solo (inactive pairing, compiler_quirk)')
    tables = ['systems', 'inputs', 'plans', 'builds', 'assembly', 'series', 'contrasts']
    records = query('e10', tables, """
        SELECT e.system, e.timing_class, e.baseline_stream_us, e.candidate_stream_us,
               a.ptx_loop_normalized_sha256 = b.ptx_loop_normalized_sha256, e.same_loop,
               e.baseline_offset, e.candidate_offset
        FROM effects e JOIN systems s ON s.system = e.system
        JOIN assembly a ON a.system=e.system AND a.study=e.study AND a.plan=e.baseline AND a.ptxas=s.nvcc
        JOIN assembly b ON b.system=e.system AND b.study=e.study AND b.plan=e.candidate AND b.ptxas=s.nvcc
        WHERE e.study='order' AND e.input='long9' AND e.baseline='e8' AND e.candidate='solo'
          AND e.effect_class='compiler_quirk' ORDER BY e.system""")
    if len(records) != 3:
        raise ValueError('Missing native E10 compiler control')
    for system, timing, a, b, ptx, sass, off_a, off_b in records:
        print(f'  {system} ({timing}): {pair(a, b)}  steady loop same: normalized PTX={bool(ptx)}, '
              f'SASS={bool(sass)}; byte offset {off_a} -> {off_b}')


def geometry():
    print('E11 edge, 72 × 750 bytes, exploratory stream µs: wide -> d2, 64-byte layout')
    records = query('e11', ['systems', 'devices', 'plans', 'grid'], """
        SELECT system, sms, blocks, wide_us, d2_us, control_us
        FROM grid_summary WHERE sweep='edge' AND blocks IN (4*sms, 4*sms+1)
        ORDER BY system, blocks""")
    if len(records) != 6:
        raise ValueError('Missing E11 edge comparison')
    for system, sms, blocks, a, b, ctrl in records:
        note = ' (within control spread)' if abs(a - b) <= abs(a - ctrl) else ''
        print(f'  {system} {blocks} blocks / {sms} SMs: {pair(a, b)}  wide control {ctrl:.3f}{note}')


if __name__ == '__main__':
    cpu()
    compiler()
    geometry()
