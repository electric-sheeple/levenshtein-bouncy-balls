"""Fingerprint E10 single-kernel CUDA archives or reassemble their extracted PTX."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile


def sha(data):
    return hashlib.sha256(data).hexdigest()


def loop_body(instructions, branch, shuffle):
    """Select the steady 32-tick loop (two shuffles per tick), not the predicated drain."""
    matches = []
    for end, line in enumerate(instructions):
        start = branch(line)
        if start is None or start >= end:
            continue
        body = instructions[start:end + 1]
        if sum(shuffle in x for x in body) == 64 and sum(x.startswith('@') for x in body) <= 2:
            matches.append((start, body))
    if len(matches) != 1:
        raise ValueError(f'Expected one steady loop, found {len(matches)}')
    return matches[0]


def run(*cmd):
    return subprocess.check_output(cmd, text=True)


def fingerprint(binary):
    sass = run('cuobjdump', '-sass', binary)
    halves = re.findall(r'/\* 0x([0-9a-f]{16}) \*/', sass)
    rows = re.findall(r'/\*([0-9a-f]+)\*/\s+([^;]*);', sass)
    if (sass.count('Function :') != 1 or len(halves) != 2 * len(rows)
            or any(int(pc, 16) != i * 16 for i, (pc, _) in enumerate(rows))):
        raise ValueError('Expected one contiguous kernel with 16-byte instructions')
    code = b''.join(int(n, 16).to_bytes(8, 'little') for n in halves)

    def branch(line):
        match = re.search(r'BRA(?:\.U)?\s+.*?0x([0-9a-f]+)$', line)
        return int(match[1], 16) // 16 if match else None

    start, body = loop_body([ins.strip() for _, ins in rows], branch, 'SHFL.UP')
    ops = ' '.join(x.split()[int(x.startswith('@'))] for x in body)
    resources = run('cuobjdump', '-res-usage', binary)
    (reg, shared), = re.findall(r'REG:(\d+) STACK:0 SHARED:(\d+) LOCAL:0', resources)
    return (len(code), sha(code), start * 16, len(body), sha(ops.encode()),
            sha(code[start * 16:(start + len(body)) * 16]), reg, shared)


def ptx_loop(text):
    lines = [line.strip() for line in text.splitlines() if line.strip()]
    labels = {line[:-1]: i + 1 for i, line in enumerate(lines) if line.endswith(':')}

    def branch(line):
        match = re.search(r'bra(?:\.uni)?\s+(\$\w+);', line)
        return labels[match[1]] if match else None

    _, body = loop_body(lines, branch, 'shfl.sync.up')
    # Ignore label and virtual register numbers, and alpaka's generated shared-array ID.
    # Preserve register classes, reuse, operand order, offsets and constants.
    names = {}
    normalized = re.sub(r'(%[a-z]+)\d+|(\$L__BB)\d+_\d+',
                        lambda m: (m[1] or m[2]) + str(names.setdefault(m[0], len(names))),
                        '\n'.join(body))
    normalized = re.sub(r'StaticIA1024_jLm\d+', 'StaticIA1024_jLmID', normalized)
    return len(body), sha(normalized.encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('system', help='system that produced the archive or PTX')
    parser.add_argument('study')
    parser.add_argument('files', nargs='+', type=Path, help='libentry_gpu_PLAN.a or PLAN.ptx')
    args = parser.parse_args()
    for path in args.files:
        plan = path.stem.removeprefix('libentry_gpu_')
        key = (args.system, args.study, plan)
        if path.suffix == '.a':
            print(*key, *fingerprint(path), sep='\t')
        elif path.suffix == '.ptx':
            text = path.read_text()
            target = re.search(r'^\.target (sm_\d+)$', text, re.M)[1]
            version = re.search(r'V([\d.]+)', run('ptxas', '--version'))[1]
            with tempfile.TemporaryDirectory(prefix='levenshtein-e10-') as tmp:
                binary = Path(tmp) / 'probe.cubin'
                run('ptxas', '-arch=' + target, path, '-o', binary)
                print(*key, version, sha(path.read_bytes()), *ptx_loop(text), *fingerprint(binary), sep='\t')
        else:
            parser.error(f'Not an archive or extracted PTX file: {path}')


if __name__ == '__main__':
    main()
