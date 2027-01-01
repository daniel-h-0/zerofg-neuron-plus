"""Test Merlin source isolation, camera schedules and the boundaries of first-arrival inference."""

import copy
import hashlib
import sys
import tempfile
import unittest
from collections import Counter
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import merlin_display as display
        import merlin_pairs as pairs
        import merlin_probe as probe
        import merlin_starts as starts
        import recurrent_merlin as trial


@unittest.skipIf(np is None, "requires NumPy")
class Merlin(unittest.TestCase):
    def test_only_the_intended_stages_change(self):
        base = trial.kestrel.profile()
        clock = {"tally", "phase"}
        display_stages = {"any", "show_any"}
        for name, expected in (
            ("merlin", clock | display_stages),
            ("clock", clock),
            ("display", display_stages),
        ):
            record = trial.profile(name)
            trial.sources(record, name)
            self.assertEqual(record["shaders"].keys(), base["shaders"].keys())
            self.assertEqual(
                {s for s, v in record["shaders"].items() if v != base["shaders"][s]},
                expected,
            )
            for stage in expected:
                self.assertEqual(
                    record["shaders"][stage], trial.profile()["shaders"][stage]
                )
            changed = copy.deepcopy(record)
            changed["source"]["jsr_acc.frag"] = "0" * 64
            with self.assertRaises(ValueError):
                trial.sources(changed, name)
        with self.assertRaises(ValueError):
            trial.compose("unknown")

    def test_coefficients(self):
        w = display.weights()
        self.assertEqual(display.projection(w).count("dot(vec4("), 8 * (5 + 6 + 1))
        for key, mutation in (
            ("left", float("nan")),
            ("right", True),
            ("right", float("inf")),
        ):
            data = copy.deepcopy(w)
            data[key][1][-1] = mutation
            with self.assertRaises(ValueError):
                display.projection(data)
        for key in ("left", "right"):
            data = copy.deepcopy(w)
            data[key][-1].pop()
            with self.assertRaises(ValueError):
                display.projection(data)
        with self.assertRaises(ValueError):
            display.compose({trial.kestrel.core.FRAG: display.END + display.START}, w)

    def test_capture_schedule(self):
        self.assertEqual(probe.COUNT, 88)
        for i in range(probe.COUNT):
            (sheet, step, _, route), size = probe.sample(i)
            self.assertLess(sheet, 5)
            self.assertIn(route, ("gpu", "worker"))
            self.assertLessEqual(abs(size[0] / size[1] - 16 / 9), 0.01)
            xy = probe.positions(step)
            self.assertTrue(np.all(xy[:20] == 0))
            np.testing.assert_array_equal(xy[-1], np.multiply(step, 12))
            if i >= probe.REFERENCE:
                a, sz = probe.sample(i ^ 1)
                self.assertEqual(sz, size)
                np.testing.assert_array_equal(a[1], np.negative(step))
        for bad in ((0.1, 0), (1,), [np.nan, 0]):
            with self.assertRaises(ValueError):
                probe.positions(bad)
        with self.assertRaises(ValueError):
            probe.sample(-1)

    def test_full_pairs(self):
        first = Counter()
        for i in range(pairs.CASES):
            size, velocity, covered, onset, start = pairs.parameters(i)
            first[onset % 4] += 1
            self.assertEqual(
                pairs.parameters(i ^ 1),
                (size, [-v for v in velocity], covered, onset, start),
            )
            a, b = (pairs.schedule(i, e) for e in pairs.EVENTS)
            self.assertEqual(a[3][start] - b[3][start], 3)
            np.testing.assert_array_equal(a[-2], b[-2])
            np.testing.assert_array_equal(a[-1][:start], b[-1][:start])
            self.assertFalse(np.array_equal(a[-1][start], b[-1][start]))
            self.assertLess(start, 31)
            ids = pairs.order(i)
            self.assertEqual(len(set(ids)), 192)
            np.testing.assert_array_equal(ids, pairs.order(i ^ 1))
        self.assertEqual(first, dict.fromkeys(range(4), 12))

    def test_the_first_moving_picture_can_be_ambiguous(self):
        offsets = np.asarray(starts.skip.pan.OFFSETS)

        def coordinates(index, kind):
            _, (_, clock, start, xy) = starts.schedule(index, kind)
            return start, xy + 1.5 * offsets[np.asarray(clock) % 4]

        for i in range(starts.SCENES):
            t, x = coordinates(i, "moving-start")
            _, y = coordinates(i, "moving-twin")
            np.testing.assert_array_equal(x[: t + 1], y[: t + 1])
            self.assertFalse(np.array_equal(x[t + 1], y[t + 1]))
            t, x = coordinates(i, "triple")
            _, y = coordinates(i, "second-triple")
            np.testing.assert_array_equal(x[: t + 3], y[: t + 3])
            self.assertFalse(np.array_equal(x[t + 3], y[t + 3]))

    def test_prefix_hashes(self):
        with tempfile.TemporaryDirectory() as folder:
            f = Path(folder) / "frames"
            data = bytes(range(128))
            f.write_bytes(data)
            self.assertEqual(
                starts.skip.prefixes(f, (1, 1), [0, 6, 31]),
                [hashlib.sha256(data[:n]).hexdigest() for n in (4, 28, 128)],
            )
            for bad in ([0, 0], [1, 0], [-1], [32], [], [True]):
                with self.assertRaises(ValueError):
                    starts.skip.prefixes(f, (1, 1), bad)
            f.write_bytes(data[:-1])
            with self.assertRaises(ValueError):
                starts.skip.prefixes(f, (1, 1), [0])
