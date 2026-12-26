"""Count distinct execution policies, NOT distinct binaries, in the retest plan."""
import csv
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'bench/scan'))
from manifest import plan, workload

LISTS = ('standard', 'standard-letters', 'n256', 'n1024')


def cpu(config, case, native, workers):
    # All runs on these four lists are short. Peel them before counting rows.
    tall, runs = int(case['over64']), int(case['runs'])
    assert not tall or runs == int(case['uniform_short'])
    n = int(case['words']) - runs
    cap = config['LEV_CPU_TEXTS']
    if workers == 1 or (tall and cap != 'bounded'):
        cap = 0
    elif cap in ('auto', 'bounded'):
        cap = min(32, max(16, n // workers)) if n - tall >= 32 else 0
    order = config['LEV_CPU_SORT_SHORT']
    if order == 'OFF':
        order = 'ON' if tall else 'prefix'
    return int(config['LEV_CPU_PACKS']) or native, int(cap), order, config['LEV_CPU_TRIM']


def gpu(config, case):
    tall = int(case['over64'])
    order, pair, short, wave, tail, delay, pad = (
        config['LEV_GPU_' + field] for field in
        ('ORDER', 'PAIRING', 'SHORT_UNROLL', 'WAVE_UNROLL', 'TAIL_UNROLL', 'DELAY', 'PADDING'))
    if order == 'short_only':
        order = 'length' if tall else 'reverse'
    if pair == 'mixed_only':
        pair = 'equal_stride' if tall else 'off'
    if pad == 'wide' and int(delay) >= 2:
        pad = 'full'
    if not tall:
        wave = tail = None  # Delay still affects upload addresses.
    return order, pair, short, wave, tail, delay, pad


if __name__ == '__main__':
    cases = [workload(ROOT, name) for name in LISTS]
    configs, _ = plan(ROOT, cases, workers=16)
    out = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    out.writerow(['backend', 'native_packs', 'workers', 'builds', *LISTS, 'joint'])
    for backend, native, workers in [('omp', 8, 16), ('omp', 4, 10), ('cuda', None, None)]:
        keys = [tuple(gpu(c, w) if backend == 'cuda' else cpu(c, w, native, workers) for w in cases)
                for c in configs if c['backend'] == backend]
        out.writerow([backend, native, workers, len(keys), *(len(set(k)) for k in zip(*keys)), len(set(keys))])
