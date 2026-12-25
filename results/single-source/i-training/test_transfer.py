"""Offline checks for the counterfactual scan budgets."""
from itertools import product
import sqlite3
from unittest import TestCase, main

from transfer import configurations, select, summarize, transfer


class Masked(dict):
    def __init__(self, budget, values):
        super().__init__(values)
        self.budget = budget

    def __getitem__(self, point):
        if sum(point) > self.budget:
            raise AssertionError('Tuning peeked at an unmeasured time')
        return super().__getitem__(point)


class Transfer(TestCase):
    def test_designs(self):
        for study, n in [('team', 8), ('serial', 4), ('layout', 4), ('traversal', 4)]:
            self.assertEqual(len(configurations(study)), n)

    def test_both_lose_alone(self):
        square = dict(zip(product((0, 1), repeat=2), [4, 6, 8, 1]))
        self.assertEqual(select(Masked(1, square), 1), (0, 0))
        self.assertEqual(select(Masked(2, square), 2), (1, 1))

    def test_pair_model_can_miss_winner(self):
        # Independent flips predict 001. Pair terms predict 111 at
        # 2*2*2*8/(4*8*8) = 0.25, but it actually costs 9.
        cube = dict(zip(product((0, 1), repeat=3), [8, 4, 8, 2, 8, 2, 2, 9]))
        for order, choice in enumerate([(0, 0, 1), (1, 1, 1), (0, 1, 1)], 1):
            self.assertEqual(select(Masked(order, cube), order), choice)

    def test_quota(self):
        data = [dict(process=p, entry_index=i, config_id='a', control=i == 2, status=status,
                     median_us=t, round_span_pct=1)
                for p, status, t in [(1, 'reserved', 4), (2, 'noisy', 1), (3, 'reserved', 8)]
                for i in (1, 2)]
        self.assertEqual(summarize(data, ['a']), ((2, 0, 1), {'a': 6}))
        self.assertEqual(summarize(data[2:4], ['a']), ((0, None, None), {}))

    def test_cross_prediction_and_missing_evidence(self):
        db = sqlite3.connect(':memory:')
        self.addCleanup(db.close)
        db.execute("""CREATE TABLE medians(system, affinity, batch, executable_sha256, transform, input,
                      process, status, entry_index, control, config_id, median_us, round_span_pct)""")
        ids = configurations('serial')
        origin, joint = ids[0, 0], ids[1, 1]
        for seed, times in [('1', [4, 6, 8, 1]), ('2', [2, 6, 8, 9])]:
            entries = [origin, origin, ids[0, 1], ids[1, 0], joint]
            db.executemany("""INSERT INTO medians VALUES
                               ('test','0',1,'exe','words',?,?,'reserved',?,?,?,?,1)""",
                           [(f'train-short72-{seed}', p, i, i == 2, key, t)
                            for p in (1, 2, 3)
                            for i, (key, t) in enumerate(zip(entries, [times[0], *times]), 1)])
        forward, reverse = transfer('serial', db)
        # Train on 1, pay the price on 2, even though its best choice is different.
        self.assertEqual(forward[-3:-1], [joint, 9])
        self.assertEqual(reverse[-3:-1], [origin, 4])
        db.execute("UPDATE medians SET status='noisy' WHERE input='train-short72-1' AND process>1")
        for row in transfer('serial', db):
            self.assertEqual(row[-10:], [None] * 10)


if __name__ == '__main__':
    main()
