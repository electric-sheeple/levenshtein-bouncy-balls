"""E9 matched inputs, plus the same one-byte change in the 1,024-word list."""
from pathlib import Path
import shutil
import sys

source, dest = map(Path, sys.argv[1:])
dest.mkdir(parents=True, exist_ok=True)
for name in ('standard', 'mixed', 'edge64', 'one65', 'fixed65'):
    shutil.copyfile(source / (name + '.txt'), dest / (name + '.txt'))
for name, larger in [('edge64', 'edge1024'), ('one65', 'one1024')]:
    words = (source / 'n1024.txt').read_bytes().splitlines()
    words[512] = (source / (name + '.txt')).read_bytes().splitlines()[128]
    (dest / (larger + '.txt')).write_bytes(b'\n'.join(words) + b'\n')
