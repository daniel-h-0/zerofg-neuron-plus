"""Small tests for the offline balanced replay analysis. No private files."""
import unittest

import numpy as np

from hardware import harm, probe_windows, windows


class HardwareAnalysis(unittest.TestCase):
    def test_harm_counts_even_when_net_change_is_zero(self):
        a = np.full((1, 4, 4), 100, "u1")
        ref = a.copy()
        ref[0, 0, :3] = 200
        ref[0, 2, :3] = 150
        b = a.copy()
        b[0, :3, :3] = 200
        masks = dict(compass=[0, 1], counter=[], solid=[], translucent=[], compass_halo=[1])
        counts = harm(a, b, ref, masks)
        self.assertEqual(counts, dict(better=1, worse=1, tied=1, outside=1, halo=1, halo_worse=1,
                                     worst_pixel=100.0))
        self.assertFalse(any(harm(a, a, ref, masks).values()))

    def test_split_and_periods(self):
        rows = np.ones((96, 13))
        rows[:, 0] = np.arange(96)
        rows[:, 10:12] = (16, 20)
        rows[31, 10] = 20
        rows[32, 11] = 34
        result = windows(rows, False)
        self.assertEqual(result["first32"]["interval"], [16, 16, 20])
        self.assertEqual(result["first32"]["interval_over_period"], 1)
        self.assertEqual(result["first32"]["over"], 0)
        self.assertEqual(result["last64"]["over"], 1)
        rows[5, 0] = 6
        with self.assertRaisesRegex(ValueError, "invalid timing"):
            windows(rows, False)

    def test_pair_accounting(self):
        rows = np.ones((96, 7))
        rows[:, 0] = np.arange(96)
        rows[:, 3:] = (10, 12, 1, 13)
        rows[-1, 5:] = (5, 17)
        self.assertEqual(windows(rows, True)["all"]["over"], 1)
        rows[0, 4] = 13
        with self.assertRaisesRegex(ValueError, "pair timing"):
            windows(rows, True)

    def test_probe_return_to_same_point(self):
        rng = np.random.default_rng(62)
        frames = rng.uniform(0, 255, (32, 32, 32))
        offsets = np.array([[-2, -6], [6, -2], [-6, 2], [2, 6]])/16
        self.assertEqual(probe_windows(frames, offsets)["votes"], [])
        frames[2] = frames[30]
        [vote] = probe_windows(frames, offsets)["votes"]
        self.assertEqual((vote["start"], vote["record"]), (62, 35))
        self.assertGreater(min(vote["middle"]), 20)
        self.assertEqual(probe_windows(np.zeros_like(frames), offsets)["votes"], [])


if __name__ == "__main__":
    unittest.main()
