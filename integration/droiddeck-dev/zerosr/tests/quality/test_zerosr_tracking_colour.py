"""Check registered colour variation independently of the brightness score."""

import copy
import json
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import tracking_colour as colour
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class ColourTests(unittest.TestCase):
    def test_colour_axes(self):
        a = np.array([[0, 100, 255, 0], [0, 100, 0, 255], [0, 100, 0, 0]], "u1")
        u, v = colour.components(a)
        np.testing.assert_array_equal(u, [0, 0, 127.5, 0])
        np.testing.assert_array_equal(v, [0, 0, -63.75, 127.5])

    def test_noisy_border_of_equal_brightness(self):
        x = np.full((3, 16, 16), 80.0, dtype="f4")
        self.assertTrue(colour.mask(x).item())
        x[:, 0, 0] += [12, 0, -12]
        self.assertTrue(colour.mask(x).item())
        x[:, 0, 0] += [1, 0, -1]
        self.assertTrue(colour.detail.quiet_tiles(x.mean(axis=0)).item())
        self.assertFalse(colour.mask(x).item())

    def test_channel_pooling_and_paired_change(self):
        h, w = 28, 28
        signal = 2 * (np.indices((h, w))[1] % 2).astype("f4") - 1
        ref = colour.detail.fine(signal, 1)
        select = np.ones((2, 2), bool)
        common = select.copy()
        common[0] = False
        # The first channel is exact. In the other, the error is a second
        # copy of the signal. The preceding frame had the opposite error.
        a = colour.sample(signal, ref, select, common, -signal, 2)
        row = {"signal": colour.detail.energy(ref), "tiles": 4, "pairs": 2}
        v = colour.reduce_colour(row, a, h * w)
        self.assertEqual(v["contrast"], 2.0)
        self.assertEqual(v["other"], 0.0)
        self.assertAlmostEqual(v["image"], 2**-0.5)
        self.assertAlmostEqual(v["quiet"], 2**-0.5)
        self.assertAlmostEqual(v["grid"], 2**-0.5)
        self.assertAlmostEqual(v["change"], 2**0.5)
        self.assertEqual(colour.sample(signal, ref, select, None, None, 2)[-1], 0)
        self.assertEqual(colour.sample(signal, ref, select, common, signal, 2)[-1], 0)

    def test_reject_impossible_energy(self):
        row = {"signal": 2.0, "tiles": 4, "pairs": 2}
        for key, value in (
            ("signed", 4.0),
            ("change", 4.01),
            ("quiet", 1.01),
            ("grain", 1.01),
            ("error", float("nan")),
            ("fine", -1.0),
        ):
            a = dict.fromkeys(colour.SUMS, 1.0)
            a[key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                colour.reduce_colour(row, list(a.values()), 28 * 28)


@unittest.skipIf(np is None, "NumPy required")
class ColourLedger(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((FILES / "tracking-colour-27.json").read_bytes())
        cls.rows = colour.audit(cls.data, FILES)

    def test_all_registered_windows(self):
        self.assertEqual(len(self.rows), 24)
        self.assertTrue(all(len(row) == 13 for row in self.rows.values()))

        for size, grain, other in (
            ("640x360", 0.3618, 0.6100),
            ("852x480", 0.3571, 0.7208),
        ):
            with self.subTest(size=size):
                rows = [
                    row
                    for k, row in self.data["rows"].items()
                    if k.endswith("-" + size)
                ]
                self.assertEqual(sum(row["tiles"] for row in rows), 864890)
                self.assertEqual(sum(row["pairs"] for row in rows), 805660)
                avg = colour.detail.averages(self.rows, size, "rgss-r7_gpu")
                self.assertAlmostEqual(avg["grain"], grain, places=4)
                self.assertAlmostEqual(avg["other"], other, places=4)

    def test_colour_tradeoff(self):
        for key, row in self.rows.items():
            for role in ("rgss-r7_gpu", "rgss-r7_npu_reference"):
                with self.subTest(key=key, role=role):
                    for metric in ("image", "grain", "grid"):
                        self.assertLess(row[role][metric], row["rgss-full"][metric])
                    self.assertGreater(row[role]["other"], row["rgss-full"]["other"])

    def test_identical_routes_share_measurements(self):
        data = copy.deepcopy(self.data)
        _, _, paths, _ = colour.inputs(FILES, data["detail"])
        for k, routed in paths.items():
            seen = set()
            for role, path in routed.items():
                if path in seen:
                    data["rows"][k]["routes"][role][0] += 1
                    with self.assertRaisesRegex(ValueError, "same pictures"):
                        colour.audit(data, FILES)
                    return
                seen.add(path)
        self.fail("missing identical-route control")

    def test_mismatched_sources_or_count(self):
        data = copy.deepcopy(self.data)
        data["detail"] = "0" * 64
        with self.assertRaises(ValueError):
            colour.audit(data, FILES)
        for k in ("tiles", "pairs", "signal", "routes"):
            data = copy.deepcopy(self.data)
            row = next(iter(data["rows"].values()))
            row[k] = {} if k == "routes" else (10**9 if k == "tiles" else 0)
            with self.subTest(field=k), self.assertRaises(ValueError):
                colour.audit(data, FILES)


if __name__ == "__main__":
    unittest.main()
