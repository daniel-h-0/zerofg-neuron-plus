"""Check picture identity and motion coverage during temporal stalls."""

import copy
import hashlib
import itertools
import json
import sys
import tempfile
import unittest
from pathlib import Path

BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"
sys.path.insert(0, str(BENCH))
try:
    import hitch_pairs as paired
    import hitches as bench
finally:
    sys.path.pop(0)


class HitchEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = BENCH.parent / "measurements/evidence/temporal"
        cls.records = paired.load(root / "hitches-26.json")
        cls.references = [
            json.loads((root / f"{name}-26.json").read_bytes())
            for name in ("continuous", "phase", "phase-recovery", "sources")
        ]

    def test_control_and_release_deltas(self):
        faults = [r for r in self.records["cases"] if r["event"] != "normal"]
        validation = self.records["validation"]
        self.assertEqual(sum(r["locked"] for r in faults), 5868)
        self.assertEqual(sum(r["locked"] for r in validation), 5856)
        for cases, route, control, wrong, ends, image, motion, wins, losses in [
            (faults, "gpu", "before", [605, 362], [5, 0], -3.25, -7.41, 66, 0),
            (
                faults,
                "npu_reference",
                "before",
                [605, 362],
                [5, 0],
                -3.34,
                -7.62,
                66,
                0,
            ),
            (faults, "gpu", "full", [799, 362], [3, 0], -9.31, -17.45, 134, 10),
            (
                faults,
                "npu_reference",
                "full",
                [799, 362],
                [3, 0],
                -11.29,
                -20.71,
                140,
                4,
            ),
            (validation, "gpu", "before", [1050, 540], [9, 8], -8.95, -16.31, 114, 7),
            (validation, "gpu", "full", [1222, 540], [8, 8], -14.17, -29.47, 175, 17),
        ]:
            result = paired.compare(cases, route, control)
            self.assertEqual(result["wrong"], wrong)
            self.assertEqual(result["terminal"], ends)
            self.assertEqual((result["wins"], result["losses"]), (wins, losses))
            self.assertAlmostEqual(result["image"], image, places=2)
            self.assertAlmostEqual(result["motion"], motion, places=2)

    def test_reject_incomplete_and_unmatched_runs(self):
        for path, bad in [
            (("cases", 0, "share"), 0),
            (("validation", 0, "tracked"), 0),
            (("cases", 0, "results", "npu_reference", 0), [7]),
            (("validation", 1, "results", "gpu", 0), [9, 9]),
            (("validation", 1, "results", "gpu", 2), float("nan")),
            (("retake", "observed"), "0" * 64),
            (("binaries", "knots"), "1" * 64),
            (("cases", 0, "results", "gpu", -1), "2" * 64),
            (("cases", 0, "index"), -1),
            (("validation", 0, "locked"), 0),
        ]:
            with self.subTest(path=path):
                changed = cursor = copy.deepcopy(self.records)
                for k in path[:-1]:
                    cursor = cursor[k]
                cursor[path[-1]] = bad
                with self.assertRaises(ValueError):
                    paired.check(changed, *self.references)
        for group in ("cases", "validation"):
            changed = copy.deepcopy(self.records)
            changed[group].pop()
            with self.assertRaises(ValueError):
                paired.check(changed, *self.references)


