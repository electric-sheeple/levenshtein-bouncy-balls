"""Generate development-only lists; supply the directory from E9 replay."""
from pathlib import Path
import shutil
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[2] / 'bench/scan'))
import workloads


def prepare(e9, out):
    workloads.write('train', out)
    # The archived one-byte tests keep the original position and letters.
    for name in ('standard', 'n256', 'edge64', 'one65'):
        shutil.copyfile(e9 / (name + '.txt'), out / (name + '.txt'))
    for n in (256, 1024):
        for rep in (1, 2):
            name = f'train-short{n}-{rep}'
            words = (out / (name + '.txt')).read_bytes().splitlines()
            draw = workloads.sampler('lev-i1/' + name + '/probe')
            probe = bytes(97 + draw(26) for _ in range(65))
            for length in (64, 65):
                words[n // 2] = probe[:length]
                (out / f'{name}-b{length}.txt').write_bytes(b'\n'.join(words) + b'\n')
    words = (e9 / 'n1024.txt').read_bytes().splitlines()
    for name, larger in [('edge64', 'edge1024'), ('one65', 'one1024')]:
        words[512] = (e9 / (name + '.txt')).read_bytes().splitlines()[128]
        (out / (larger + '.txt')).write_bytes(b'\n'.join(words) + b'\n')


if __name__ == '__main__':
    prepare(*map(Path, sys.argv[1:]))
