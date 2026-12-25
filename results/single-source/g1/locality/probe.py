"""Diagnostic only. Run from a scratch source root with PYTHONPATH=bench/scan."""
import argparse
import os
from pathlib import Path
import subprocess as sp

from run import digest, parse, throttles, write

ENTRIES = {alias + suffix: (mode, int(alias != 'final'))
           for mode, suffix in [('original', ''), ('packed', '-rank'), ('shuffled', '-scatter')]
           for alias in ('final', 'final-control')}


def measure(args):
    groups = [args.single, args.team]
    paths = [Path('inputs') / (name + '.txt') for name in ('n64', 'n256', 'n1024')]
    data = []
    for process in (1, 2):
        for order in (['OFF', 'ON'] if process == 1 else ['ON', 'OFF']):
            exe = Path(f'b-{order}/bin/compare')
            binary = digest(exe)
            for affinity in groups:
                cpus = list(map(int, affinity.split(',')))
                env = dict(os.environ, OMP_NUM_THREADS=str(len(cpus)), OMP_DYNAMIC='false',
                           OMP_PROC_BIND='close', OMP_PLACES=','.join('{%d}' % c for c in cpus))
                for path in paths:
                    before = throttles()
                    text = sp.check_output(['taskset', '-c', affinity, exe, path], env=env, text=True)
                    after = throttles()
                    gap = after - before if 0 <= before <= after else None
                    raw = parse(text, ENTRIES, cpus)
                    compiler, = [l[13:] for l in text.splitlines() if l.startswith('# Toolchain: ')]
                    print(process, order, len(cpus), path.stem, 'checked', gap, flush=True)
                    for (transform, r, name), values in raw.items():
                        layout, control = ENTRIES[name]
                        data.append(dict(system=args.system, compiler=compiler, executable_sha256=binary,
                                         affinity=affinity, sort=order, input=path.stem, sha256=digest(path),
                                         transform=transform, process=process, throttles=gap, round=r,
                                         layout=layout, control=control,
                                         **{f'us{i}': v for i, v in enumerate(values, 1)}))
    write(Path(args.system + '.tsv'), data)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('system')
    parser.add_argument('single')
    parser.add_argument('team')
    measure(parser.parse_args())