class HitchTest(unittest.TestCase):
    def test_secondary_replays_keep_the_ledger_and_reach_the_last_picture(self):
        for i, event, n in itertools.product(range(24), bench.SECONDARY, (36, 48)):
            rows = bench.secondary(event, i, n)
            self.assertEqual(rows[:15], list(range(15)))
            self.assertEqual(rows[-1], n - 1)
            self.assertEqual(rows, sorted(rows))
            self.assertEqual(len(rows), n)
            delays = {j - p for j, p in enumerate(rows)}
            self.assertTrue({0, 1} <= delays <= {0, 1, 2, 3})
            if event == "delayed":
                self.assertEqual(n - len(set(rows)), 2)
        for args in [("hold", 0, 36), ("delayed", -1, 36), ("irregular", 0, 37)]:
            with self.assertRaises(ValueError):
                bench.secondary(*args)

    def test_secondary_row_numbers_and_motion_mask(self):
        n = 36
        rows = bench.secondary("irregular", 0, n)
        self.assertEqual(rows[18:24], [17, 18, 18, 18, 20, 21])
        labels = [f"{i} {i % 4}" for i in range(n)]
        trace = [
            f"{s} 0 {max(0, i - 6)} 10" + (" 0 0 0" if i >= 7 else "")
            for i, s in enumerate(labels)
        ]
        wrong = bench.wrong_votes("\n".join(trace), labels, rows, count=n)
        self.assertEqual(wrong, list(range(18, 32)))
        frames = [
            None if rows[i] > rows[i - 1] + 1 else 1.0 for i in range(bench.FIRST, n)
        ]
        pixels = 1280 * 720
        report = {
            "frames": frames,
            "all": {"share": len(frames) * pixels, "tracked": pixels},
        }
        bench.scores(report, rows, pixels=pixels)
        with self.assertRaises(ValueError):
            bench.scores(report, rows)
        with self.assertRaises(ValueError):
            bench.wrong_votes("\n".join(trace), labels, rows)

    def test_variable_schedules_cover_every_shift_and_repeat(self):
        for i in range(24):
            for event in bench.EVENTS:
                with self.subTest(scene=i, event=event):
                    rows = bench.timeline(event, i)
                    self.assertEqual(rows[:15], list(range(15)))
                    self.assertEqual(rows[-1], 47)
                    self.assertEqual(rows, sorted(rows))
                    steps = [b - a for a, b in itertools.pairwise(rows)]
                    repeats, jumps = {
                        "normal": (0, 0),
                        "skip": (0, 1),
                        "hold": (1, 1),
                        "catch": (1, 1),
                        "queue": (2, 2),
                        "burst": (4, 2),
                        "variable": (4, 4),
                    }[event]
                    self.assertEqual(steps.count(0), repeats)
                    self.assertEqual(sum(x > 1 for x in steps), jumps)
                    self.assertEqual(
                        len(rows), 48 - ((1 + i % 2) if event == "skip" else 0)
                    )
        for event, i in [("unknown", 0), ("normal", -1)]:
            with self.assertRaises(ValueError):
                bench.timeline(event, i)

    def test_moves_entire_packets_and_rejects_truncation(self):
        with tempfile.TemporaryDirectory() as td:
            src, dst = Path(td) / "original", Path(td) / "altered"
            src.write_bytes(b"".join(bytes((i, i + 48)) for i in range(48)))
            data = bytes((0, 48, 0, 48, 3, 51))
            self.assertEqual(
                bench.reorder(src, dst, [0, 0, 3], 2), hashlib.sha256(data).hexdigest()
            )
            self.assertEqual(dst.read_bytes(), data)
            src.write_bytes(src.read_bytes()[:-1])
            with self.assertRaises(ValueError):
                bench.reorder(src, dst, [0, 1], 2)

    def test_corrects_an_advancing_ledger_with_both_rotation_sources(self):
        rows = bench.timeline("queue", 0)
        # Real ledger IDs can be nonzero, even with missing labels.
        ids = [10 + i + int(i > 14) for i in range(48)]
        labels = [f"{j} {j % 4} 0.25 0.25" for j in ids]
        trace = []
        for i, src in enumerate(rows):
            rotation = (ids[src] - ids[i]) % 4
            shader = (rotation - 1 + int(i == 19)) % 4
            trace.append(
                f"{ids[i]} {ids[i] % 4} 0 {max(0, i - 6)} 10"
                + (f" 1 {shader} 0" if i >= 7 else "")
            )
        self.assertEqual(bench.wrong_votes("\n".join(trace), labels, rows), [19])
        for pos, bad in [(0, trace[1]), (7, "17 1 0 0 10"), (8, "18 2 0 0 10")]:
            variant = trace.copy()
            variant[pos] = bad
            with self.assertRaises(ValueError):
                bench.wrong_votes("\n".join(variant), labels, rows)

    def test_omit_motion_only_at_untracked_jumps(self):
        rows = bench.timeline("burst", 0)
        report = {
            "all": {"share": 34 * bench.PIXELS, "tracked": 32 * bench.PIXELS},
            "frames": [1.0] * 34,
        }
        # The first three repeats are measurable. Returning to the ledger
        # at rows 18 and 25 jumps over missing motion fields.
        report["frames"][4] = report["frames"][11] = None
        self.assertIs(bench.scores(report, rows), report["all"])
        for i in (1, 4, 11):
            wrong = report["frames"].copy()
            wrong[i] = 2.0 if wrong[i] is None else None
            with self.assertRaises(ValueError):
                bench.scores(dict(report, frames=wrong), rows)
        report["all"]["tracked"] = 0
        with self.assertRaises(ValueError):
            bench.scores(report, rows)


if __name__ == "__main__":
    unittest.main()
