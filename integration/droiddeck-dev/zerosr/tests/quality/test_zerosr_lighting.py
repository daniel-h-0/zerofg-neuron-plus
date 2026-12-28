"""Check half-resolution repeat history and matched ZeroSR light changes."""

import copy
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import lighting_pairs as pairs
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class LightingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.runs, cls.data, cls.parent = pairs.load(
            ROOT / "measurements/evidence/temporal/lighting-26.json"
        )

    def test_two_ages_and_repeat_digit_round_trip(self):
        # Exhaust both bytes, all repeat counts, and all five signed states.
        ax, ay, bx, by, count, sign = np.indices((9, 9, 9, 9, 9, 5), "i2")
        sign -= 2
        stored = (ax == 8) & (bx == 8) & (sign != 0)
        for dtype in (np.float16, np.float32):

            def sample(byte, dtype=dtype):
                encoded = byte.astype(dtype) * dtype(1 / 255)
                raw = np.rint(encoded.astype("f8") * 255)
                self.assertLessEqual(raw.max(), 254)
                unorm = (raw / 255).astype(dtype)
                return np.floor(unorm * dtype(255) + dtype(0.5))

            def unpack(m, digit, a, b, dtype=dtype):
                pair = m - 81 * digit
                hi = np.floor(pair * dtype(1 / 9) + dtype(0.01))
                np.testing.assert_array_equal(pair - 9 * hi, a)
                np.testing.assert_array_equal(hi, b)

            lo = count % 3
            flag = np.where(sign > 0, sign + 1, sign + 2)
            x = sample(np.where(stored, 243 + 3 * flag + lo, ax + 9 * bx + 81 * lo))
            y = sample(ay + 9 * by + 81 * (count // 3))
            special = x > 242.5
            code = np.floor((x - 243) * dtype(1 / 3) + dtype(0.01))
            trend = np.where(code >= 1.5, code - 1, code - 2)
            np.testing.assert_array_equal(np.where(special, trend, 0), sign * stored)
            first = np.where(
                special, x - 243 - 3 * code, np.floor(x * dtype(1 / 81) + dtype(0.003))
            )
            second = np.floor(y * dtype(1 / 81) + dtype(0.003))
            np.testing.assert_array_equal(first + 3 * second, count)
            unpack(np.where(special, 80 + 81 * first, x), first, ax, bx)
            unpack(y, second, ay, by)

    def test_exposure_and_drift_have_different_targets(self):
        m = pairs.chart
        with self.assertRaises(ValueError):
            m.exposure(m.PANEL, 0)
        with self.assertRaises(ValueError):
            m.exposure(m.EXTRA_SIZES[0], 0, truth=True)
        first = m.exposure(m.PANEL, 5744, truth=True, drift=True)
        # Only the second half of the drift chart has a real brightness ramp.
        np.testing.assert_array_equal(
            first[:, 32, 32], np.tile(first[0, 32, 32], (m.FRAMES, 1))
        )
        self.assertGreater(np.ptp(first[:, 329, 32, 1]), 4)
        del first
        second = m.exposure(m.PANEL, 5744, truth=True)
        self.assertGreater(np.ptp(second[:, 32, 32, 1]), 15)

    def test_lighting_and_drift_controls(self):
        for route in ("gpu", "npu"):
            a, b = route + "-r3", route + "-r4"
            for kind in ("lights", "pulses"):
                g = self.runs[kind]
                for metric in (0, 1):
                    self.assertLess(pairs.mean(g[b], metric), pairs.mean(g[a], metric))
                    self.assertLess(
                        pairs.mean(g[b], metric), pairs.mean(g["full"], metric)
                    )
            lights = self.runs["lights"]
            for row in (3, 5):
                self.assertLess(pairs.mean(lights[b], row=row), 4.1)
            self.assertGreater(pairs.mean(lights[b], row=4), 10.0)
            drift = self.runs["drift"]
            for metric in (0, 1):
                self.assertLess(
                    abs(pairs.mean(drift[a], metric) - pairs.mean(drift[b], metric)),
                    0.001,
                )
            self.assertEqual(
                pairs.mean(self.runs["chart"][a]), pairs.mean(self.runs["chart"][b])
            )
        for group in ("camera", "clean"):
            self.assertEqual(self.data["replays"][group]["changes"], {})
        self.assertEqual(len(self.data["replays"]["moving"]["changes"]), 1)
        self.assertEqual(len(self.data["replays"]["recorded"]["changes"]), 20)

    def test_reject_missing_or_unmatched_replays(self):
        for key in ("source", "reference", "packet", "labels"):
            broken = copy.deepcopy(self.data)
            cases = broken["charts"]["pulses"]["npu-r4"]["cases"]
            cases["408x230"][key] = "a" * 64
            with self.assertRaises(ValueError):
                pairs.checked(broken, self.parent)
        broken = copy.deepcopy(self.data)
        broken["replays"]["recorded"]["changes"].popitem()
        with self.assertRaises(ValueError):
            pairs.checked(broken, self.parent)


if __name__ == "__main__":
    unittest.main()
