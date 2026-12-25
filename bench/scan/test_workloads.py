"""Offline byte-for-byte contract for the train and holdout generators."""
import csv
from hashlib import sha256
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import workloads


class Inputs(unittest.TestCase):
    def test_profile(self):
        self.assertEqual(len(workloads.SHORT), 256)
        self.assertEqual(sum(workloads.SHORT), 1491)

    def test_split_contract(self):
        shapes = {'short72': (72, 0), 'short256': (256, 0), 'short1024': (1024, 0), 'mixed72': (72, 16)}
        short = set(workloads.SHORT)
        pins = {}
        with TemporaryDirectory(prefix='levenshtein-i-') as tmp:
            for split in ('train', 'holdout'):
                folder = Path(tmp) / split
                workloads.write(split, folder)
                expected = {f'{split}-{shape}-{n}' for shape in shapes for n in (1, 2)}
                self.assertEqual({p.stem for p in folder.glob('*.txt')}, expected)
                with (folder / 'inputs.tsv').open(encoding='ascii', newline='') as f:
                    rows = list(csv.DictReader(f, delimiter='\t'))
                self.assertEqual(len(rows), 8)
                self.assertEqual({row['input'] for row in rows}, expected)
                for row in rows:
                    name, shape = row['input'], row['shape']
                    self.assertEqual(row['split'], split)
                    self.assertEqual(row['seed'], 'lev-i1/' + name)
                    self.assertEqual(shape, name.split('-')[1])
                    data = (folder / (name + '.txt')).read_bytes()
                    pins[name] = sha256(data).hexdigest()
                    self.assertEqual(pins[name], row['sha256'])
                    self.assertEqual(data, workloads.generate(row['seed'], shape))
                    self.assertTrue(data.endswith(b'\n'))
                    words = data[:-1].split(b'\n')
                    self.assertEqual((len(words), sum(len(w) > 64 for w in words)), shapes[shape])
                    for w in words:
                        self.assertRegex(w, rb'^[a-z]+$')
                        self.assertTrue(len(w) in short or 65 <= len(w) <= 750)
                with self.assertRaises(FileExistsError):
                    workloads.write(split, folder)
            with self.assertRaises(ValueError):
                workloads.write('all', Path(tmp) / 'all')
        self.assertEqual(pins, workloads.PINS)
        self.assertEqual(len(set(pins.values())), 16)

    def test_no_postfilter(self):
        with patch.object(workloads, 'sampler', return_value=lambda n: 0):
            self.assertEqual(workloads.generate('test', 'short72'), b'aaa\n' * 72)


if __name__ == '__main__':
    unittest.main()
