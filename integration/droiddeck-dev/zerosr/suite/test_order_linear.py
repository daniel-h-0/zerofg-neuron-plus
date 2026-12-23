"""Offline O78 trace sanity checks."""
import unittest

from order_linear import analyze, read


def group(i, copies=2):
    s = i*25000
    return [i, s, s+20000, s+30000, s+30200, s+31000, 12500,
            2, 2, 2, 0, 1920, 1080, 1920, 1080, 1, 1, 1, 0,
            s+500, s+5500, s+18000, s+20500, int(copies > 0), copies]


class TraceTest(unittest.TestCase):
    def test_overlap(self):
        lines = ['log O78 ' + ' '.join(map(str, group(i))) for i in range(50)]
        a = analyze(read(lines, 1), 3, True)
        self.assertEqual(a['groups'], 40)
        self.assertEqual(a['older_at_ingress'], [1, 39])
        self.assertEqual(a['shown'], 80)
        self.assertEqual(a['stages']['output_wait'], [9.5]*3)
        self.assertEqual(a['stages']['input_wait'], [5]*3)
        self.assertEqual(a['fence'], [30]*3)
        self.assertEqual(a['interval'], [25]*3)

    def test_reject(self):
        for i, value in [(0, 0), (3, 40100), (9, 3), (10, 1), (11, 1280),
                         (15, 0), (17, 0), (18, 1), (21, 46000), (23, 0), (24, 1)]:
            r = group(1)
            r[i] = value
            with self.subTest(i=i), self.assertRaises(ValueError):
                analyze([group(0), r], 3, True)
        with self.assertRaises(ValueError):
            read(['O78 1 2'], 30)

    def test_separate_miss_cut_and_gap(self):
        r = group(2, 0)
        r[9:11] = [0, 1]
        r[3:6] = [115000, 115100, 115300]
        a = analyze([group(0, 0), r], 3, False)
        self.assertEqual((a['cuts'], a['missing_slots'], a['gaps']), (1, 1, 1))
        self.assertEqual(a['over60'], 1)
        self.assertEqual(a['over60_stages']['output_wait'][0], 44.5)


if __name__ == '__main__':
    unittest.main()
