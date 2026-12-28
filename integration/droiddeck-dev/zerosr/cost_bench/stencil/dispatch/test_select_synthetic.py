"""Verify failure on holdout contamination and directional regressions."""
import hashlib
import json
from pathlib import Path
import sys
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from select_synthetic import report, select


def source():
    def group(ms):
        return {'all': {k: ms for k in ('paired', 'four_round_paired', 'first', 'retry',
                                        'ordinary_first', 'trial_first')},
                **{str(n): {'paired': ms} for n in (2, 3, 4)}}
    return [dict(driver=driver, height=h, kind='synthetic', rounds=4, phases=105,
                 a=group(-.02), b=group(-.01))
            for driver in ('system', 'turnip') for h in (720, 1080)]


class Selection(unittest.TestCase):
    def test_measured_result(self):
        script = (HERE / 'select_synthetic.py').read_bytes()
        receipt = (HERE / 'selection.json').read_bytes()
        self.assertEqual(hashlib.sha256(script).hexdigest(),
                         '6a437e81c867f034d669e32fd7d48bb2142f99f07b837957c2022ee60e53af26')
        self.assertEqual(hashlib.sha256(receipt).hexdigest(),
                         '55276456c67b76fd443c9685cdd59bc14fdf351993d5db76cac0ba3083f0f0d6')
        measured = report(HERE / 'search/strike-device.json', HERE / 'gather/grouped-device.json')
        self.assertEqual(measured, json.loads(receipt))
        for group in measured.values():
            self.assertIsNone(group['pick'])
            self.assertFalse(any(v['eligible'] for v in group['scores'].values()))

    def test_negative_controls(self):
        cases = (('all', 'paired', 0), ('all', 'four_round_paired', 0), ('all', 'ordinary_first', .10),
                 ('all', 'trial_first', .1), ('all', 'first', .1), ('all', 'retry', .1),
                 ('2', 'paired', .1), ('3', 'paired', .1), ('4', 'paired', .1))
        names = ('a', 'b')
        for table, field, delta in cases:
            cells = source()
            self.assertEqual(select(cells, names)['pick'], 'a')
            cells[0]['a'][table][field] = delta
            self.assertEqual(select(cells, names)['pick'], 'b')
            cells[1]['b'][table][field] = delta
            self.assertIsNone(select(cells, names)['pick'])

    def test_reject_out_of_set(self):
        for key, value in (('phases', 104), ('kind', 'real'), ('kind', 'rw1'), ('rounds', 1),
                           ('height', 1080), ('driver', 'turnip')):
            cells = source()
            cells[0][key] = value
            with self.assertRaises(ValueError):
                select(cells, ('a', 'b'))


if __name__ == '__main__':
    unittest.main()
