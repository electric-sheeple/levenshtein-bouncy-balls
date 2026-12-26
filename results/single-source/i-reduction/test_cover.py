import sqlite3
import unittest

from cover import cells, frontier, loss


class CoverTest(unittest.TestCase):
    def test_keep_default_and_joint_winner(self):
        # The two single changes both lose, but the combination is essential.
        menus = list(frontier([[100, 120, 110, 50], [100, 99, 99, 200]]))
        self.assertEqual(menus[0], ((0,), 100))
        self.assertEqual(menus[1][0], (0, 3))
        self.assertEqual(menus[-1][1], 0)

    def test_worst_relative_loss_not_mean_or_absolute(self):
        menus = list(frontier([[1100, 1000, 1100], [20, 20, 10]]))
        self.assertEqual(menus[1], ((0, 2), 10))
        self.assertEqual(loss([101, 100], (0,)), 1)

    def test_ignore_control_and_require_two_clean_processes(self):
        db = sqlite3.connect(':memory:')
        self.addCleanup(db.close)
        db.execute('''CREATE TABLE medians (system, affinity, batch, executable_sha256, input,
                      input_sha256, transform, process, status, config_id, median_us, control)''')
        def add(proc, status, value, control=0):
            db.execute("INSERT INTO medians VALUES ('s','a',1,'e','i','h','words',?,?,1,?,?)",
                       (proc, status, value, control))
        add(1, 'reserved', 10)
        add(1, 'reserved', 1, 1)
        add(2, 'noisy', 1)
        self.assertEqual(next(cells(db, [1]))[1:], (1, []))
        add(3, 'reserved', 12)
        self.assertEqual(next(cells(db, [1]))[1:], (2, [11]))
        with self.assertRaises(ValueError):
            list(cells(db, [1, 2]))
