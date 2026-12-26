"""Export static settings without running a compiler or touching measurement files."""
from contextlib import redirect_stdout
import io
from pathlib import Path
import re
from tempfile import TemporaryDirectory
import unittest

import export
import manifest


class Standalone(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory(prefix='levenshtein-export-')
        self.addCleanup(tmp.cleanup)
        self.plan = Path(tmp.name)
        self.out = self.plan / 'out'

    def test_defaults_are_the_solver_fallbacks(self):
        with redirect_stdout(io.StringIO()):
            export.export(self.out)
        self.assertEqual({p.name for p in self.out.iterdir()}, {'CMakeLists.txt', 'levenshtein.cpp'})
        src = (export.ROOT / 'levenshtein.cpp').read_text()
        expected = re.sub(r'#ifdef LEV_.*?#else\n(.*?)#endif\n', r'\1', src, flags=re.S)
        got = (self.out / 'levenshtein.cpp').read_text()
        self.assertEqual(got[got.index('#include'):], expected[expected.index('#include'):])
        self.assertNotIn('LEV_', got)
        with self.assertRaises(FileExistsError):
            export.export(self.out)

    def test_one_file_three_plans(self):
        scan = self.plan / 'scan.tsv'
        scan.write_text('scan\tbackend\tsetting\tvalues\n'
                        'a\tserial\tLEV_CPU_TEXTS\t0\n'
                        'b\tomp\tLEV_CPU_TEXTS\t32\n'
                        'b\tomp\tLEV_CPU_SORT_SHORT\tON\n'
                        'b\tomp\tLEV_CPU_TRIM\tOFF\n'
                        'c\tcuda\tLEV_GPU_PROFILE\te8\n'
                        'c\tcuda\tLEV_GPU_PADDING\tactive\n')
        root = export.ROOT
        _, requests = manifest.plan(root, [manifest.workload(root, 'standard')], path=scan)
        path = self.plan / 'requests.tsv'
        manifest.write(path, requests)
        plans = {r['backend']: (self.plan, r['config_id']) for r in requests}
        with redirect_stdout(io.StringIO()):
            export.export(self.out, **plans)
        got = (self.out / 'levenshtein.cpp').read_text()
        self.assertIn('executor == exec::cpuSerial', got)
        self.assertIn('? Plan{0, JobSize::bytes, 0, Sort::mixed, true}', got)
        self.assertIn(': Plan{0, JobSize::fixed, 32, Sort::all, false}', got)
        self.assertIn('gpu{Order::length, Pairing::equal_stride, 2, 32, 32, 1, Padding::active}', got)
        with self.assertRaises(ValueError):
            export.selected('serial', plans['omp'])
        path.write_text(path.read_text().replace(requests[0]['source_sha256'], 'stale'))
        with self.assertRaisesRegex(ValueError, 'Stale'):
            export.selected('serial', plans['serial'])


if __name__ == '__main__':
    unittest.main()
