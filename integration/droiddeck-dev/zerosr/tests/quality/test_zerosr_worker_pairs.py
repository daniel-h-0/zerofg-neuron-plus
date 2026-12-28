"""Keep matched 1080p replay comparisons tied to their input and readback hashes."""

import copy
import json
import statistics
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "measurements/evidence/temporal"
sys.path.insert(0, str(ROOT / "temporal_bench"))
try:
    import worker_pairs as report
finally:
    sys.path.pop(0)


def load(stem):
    return json.loads((FOLDER / (stem + ".json")).read_bytes())


class WorkerPairs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows = report.load(FOLDER / "workers-26.json")
        cls.data = load("workers-26")
        cls.inputs = (
            load("continuous-26"),
            load("perception-26"),
            load("lab13-device"),
        )

    def stats(self, pair, mode, **where):
        samples = list(report.changes(self.rows, pair, mode, **where))
        cols = list(zip(*(d for _, d in samples), strict=True))
        return (
            len(samples),
            *(round(statistics.fmean(c), 2) for c in cols[:2]),
            *(sum(x < 0 for x in c) for c in cols[:2]),
        )

    def test_complete_paths(self):
        self.assertEqual(len(self.rows), 248)
        self.assertEqual(sum(c["frames"] - 14 for c, *_ in self.rows), 5360)
        self.assertEqual(
            [self.stats("npu", m) for m in report.MODES],
            [
                (76, -8.44, -10.24, 76, 76),
                (76, -9.21, -12.07, 76, 74),
                (48, -7.53, -5.05, 48, 48),
                (48, -8.91, -8.94, 48, 45),
            ],
        )
        self.assertEqual(
            [self.stats("gpu", m) for m in report.MODES],
            [
                (76, -4.52, -5.21, 76, 75),
                (76, -6.57, -7.93, 74, 70),
                (48, -4.88, -1.23, 47, 30),
                (48, -7.46, -6.79, 47, 43),
            ],
        )

    def test_held_resolve(self):
        self.assertEqual(
            [self.stats("network-npu", m) for m in report.MODES],
            [
                (76, -8.31, -11.05, 76, 76),
                (76, -5.91, -9.05, 76, 74),
                (48, -6.44, -5.56, 48, 48),
                (48, -5.48, -2.75, 47, 44),
            ],
        )
        self.assertEqual(
            [self.stats("network-gpu", m) for m in report.MODES],
            [
                (76, -3.91, -5.10, 74, 70),
                (76, -2.99, -4.09, 69, 67),
                (48, -3.72, -1.29, 46, 32),
                (48, -4.09, -0.24, 46, 24),
            ],
        )
        for pair, expected in [
            ("gpu", 235),
            ("network-gpu", 240),
            ("network-npu", 248),
        ]:
            self.assertEqual(
                sum(self.stats(pair, m, original_only=True)[0] for m in report.MODES),
                expected,
            )

    def test_specialists_and_archive(self):
        self.assertEqual(self.data["models"], load("panel-26")["models"])
        self.assertEqual(
            self.stats("npu", "raw", size="960x540"), (7, -7.91, -13.07, 7, 7)
        )
        self.assertEqual(
            self.stats("npu", "rgss", size="1280x720"), (7, -8.77, -6.75, 7, 6)
        )
        self.assertEqual(
            self.stats("network-gpu", "mixed", size="special"), (8, -3.66, 2.04, 8, 0)
        )
        self.assertEqual(
            sum(self.stats("npu", m, size="general")[0] for m in report.MODES), 204
        )
        for special, count, maxima in [
            (True, 12, (0.076, 0.14, 89)),
            (False, 58, (1.061, 3.161, 126)),
        ]:
            checks = [
                x
                for c, _, _, x, _ in self.rows
                if x and (c["size"] in report.SPECIAL) == special
            ]
            self.assertEqual(len(checks), count)
            self.assertEqual(
                tuple(round(max(abs(x[i]) for x in checks), 3) for i in (0, 1, 3)),
                maxima,
            )

    def test_reject_mispaired_runs(self):
        def invalid(change):
            d = copy.deepcopy(self.data)
            change(d["cases"])
            with self.assertRaises(ValueError):
                report.join(d, *self.inputs)

        invalid(lambda r: r.pop())
        invalid(lambda r: r.append(r[3]))
        invalid(lambda r: r[0].update(corrected=0))
        invalid(lambda r: r[0].update(locked=9))
        invalid(lambda r: r[0].update(inputs=r[1]["inputs"]))
        invalid(lambda r: r[0].update(original_reply=r[1]["common_reply"]))
        invalid(lambda r: r[0]["common"].__setitem__(0, -1))
        invalid(lambda r: r[0]["original"].__setitem__(5, float("nan")))
        invalid(lambda r: next(k for k in r if "rgb" in k)["rgb"].pop())
        invalid(lambda r: next(k for k in r if "device" in k).update(device="a" * 64))
        invalid(lambda r: next(k for k in r if "zero" in k).pop("zero"))
        invalid(
            lambda r: next(k for k in r if "near" in k)["near"]["gpu"].__setitem__(
                -1, "c" * 64
            )
        )
        invalid(lambda r: r[0]["full"].__setitem__(4, "a" * 64))


if __name__ == "__main__":
    unittest.main()
