"""Offline stock-output and real-manifest checks. Run from the repository root."""
from pathlib import Path
import unittest
from unittest.mock import patch

import manifest
import run


ENTRIES = ('final', 'final-control', 'v123')


def output():
    # Unsorted doubles in capture order, then the stock driver's six-digit median.
    lines = ['# Threads: 2', '# CPUs: 3 8', '# Boundary checks passed.',
             '# Toolchain: GNU 14, omp', 'input\trun\timplementation\tmedian_us']
    for label in ('words', 'letters'):
        for r in (1, 2, 3):
            for i, entry in enumerate(ENTRIES):
                key = f'{label}\t{r}\t{entry}'
                times = [r + i + t * .000123 for t in range(50, -1, -1)]
                lines.extend(['# trials\t' + key + '\t' + '\t'.join(map(str, times)),
                              key + '\t' + format(times[25], '.6g')])
    return '\n'.join(lines) + '\n'


class Parse(unittest.TestCase):
    def test_roundtrip(self):
        raw = run.parse(output(), ENTRIES, [8, 3])
        self.assertEqual(len(raw), 2 * 3 * len(ENTRIES))
        self.assertEqual(raw['letters', 3, 'v123'], [5 + t * .000123 for t in range(50, -1, -1)])

    def test_reject_bad_output(self):
        text = output()
        raw, summary = text.splitlines()[5:7]
        head, _ = raw.rsplit('\t', 1)
        for what, broken in {
            'boundary': text.replace('# Boundary checks passed.', ''),
            'threads': text.replace('Threads: 2', 'Threads: 1'),
            'CPU set': text.replace('CPUs: 3 8', 'CPUs: 3 9'),
            'missing trial': text.replace(raw, head),
            'duplicate trials': text + raw,
            'duplicate median': text + summary,
            'missing control': text.replace('final-control', 'unknown'),
            'incomplete second input': text.split('# trials\tletters')[0],
            'bad median': text.replace(summary, 'words\t1\tfinal\t9'),
            **{x: text.replace(raw, head + '\t' + x) for x in ('0', '-1', 'nan', 'inf')},
        }.items():
            with self.subTest(what=what), self.assertRaises(ValueError):
                run.parse(broken, ENTRIES, [3, 8])


class Batches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cases = [manifest.workload(run.ROOT, name) for name in ('standard', 'long9')]
        _, requests = manifest.plan(run.ROOT, cases, workers=16, processes=2)
        cls.requests = [{k: '' if v is None else str(v) for k, v in r.items()} for r in requests]

    def batches(self, backend, requests):
        with patch.object(run, 'rows', return_value=iter(requests)):
            return list(run.batches(Path('.'), backend))

    def test_no_aliases_or_dropped_paths(self):
        for backend in ('cuda', 'omp'):
            batches = self.batches(backend, self.requests)
            relevant = [r for r in self.requests if r['backend'] == backend]
            base = relevant[0]['baseline_id']
            seen = []
            for baseline, configs, cases in batches:
                self.assertEqual(base, baseline)
                self.assertLessEqual(len(configs), 7)
                self.assertEqual(set(cases), {'standard', 'long9'})
                for key, flags in configs.items():
                    self.assertEqual(key, manifest.identity(backend, flags))
                    seen.append(key)
            self.assertCountEqual(seen, {r['config_id'] for r in relevant} - {base})

    def test_only_default_and_noise_control(self):
        default = next(r for r in self.requests if r['config_id'] == r['baseline_id'])
        batch, = self.batches(default['backend'], [default])
        self.assertEqual(batch[:2], (default['baseline_id'], {}))

    def test_stale_or_inconsistent(self):
        row = self.requests[0]
        for field in ('source_sha256', 'config_id', 'baseline_id', 'scope', 'runs', 'trials',
                      'input_sha256', 'processes', 'workers'):
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.batches(row['backend'], [row, {**row, field: '42'}])
        with self.assertRaises(ValueError):
            self.batches(row['backend'], [{**row, 'legality': 'invalid'}])


if __name__ == '__main__':
    unittest.main()
