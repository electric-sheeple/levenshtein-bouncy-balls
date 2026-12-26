"""Record symbol addresses and the bytes at each i9 Tile::scan placement."""
from hashlib import sha256
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory


def digest(data):
    return sha256(data).hexdigest()


print('backend', 'layout', 'entry', 'address', 'scan', 'scan_bytes', 'scan_sha256', 'exe_sha256', sep='\t')
for backend in ('serial', 'omp'):
    for order in ('compare', 'reverse'):
        exe = Path(f'{order}-{backend}/bin/compare')
        with TemporaryDirectory(dir='.') as tmp:
            path = Path(tmp) / 'text.bin'
            sp.run(['objcopy', '-O', 'binary', '-j', '.text', exe, path], check=True)
            code = path.read_bytes()
        sections = sp.check_output(['objdump', '-h', exe], text=True)
        start = next(int(s[3], 16) for s in map(str.split, sections.splitlines()) if s[1:2] == ['.text'])
        symbols = sp.check_output(['nm', '-nS', exe], text=True)
        scans = []
        for s in map(str.split, symbols.splitlines()):
            if len(s) != 4:
                continue
            addr, size, kind, name = s
            if kind == 'T' and name.startswith('entry_'):
                entry, address = name[6:], addr
            if kind == 't' and 'packs4Tile4scan' in name and name.startswith('_ZN'):
                off, n = int(addr, 16) - start, int(size, 16)
                assert off >= 0 and off + n <= len(code)
                scans.append(entry)
                print(backend, order, entry, address, addr, n, digest(code[off:off+n]), digest(exe.read_bytes()), sep='\t')
        expected = ['cut', 'score', 'walk', 'top'] if order == 'compare' else ['score', 'cut', 'top', 'walk']
        if scans != expected:
            raise ValueError(f'Unexpected i9 link order: {scans}')
