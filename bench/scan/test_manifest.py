"""From the repository root: python3 path/to/test_manifest.py"""
from collections import Counter
from pathlib import Path
import unittest

from manifest import cmake, context, plan, resolve, workload, PROFILE, SPLIT

ROOT = Path('.')


class Retests(unittest.TestCase):
    def setUp(self):
        self.spec = cmake(ROOT)
        self.standard = workload(ROOT, 'standard')

    def test_existing_scans(self):
        configs, requests = plan(ROOT, [self.standard], workers=16, processes=2)
        self.assertEqual(len(requests), 106)
        ids = {r['config_id'] for r in requests}
        self.assertEqual(Counter(r['backend'] for r in configs if r['config_id'] in ids),
                         {'serial': 2, 'omp': 37, 'cuda': 48, 'hybrid': 8})
        self.assertEqual({r['config_id'] for r in configs}, ids | {r['baseline_id'] for r in requests})
        for row in requests:
            self.assertEqual(row['legality'], 'legal')
            self.assertTrue(row['baseline_id'])
            self.assertEqual((row['processes'], row['runs'], row['trials']), (2, 3, 51))

    def test_baseline_outside_scan(self):
        configs, requests = plan(ROOT, [self.standard], path=Path(__file__).with_name('pilot.tsv'))
        extra = {r['baseline_id'] for r in requests} - {r['config_id'] for r in requests}
        default, = (r for r in configs if r['config_id'] in extra)
        self.assertEqual(default['backend'], 'cuda')
        self.assertEqual(default['LEV_GPU_PADDING'], 'full')

    def test_fixed_specialists(self):
        configs, requests = plan(ROOT, [self.standard], path=Path(__file__).with_name('specialists.tsv'))
        self.assertEqual(len(configs), 8)
        self.assertEqual(len({r['source_sha256'] for r in requests}), 4)
        for r in configs:
            if r['ENTRY']:
                self.assertFalse(any(v for k, v in r.items() if k.startswith('LEV_')))
        for backend, entry in [('omp', 'route-a2'), ('cuda', 'multicore'), ('serial', 'unknown')]:
            with self.assertRaises(NotImplementedError):
                resolve(self.spec, backend, {'ENTRY': entry})
        with self.assertRaises(ValueError):
            resolve(self.spec, 'serial', {'ENTRY': 'route-a1', 'LEV_CPU_PACKS': '1'})

    def test_presets_are_not_axes(self):
        direct = resolve(self.spec, 'cuda', {PROFILE: 'e10'})
        overrides = resolve(self.spec, 'cuda', {'LEV_GPU_DELAY': '2', 'LEV_GPU_PADDING': 'active'})
        self.assertEqual(direct, overrides)
        self.assertNotEqual(direct, resolve(self.spec, 'cuda', {}))
        self.assertEqual(resolve(self.spec, 'cuda', {'LEV_GPU_ORDER': ''})['LEV_GPU_ORDER'], 'reverse')

    def test_cpu_and_hybrid(self):
        cpu = resolve(self.spec, 'serial', {})
        self.assertEqual(cpu['LEV_CPU_PACKS'], '0')
        self.assertEqual(cpu['LEV_CPU_TEXTS'], 'auto')
        hybrid = resolve(self.spec, 'hybrid', {})
        self.assertEqual(hybrid, {**cpu, **resolve(self.spec, 'cuda', {}), SPLIT: ''})
        for value, route in [('', 'original'), ('0', 'three_way'), ('72', 'three_way'), ('73', 'original')]:
            self.assertEqual(context('hybrid', {SPLIT: value}, self.standard, 20)[0], route)

    def test_inactive_is_not_illegal(self):
        settings = resolve(self.spec, 'omp', {'LEV_CPU_TEXTS': '16'})
        short = workload(ROOT, 'n256')
        for case, workers in [(self.standard, 16), (short, 1)]:
            self.assertIn('LEV_CPU_TEXTS', context('omp', settings, case, workers)[1])
        self.assertNotIn('LEV_CPU_TEXTS', context('omp', settings, short, 16)[1])
        prefix = resolve(self.spec, 'omp', {'LEV_CPU_SORT_SHORT': 'prefix'})
        self.assertNotIn('LEV_CPU_SORT_SHORT', context('omp', prefix, self.standard, 16)[1])
        self.assertNotIn('LEV_CPU_SORT_SHORT', context('omp', prefix, workload(ROOT, 'long9'), 16)[1])
        bounded = resolve(self.spec, 'omp', {'LEV_CPU_TEXTS': 'bounded'})
        for n in (31, 32):
            mixed = dict(words=n+1, over64=1, runs=0)
            self.assertEqual('LEV_CPU_TEXTS' in context('omp', bounded, mixed, 16)[1], n == 31)
        _, requests = plan(ROOT, [workload(ROOT, 'long9')])
        codegen = [r for r in requests if r['scan'] == 'gpu-codegen']
        self.assertEqual(len(codegen), 4)
        self.assertTrue(all('LEV_GPU_PAIRING' in r['inactive_axes'] and r['config_id'] for r in codegen))

    def test_domains(self):
        for backend, key, value in [('cuda', 'LEV_GPU_WAVE_UNROLL', '65'), ('cuda', PROFILE, 'e11'),
                                    ('cuda', 'LEV_GPU_DELAY', '0'), ('omp', 'LEV_CPU_TEXTS', '1'),
                                    ('serial', 'LEV_CPU_PACKS', '9'), ('serial', 'LEV_CPU_SORT_SHORT', 'reverse'),
                                    ('hybrid', SPLIT, '65537')]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                resolve(self.spec, backend, {key: value})
        with self.assertRaises(NotImplementedError):
            resolve(self.spec, 'cuda', {'LEV_WARPS_PER_BLOCK': '4'})


if __name__ == '__main__':
    unittest.main()
