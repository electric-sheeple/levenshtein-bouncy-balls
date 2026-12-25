"""Recreate the four development manifests from a fresh E9 replay directory."""
from pathlib import Path
import subprocess as sp
import sys

from inputs import prepare, here

runner = here.parents[2] / 'bench/scan/manifest.py'


def plans(e9, output):
    inputs = output / 'inputs'
    prepare(e9, inputs)
    small = [f'train-{shape}-{i}' for shape in ('short72', 'short256', 'mixed72') for i in (1, 2)]
    train = small + ['train-short1024-1', 'train-short1024-2']
    probes = [f'train-short{n}-{i}-b{k}' for n in (256, 1024) for i in (1, 2) for k in (64, 65)]
    lists = {
        'team': ['edge64', 'one65', 'edge1024', 'one1024', *probes, *train],
        'serial': [*train, 'one65', 'one1024'],
        'layout': [*train, 'one65'],
        'traversal': [*small, 'n256', 'edge64', 'one65'],
    }
    for study, names in lists.items():
        sp.run([sys.executable, runner, output / study, '--scans', here / (study + '.tsv'),
                '--processes', '3', '--input', inputs / 'standard.txt',
                *(inputs / (name + '.txt') for name in names)], check=True)


if __name__ == '__main__':
    plans(*map(Path, sys.argv[1:]))
