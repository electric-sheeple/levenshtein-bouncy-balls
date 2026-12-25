"""Small slices of archived scans; no compiler or hardware needed."""
from pathlib import Path
import unittest

from interactions import interactions
from load import load


class Interactions(unittest.TestCase):
    def study(self, name, target):
        plan = Path('results/single-source/g1') / name
        db = load(plan, [plan / target])
        self.addCleanup(db.close)
        return db

    def test_outlier(self):
        db = self.study('bounded', 'freyja-team')
        rows = list(interactions(db, ('LEV_CPU_SORT_SHORT', 'OFF', 'prefix'),
                                 ('LEV_CPU_TEXTS', 'auto', 'bounded')))
        self.assertEqual(len(rows), 7 * 2 * 2)
        r, = (r for r in rows if r['input'] == 'one65' and r['transform'] == 'words' and r['process'] == 1)
        self.assertEqual([r[k] for k in ('us_00', 'us_10', 'us_01', 'us_11')], [31.74, 39.285, 28.043, 13.416])
        self.assertGreater(r['x_at_y0_pct'], 0)
        self.assertLess(r['x_at_y1_pct'], 0)
        self.assertAlmostEqual(r['predicted_us'], 34.709176276)
        self.assertAlmostEqual(r['residual_pct'], -61.347397318)

    def test_other_settings_stay_fixed(self):
        db = self.study('cpu', 'freyja-omp')
        rows = list(interactions(db, ('lev_cpu_sort_short', 'OFF', 'ON'), ('lev_cpu_texts', 'auto', '0')))
        self.assertEqual(len(rows), 4 * 2 * 2 * 2)
        self.assertEqual({r['lev_cpu_packs'] for r in rows}, {0, 1})

    def test_missing_corner(self):
        db = self.study('gpu', 'GB10-cuda')
        delay = ('lev_gpu_delay', '1', '2')
        self.assertFalse(list(interactions(db, delay, ('lev_gpu_padding', 'full', 'active'))))
        rows = list(interactions(db, delay, ('lev_gpu_padding', 'wide', 'active')))
        self.assertEqual(len(rows), 4 * 2 * 2)
        self.assertTrue(all(r['baseline_id'] != r['id_00'] for r in rows))
        with self.assertRaises(ValueError):
            list(interactions(db, delay, delay))


if __name__ == '__main__':
    unittest.main()
