"""Run single-entry stock comparison drivers in shuffled blocks."""

import csv
import os
import random
import subprocess as sp
import sys
from hashlib import sha256
from pathlib import Path


def quota():
    stats = Path('/sys/fs/cgroup/cpu.stat')
    return int(dict(row.split() for row in stats.read_text().splitlines())['nr_throttled'])


def measure(builds, inputs, cpus, reps):
    env = dict(
        os.environ,
        OMP_NUM_THREADS=str(len(cpus.split(','))),
        OMP_DYNAMIC='false',
        OMP_PROC_BIND='close',
        OMP_PLACES=','.join('{' + c + '}' for c in cpus.split(',')),
    )
    rng = random.Random(2612)
    for rep in range(1, reps + 1):
        for name in inputs if rep % 2 else reversed(inputs):
            path = Path('inputs') / (name + '.txt')
            rng.shuffle(builds)
            for position, r in enumerate(builds):
                mode, source, plan, place = [r[k] for k in ('backend', 'source', 'plan', 'place')]
                exe = Path(mode) / source / (plan + '-' + place)
                if sha256(exe.read_bytes()).hexdigest() != r['exe_sha256']:
                    raise ValueError(f'wrong executable: {exe}')
                before = quota()
                data = sp.check_output(['taskset', '-c', cpus, exe, path], env=env, text=True)
                gap = quota() - before
                if '# Boundary checks passed.' not in data:
                    raise ValueError(f'failed check: {exe}')
                times = [
                    line.split('\t')
                    for line in data.splitlines()
                    if line.startswith(('words\t', 'letters\t'))
                ]
                expected = {
                    (a, b, c) for a in ('words', 'letters') for b in '123' for c in ('base', 'base-control')
                }
                if len(times) != 12 or {tuple(t[:3]) for t in times} != expected:
                    raise ValueError(f'incomplete: {exe}')
                for transform, run, entry, us in times:
                    yield [
                        mode,
                        source,
                        plan,
                        place,
                        name,
                        rep,
                        position,
                        transform,
                        run,
                        int(entry == 'base-control'),
                        us,
                        gap,
                    ]
            print('checked', rep, name, len(builds), file=sys.stderr, flush=True)


if __name__ == '__main__':
    manifest, cpus, reps, *inputs = sys.argv[1:]
    with open(manifest) as f:
        builds = list(csv.DictReader(f, delimiter='\t'))
    out = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    out.writerow(
        [
            'backend',
            'source',
            'plan',
            'place',
            'input',
            'process',
            'position',
            'transform',
            'run',
            'control',
            'us',
            'throttles',
        ]
    )
    out.writerows(measure(builds, inputs, cpus, int(reps)))
