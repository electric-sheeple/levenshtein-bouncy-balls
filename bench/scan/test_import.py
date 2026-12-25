"""Small synthetic complete scans, including a second batch, aliases and local series IDs."""
import csv
from io import StringIO
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from catalog import export
from load import load
from manifest import plan, snapshot, write


class Import(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.plan = root = Path(tmp.name)
        scans = root / 'scans.tsv'
        scans.write_text('scan\tbackend\tsetting\tvalues\n'
                         'packs\tomp\tLEV_CPU_PACKS\t0,1,2,3,4,5,6,7,8\n'
                         'alias\tomp\tLEV_CPU_PACKS\t1\n')
        self.cases = [dict(input=name, sha256=name, words=10, over64=0) for name in ('a', 'b')]
        configs, requests = plan(Path('.'), self.cases, workers=2, processes=2, path=scans)
        for table, records in [('inputs', self.cases), ('configs', configs), ('requests', requests)]:
            write(root / f'{table}.tsv', records)
        self.source = requests[0]['source_sha256']
        self.keys = [c['config_id'] for c in configs]
        self.result = self.fixture('one')

    def fixture(self, host):
        folder = self.plan / host
        folder.mkdir()
        builds, series = [], []
        base, *others = self.keys
        for batch, keys in enumerate((others[:7], others[7:]), 1):
            target = dict(backend='omp', batch=batch, executable_sha256=host + str(batch))
            for key in [base, *keys]:
                builds.append(dict(**target, source_sha256=self.source, config_id=key, arch='native',
                                   toolchain='cc', region='primary_text', code_bytes=10, code_sha256=key))
            for case in self.cases:
                for p in (1, 2):
                    for label in ('words', 'letters'):
                        for i, key in enumerate([base, base, *keys], 1):
                            series.append(dict(series_id=len(series)+1, system=host, **target, compiler='cc',
                                               affinity='1,2', input=case['input'], input_sha256=case['sha256'],
                                               transform=label, process=p, entry_index=i, config_id=key,
                                               control=int(i == 2), scope='call', throttles=0 if p == 1 else None,
                                               status='reserved' if p == 1 else 'noisy'))
        write(folder / 'builds.tsv', builds)
        write(folder / 'series.tsv', series)
        with (folder / 'samples.tsv').open('w', newline='') as f:
            writer = csv.writer(f, delimiter='\t', lineterminator='\n')
            writer.writerow(('series_id', 'round', 'trial', 'us'))
            writer.writerows((s['series_id'], r, t, 100*r + t + s['entry_index'])
                             for s in series for r in (1, 2, 3) for t in range(1, 52))
        self.seal(folder)
        return folder

    def seal(self, folder):
        (folder / 'receipt.sha256').write_text(snapshot(self.plan, folder))

    def test_complete(self):
        db = load(self.plan, [self.result, self.fixture('two')])
        self.addCleanup(db.close)
        self.assertEqual(db.execute('SELECT count(*) FROM effects').fetchone()[0], 2*8*2*2*2)
        self.assertEqual(db.execute('SELECT DISTINCT baseline_us,duplicate_us,median_us FROM effects '
                                    'WHERE entry_index=3').fetchall(), [(227, 228, 229)])

    def test_catalog(self):
        index = self.plan / 'index.tsv'
        write(index, [dict(study='.', role='diagnostic', question='test')])
        for processes in (False, True):
            out = StringIO()
            export(index, out, processes)
            data = list(csv.DictReader(out.getvalue().splitlines(), delimiter='\t'))
            self.assertEqual(len(data), 64 if processes else 32)
            self.assertEqual({r['role'] for r in data}, {'diagnostic'})
            self.assertEqual({r['baseline_code_sha256'] for r in data}, {self.keys[0]})
            self.assertEqual({r['lev_cpu_packs'] for r in data}, set('12345678'))
            self.assertEqual('median_us' in data[0], processes)

    def test_quality_keeps_bad_rounds_and_reversals(self):
        db = load(self.plan, [self.result])
        self.addCleanup(db.close)
        query = """SELECT processes, noisy, reserved_processes, round_order,
                          worst_duplicate_pct, candidate_span_pct
                   FROM comparison_checks WHERE input='a' AND transform='words' AND config_id=?"""
        def check():
            return db.execute(query, (self.keys[1],)).fetchone()
        self.assertEqual(check()[:4], (2, 1, 1, 'overlap'))
        self.assertAlmostEqual(check()[4], 100/227)
        self.assertAlmostEqual(check()[5], 20000/229)
        update = """UPDATE samples SET us=? WHERE series_id IN
                    (SELECT series_id FROM series WHERE entry_index=3 AND process=?)"""
        db.executemany(update, [(10, 1), (10, 2)])
        self.assertEqual(check()[3], 'faster')
        db.execute(update, (500, 2))
        self.assertEqual(check()[3], 'inconsistent')

    def test_receipt(self):
        samples = self.result / 'samples.tsv'
        samples.write_text(samples.read_text().replace('\t102\n', '\t999\n', 1))
        with self.assertRaisesRegex(ValueError, 'receipt'):
            load(self.plan, [self.result])

    def test_reuse_build(self):
        second = self.fixture('two')
        for name in ('series', 'builds'):
            path = second / (name + '.tsv')
            path.write_text(path.read_text().replace('two', 'one').replace('1,2', '3,4'))
        self.seal(second)
        db = load(self.plan, [self.result, second])
        self.addCleanup(db.close)
        self.assertEqual(db.execute('SELECT count(*) FROM builds').fetchone()[0], 10)
        self.assertEqual(db.execute('SELECT count(DISTINCT affinity) FROM effects').fetchone()[0], 2)

    def reject(self, table, change):
        path = self.result / f'{table}.tsv'
        original = path.read_text()
        try:
            changed = change(original)
            self.assertNotEqual(changed, original)
            path.write_text(changed)
            self.seal(self.result)  # Test the contents independently of their hashes.
            with self.assertRaises(ValueError):
                load(self.plan, [self.result])
        finally:
            path.write_text(original)

    def test_numeric_fields(self):
        for bad in ('nan', 'inf', '-1', '0', '1e999', 'oops'):
            with self.subTest(us=bad):
                self.reject('samples', lambda s: s.replace('\t102\n', f'\t{bad}\n', 1))
        for bad in ('1\t1\t1.5', '1\t1.5\t1', '0\t1\t1'):
            with self.subTest(key=bad):
                self.reject('samples', lambda s: s.replace('1\t1\t1\t102', bad + '\t102', 1))
        self.reject('samples', lambda s: s.rsplit('\n', 2)[0] + '\n')

    def test_missing_invocation(self):
        # Drop a complete suffix including its samples: one transform, process, list, or batch.
        for n in (3, 6, 12, 24):
            with self.subTest(missing=n):
                partial = self.fixture(f'partial{n}')
                for table, count in [('series', n), ('samples', n * 153)]:
                    path = partial / f'{table}.tsv'
                    path.write_text(''.join(path.read_text().splitlines(True)[:-count]))
                self.seal(partial)
                with self.assertRaises(ValueError):
                    load(self.plan, [partial])

    def test_status_and_manifest(self):
        self.reject('series', lambda s: s.replace('reserved', 'exploratory', 1))
        self.reject('series', lambda s: s.replace('noisy', 'reserved'))
        self.reject('series', lambda s: s.replace('\t1,2\t', '\t1\t'))
        self.reject('series', lambda s: s.replace(self.keys[1], 'tmp').replace(self.keys[2], self.keys[1])
                    .replace('tmp', self.keys[2]))
        self.reject('builds', lambda s: s.replace(self.source, 'other'))


if __name__ == '__main__':
    unittest.main()
