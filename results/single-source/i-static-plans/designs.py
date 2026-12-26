"""Generate current-source training plans. No compilation or measurements."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
TRAIN = HERE.parent / 'i-training'
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / 'bench/scan'))
import manifest
from run import batches
from workloads import SHAPES

# Pin the old menu before looking at any new timings. E9 is in both GPU scans.
KEPT = {r['study']: r['ids'].split(',') for r in manifest.rows(HERE.parent / 'i-reduction/cover.tsv')
        if r['within_1pct_first'] == '1'}
GPU = list(dict.fromkeys(KEPT['layout'] + KEPT['traversal']))
PRIMARY = ['standard', *(f'train-{shape}-{seed}' for shape in SHAPES for seed in (1, 2))]


def inputs(study):
    return {r['input']: r['sha256'] for r in manifest.rows(TRAIN / study / 'inputs.tsv')}


def configs(study):
    return [r['config_id'] for r in manifest.rows(TRAIN / study / 'configs.tsv')]


def gpu_scan(folder, name, extra):
    # The first six entries (excluding the duplicate) have the same slots in both binaries.
    scans = [('layout', 'DELAY', '1,2'), ('layout', 'PADDING', 'full,active')]
    if name.startswith('gpu-'):
        scans.append(('anchors', 'PROFILE', 'e8,prefix'))
    path = folder / (name + '.tsv')
    path.write_text('scan\tbackend\tsetting\tvalues\n' + ''.join(
        f'{scan}\tcuda\tLEV_GPU_{key}\t{values}\n' for scan, key, values in scans + extra))
    return path


def prepare(folder):
    folder.mkdir(parents=True)
    words = folder / 'inputs'
    e9 = folder / 'e9'
    subprocess.run([sys.executable, HERE.parent / 'e9/replay.py', e9], check=True)
    subprocess.run([sys.executable, TRAIN / 'inputs.py', e9, words], check=True)
    cases = {}
    for study in KEPT:
        for name, sha in inputs(study).items():
            if name not in cases:
                cases[name] = manifest.workload(ROOT, words / (name + '.txt'))
            if cases[name]['sha256'] != sha:
                raise ValueError(f'Input changed: {name}')

    def emit(name, scan, names, expected):
        path = folder / name
        path.mkdir()
        lists = [cases[k] for k in names]
        plans, requests = manifest.plan(ROOT, lists, processes=3, path=scan)
        if any(r['legality'] != 'legal' for r in requests):
            raise ValueError(f'Invalid request in {name}')
        for table, records in [('inputs', lists), ('configs', plans), ('requests', requests)]:
            manifest.write(path / (table + '.tsv'), records)
        (base, others, workloads), = batches(path, plans[0]['backend'])
        ids = [base, *others]
        if ids != expected or list(workloads) != list(names):
            raise ValueError(f'Unexpected configuration order or lists in {name}')
        print(name, len(ids), 'settings,', len(lists), 'lists, one batch')

    for study in ('serial', 'team'):
        emit(study, TRAIN / (study + '.tsv'), inputs(study), configs(study))

    names = list(dict.fromkeys(PRIMARY + list(inputs('traversal')) + list(inputs('layout'))))
    for study, extra in [
        ('traversal', [('solo', 'PROFILE', 'solo'), ('paired', 'PROFILE', 'prefix'),
                       ('paired', 'PAIRING', 'equal_stride')]),
        ('layout', [('wide', 'DELAY', '1,2'), ('wide', 'PADDING', 'wide')]),
    ]:
        name = 'gpu-' + study
        ids = GPU + [k for k in configs(study) if k not in GPU]
        emit(name, gpu_scan(folder, name, extra), names, ids)

    # Optional joint tests: complete each retained traversal bundle × layout face.
    for profile, anchor in zip(('e8', 'prefix'), KEPT['traversal'][1:], strict=True):
        name = 'cross-' + profile
        scan = gpu_scan(folder, name, [('layout', 'PROFILE', 'e9,' + profile)])
        # Profile varies fastest within each (delay, padding) pair.
        spec = manifest.cmake(ROOT)
        ids = [manifest.identity('cuda', manifest.resolve(spec, 'cuda', flags))
               for _, _, flags in manifest.scans(scan)]
        if len(set(ids)) != 8 or ids[::2] != KEPT['layout'] or ids[1] != anchor:
            raise ValueError(f'Incomplete GPU face: {name}')
        emit(name, scan, PRIMARY, ids)


if __name__ == '__main__':
    prepare(Path(sys.argv[1]))
