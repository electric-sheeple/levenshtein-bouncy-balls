"""Relink the stock driver, varying only the solver object and unexecuted padding."""

import csv
import os
import shlex
import subprocess as sp
import sys
from hashlib import sha256
from pathlib import Path


def output(*args):
    return sp.check_output(args, text=True)


def build(mode, source, plans):
    root = Path(mode)
    link = shlex.split((root / 'CMakeFiles/compare.dir/link.txt').read_text())
    for plan in plans:
        obj = Path(source) / (plan + '.o')
        read = output('readelf', '-WS', root / obj)
        section = next(line for line in read.splitlines() if ' .text ' in line).split()
        align, size = int(section[-1]), int(section[-6], 16)
        # 16-byte residues at natural alignment; four distinct addresses even
        # when Clang raises alignment of the whole text section to 32/64.
        step = 64 if align >= 64 else 96 if align == 32 else 80
        seen = set()
        for i in range(4):
            pad = i * step
            exe = Path(source) / f'{plan}-{i}'
            cmd = link.copy()
            cmd[cmd.index('bin/compare')] = str(exe)
            pos = cmd.index('libentry_base.a')
            cmd[pos] = str(obj)
            if pad:
                stub = f'pad-{pad}.o'
                assembly = f'.text\n.space {pad}\n.section .note.GNU-stack,"",%progbits\n'
                sp.run(
                    [os.environ['CC'], '-x', 'assembler', '-c', '-', '-o', stub],
                    input=assembly,
                    text=True,
                    cwd=root,
                    check=True,
                )
                cmd.insert(pos, stub)
            sp.run(cmd, check=True, cwd=root)
            syms = [line.split() for line in output('nm', '-S', '--size-sort', root / exe).splitlines()]
            scan = next(
                x
                for x in reversed(syms)
                if len(x) == 4 and x[2] in ('T', 't') and ('packs4Tile4scan' in x[3] or 'packs4JobsE' in x[3])
            )
            entry = next(x for x in syms if x[-1] == 'entry_base')
            addr = int(scan[0], 16)
            if addr in seen:
                raise ValueError(f'not a distinct placement: {exe}')
            seen.add(addr)
            yield [
                mode,
                source,
                plan,
                i,
                pad,
                align,
                size,
                entry[0],
                scan[0],
                addr % 64,
                'scan' if 'packs4Tile4scan' in scan[3] else 'jobs',
                int(scan[1], 16),
                sha256((root / obj).read_bytes()).hexdigest(),
                sha256((root / exe).read_bytes()).hexdigest(),
            ]


if __name__ == '__main__':
    out = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    out.writerow(
        [
            'backend',
            'source',
            'plan',
            'place',
            'pad',
            'align',
            'text_bytes',
            'entry_address',
            'scan_address',
            'offset',
            'symbol',
            'scan_bytes',
            'object_sha256',
            'exe_sha256',
        ]
    )
    mode, sources, *plans = sys.argv[1:]
    for source in sources.split():
        out.writerows(build(mode, source, plans))
