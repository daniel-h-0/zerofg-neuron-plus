"""Keep clock labels out of the input to the phase estimator."""

import copy
import hashlib
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import kestrel_arrivals as test


def token(array):
    return hashlib.sha256(np.asarray(array, dtype="<f8").tobytes()).hexdigest()


def fixture(index, *, cold=False):
    events = test.EARLY if cold else test.EVENTS
    plan = test.startup if cold else test.schedule
    rows = {}
    for event in events:
        _, _, t, offset, xy, projection = plan(index, event)
        phase = "0" * 25
        rows[event] = {
            "index": index,
            "event": event,
            "offset": offset,
            "truth": token(xy),
            "signatures": [
                token(x) for x in (projection[:t], projection[t], projection[t + 1])
            ],
            "inputs": {
                "input": token(projection),
                "labels": "c" * 64,
                "replies": token(projection),
            },
            "results": {
                "probe": {
                    "phase": phase,
                    "picture": token(projection),
                    "ms": [1.0] * (32 - t),
                    "wrong": test.skip.wrong(phase, offset),
                }
            },
        }
    return rows


@unittest.skipIf(np is None, "requires NumPy")
class KestrelArrivals(unittest.TestCase):
    def test_aliases_and_schedules(self):
        collisions = []
        phases = set()
        for i in (*test.motion.DEVELOPMENT, *test.motion.CHALLENGE):
            if test.verify(fixture(i), i, ("probe",)):
                collisions.append(i)
            for event, gap, extra in zip(
                test.EVENTS, (2, 0, 3, 0, 0), (2, 2, 3, 3, 2.5), strict=True
            ):
                size, _, t, clock, xy, shift = test.schedule(i, event)
                phases.add(t % 4)
                self.assertTrue(21 <= t <= 30)
                self.assertEqual(clock, [j + gap * (j >= t) for j in range(32)])
                _, step, _ = test.motion.plan(i)
                np.testing.assert_array_equal(
                    xy[t] - xy[t - 1], np.array(step) * (1 + extra)
                )
                np.testing.assert_array_equal(xy[:t], shift[:t])
                observed = (
                    shift[t] - shift[t - 1]
                ) * size / test.pan.OUTPUT + np.subtract(
                    test.pan.OFFSETS[t % 4], test.pan.OFFSETS[(t - 1) % 4]
                )
                expected = np.array(step) * (
                    1 + extra
                ) * size / test.pan.OUTPUT + np.subtract(
                    test.pan.OFFSETS[clock[t] % 4], test.pan.OFFSETS[(t - 1) % 4]
                )
                np.testing.assert_allclose(observed, expected, atol=1.0e-12)
        self.assertEqual(phases, set(range(4)))
        self.assertEqual(collisions, [1, 3])
        with self.assertRaises(ValueError):
            test.schedule(1, "rush")

    def test_startup_without_static_prefix(self):
        phases = set()
        for i, (sheet, height, vx, vy, x, y, t) in enumerate(test.COLD):
            self.assertLess(sheet, test.pan.SHEETS)
            self.assertIn(t, range(10, 14))
            phases.add(t % 4)
            self.assertFalse(
                test.verify(fixture(i, cold=True), i, ("probe",), cold=True)
            )
            step = np.array([vx, vy]) / 8
            for event, count in zip(
                test.EARLY, (0, 1, 1, 2, 2, 3, 3, 2.5), strict=True
            ):
                size, covered, start, clock, xy, observed = test.startup(i, event)
                self.assertEqual(size, [height * 16 // 9, height])
                self.assertFalse(covered)
                self.assertEqual(start, t)
                np.testing.assert_array_equal(xy[0], np.array([x, y]) - 24 * step)
                np.testing.assert_array_equal(xy[t - 1] - xy[t - 2], step)
                np.testing.assert_array_equal(xy[t] - xy[t - 1], (1 + count) * step)
                self.assertTrue(
                    (np.abs(xy).max(0) <= [test.pan.LEFT, test.pan.TOP]).all()
                )
                loss = 0 if event.endswith("-speed") else count
                self.assertEqual(
                    clock, [j + loss * (j >= t) for j in range(test.pan.FRAMES)]
                )
                offsets = np.asarray(test.pan.OFFSETS)
                expected = offsets[np.array(clock) % 4]
                actual = (
                    offsets[np.arange(test.pan.FRAMES) % 4]
                    + (observed - xy) * size / test.pan.OUTPUT
                )
                np.testing.assert_allclose(expected, actual, atol=1e-12)
            rows = fixture(i, cold=True)
            rows["ordinary"]["inputs"]["labels"] = "1" * 64
            with self.assertRaises(ValueError):
                test.verify(rows, i, ("probe",), cold=True)
        self.assertEqual(phases, set(range(4)))
        for i, event in (
            (-1, "one"),
            (True, "one"),
            (0, "mid"),
            (len(test.COLD), "triple"),
        ):
            with self.assertRaises(ValueError):
                test.startup(i, event)

    def test_first_distinct_input(self):
        a, b = fixture(1), fixture(0)
        self.assertEqual(test.conflicts(a, "triple"), [["double-speed"], []])
        self.assertEqual(test.conflicts(a, "double-speed"), [["triple"], []])
        self.assertEqual(test.conflicts(b, "triple"), [[], []])
        # Keep the unavoidable literal miss. At the next frame the two
        # projections are distinct and the triple can be recovered.
        t = test.schedule(1, "triple")[2]
        result = a["triple"]["results"]["probe"]
        result["phase"] = "0" * (t - 6) + "3" * (31 - t)
        result["wrong"] = [t]
        self.assertTrue(test.verify(a, 1, ("probe",)))
        self.assertEqual(
            test.recognition([a, b], "triple", "probe"),
            {
                "count": 2,
                "at_onset": 0,
                "shared": 1,
                "undetermined": 0,
                "right_after_split": 1,
                "at_first_distinct": 1,
                "clean_from_distinct": 1,
            },
        )
        # If both signatures agree there is no distinct observation
        # in the two-frame record. Do not credit a lucky vote.
        a["double-speed"]["signatures"][2] = a["triple"]["signatures"][2]
        check = test.recognition([a], "triple", "probe")
        self.assertEqual((check["undetermined"], check["at_first_distinct"]), (1, 0))
        with self.assertRaises(ValueError):
            test.verify(a, 1, ("probe",))

    def test_identity_is_cumulative_and_clock_relative(self):
        rows = fixture(2, cold=True)
        change = rows["mid-speed"]
        change["signatures"] = rows["one"]["signatures"].copy()
        self.assertEqual(test.conflicts(rows, "one"), [["mid-speed"], ["mid-speed"]])
        # Speeds with different trajectories and the same correct
        # clock are never opposing labels.
        change["signatures"] = rows["triple-speed"]["signatures"].copy()
        self.assertEqual(test.conflicts(rows, "triple-speed"), [[], []])
        change["signatures"][2] = rows["one"]["signatures"][2]
        self.assertEqual(test.conflicts(rows, "one"), [[], []])
        for field in ("signatures", "labels", "start"):
            altered = copy.deepcopy(rows)
            row = altered["triple"]
            if field == "signatures":
                row["signatures"][0] = "f" * 64
            elif field == "labels":
                row["inputs"]["labels"] = "1" * 64
            else:
                row["results"]["probe"]["ms"].pop()
            with self.subTest(field=field), self.assertRaises(ValueError):
                test.conflicts(altered, "double")

    def test_same_picture_cannot_produce_different_votes(self):
        ref = fixture(3)
        self.assertEqual(
            ref["double-speed"]["signatures"][:2], ref["triple"]["signatures"][:2]
        )
        self.assertNotEqual(
            ref["double-speed"]["signatures"][2], ref["triple"]["signatures"][2]
        )
        for field in ("phase", "labels", "truth", "offset", "signatures", "wrong"):
            rows = copy.deepcopy(ref)
            row = rows["triple"]
            result = row["results"]["probe"]
            if field == "phase":
                result["phase"] = "0" * 23 + "33"
                result["wrong"] = []
            elif field == "labels":
                row["inputs"]["labels"] = "a" * 64
            elif field == "truth":
                row["truth"] = rows["double"]["truth"]
            elif field == "offset":
                row["offset"][31] -= 1
            elif field == "signatures":
                row["signatures"][1] = "a" * 64
            else:
                result["wrong"] = []
            with self.subTest(field=field), self.assertRaises(ValueError):
                test.verify(rows, 3, ("probe",))
