from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from designs import GPU, PRIMARY, configs, manifest, prepare
from screen import choose, decisions, paired

IDS = ['default', 'other']


def table(standard=1., train=.95):
    return {'default': dict.fromkeys(PRIMARY, 1.),
            'other': dict.fromkeys(PRIMARY, train) | {'standard': standard}}


class FixedPlans(unittest.TestCase):
    def test_pair_first_and_require_two_processes(self):
        rows = [('standard', 'other', c, b, d, 4, 1)
                for c, b, d in [(1, 1, 1), (20, 100, 50), (100, 10, 10)]]
        rows.append(('one65', 'other', 1, 10, 10, 99, 99))
        (main, copy), drift, spans = paired(rows, IDS)
        self.assertEqual(main['other'], {'standard': 1.})
        self.assertEqual(copy['other'], {'standard': 1.})
        self.assertEqual(drift, 50)
        self.assertEqual(spans, {'default': 1, 'other': 4})
        with self.assertRaises(ValueError):
            paired(rows, IDS + ['absent'])

    def test_veto_per_target_not_on_average(self):
        group = [table(.90), table(1.015)]
        self.assertEqual(choose(group, IDS, 1), 'default')
        self.assertEqual(choose(group, IDS, 2), 'other')
        self.assertEqual(choose([table(train=.995)], IDS, 1), 'default')

    def test_missing_seed_blocks_choice(self):
        t = table()
        del t['default']['train-short1024-2']
        self.assertFalse(list(decisions('team', 'x', [(t, t)], IDS, IDS)))

    def test_challenger_and_copy_are_independent(self):
        t = table()
        t['other']['one65'] = 100
        t['other']['train-short72-1-b65'] = 100
        choice = list(decisions('team', 'x', [(t, table(1.1))], IDS, ['default']))[1]
        self.assertEqual(choice['train_pct'], -5)
        self.assertEqual(choice['full_id'], 'other')
        self.assertEqual(choice['copy_pick_id'], 'default')
        self.assertEqual(choice['shortlist_id'], 'default')

    def test_hindsight_is_not_a_fixed_plan(self):
        t = table(train=1.)
        t['other'].update({'train-short256-1': .5, 'train-short256-2': 2.})
        choice = next(decisions('team', 'x', [(t, t)], IDS, IDS))
        self.assertEqual(choice['full_id'], 'default')
        self.assertLess(choice['hindsight_pct'], 0)

    def test_gpu_designs(self):
        with TemporaryDirectory(prefix='levenshtein-i2-') as tmp:
            out = Path(tmp) / 'plans'
            prepare(out)
            planned = set()
            for name in ('gpu-traversal', 'gpu-layout', 'cross-prefix', 'cross-e8'):
                keys = [r['config_id'] for r in manifest.rows(out / name / 'configs.tsv')]
                self.assertEqual(len(keys), 8)
                if name.startswith('gpu-'):
                    self.assertEqual(keys[:6], GPU)
                    self.assertTrue(set(configs(name[4:])) <= set(keys))
                planned.update(keys)
                names = {r['input'] for r in manifest.rows(out / name / 'inputs.tsv')}
                self.assertTrue(set(PRIMARY) <= names)
                self.assertFalse(any(n.startswith('holdout') for n in names))
            self.assertEqual(len(planned), 16)


if __name__ == '__main__':
    unittest.main()
