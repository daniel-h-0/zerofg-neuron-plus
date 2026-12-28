"""Check projected slopes, fixed overlays and replay evidence independently of Vulkan."""

import copy
import json
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ZERO = Path(__file__).resolve().parents[2]
DATA = ZERO / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ZERO / "temporal_bench"))
    try:
        import ramp_chart as chart
        import ramp_history as history
        import ramp_scores as scores
        import post_ramps
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class RampTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.baseline = json.loads((DATA / "natural-motion-27.json").read_bytes())
        cls.data = json.loads((DATA / "ramps-27.json").read_bytes())
        cls.lights = json.loads((DATA / "ramp-history-27.json").read_bytes())

    def test_post_display_and_history_share_the_same_coverage(self):
        data = json.loads((DATA / "post-ramps-27.json").read_bytes())
        check = lambda report: post_ramps.audit(report, self.data["runs"])
        self.assertEqual(check(data), dict(runs=18, equal_histories=10, regions=36,
                                           lower_rms=36, lower_temporal_rms=28))
        for field, value in (("post", 0), ("phase", ""), ("history", "a" * 64),
                             ("results", {}), ("output", "invalid")):
            copy_data = copy.deepcopy(data)
            copy_data["runs"]["960x540-hud"]["after"][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                check(copy_data)
        data["runs"].pop("641x361-jitter")
        with self.assertRaisesRegex(ValueError, "incomplete"):
            check(data)

    def test_projection_sign_and_integer_subset(self):
        slopes = chart.directions()
        self.assertEqual(len(set(map(tuple, slopes[16:]))), 96)
        stream = chart.draw((512, 224), "jitter")
        y, x = np.divmod(np.arange(len(slopes)), 16)
        exact = np.ones(len(x), bool)
        for i, (a, b) in enumerate(chart.JITTER):
            rgb, row = next(stream)
            self.assertEqual([float(t) for t in row.split()], [i, i, a, b])
            for u, v in [(0, 0), (1, -1)]:
                ideal = 128 + (u - a) * slopes[:, 0] + (v - b) * slopes[:, 1]
                pixel = rgb[32 * y + 16 + v, 32 * x + 16 + u, 1]
                np.testing.assert_array_equal(pixel, np.rint(ideal))
                exact &= pixel == ideal
        self.assertEqual(int(exact[16:].sum()), 16)
        np.testing.assert_array_equal(exact, chart.exact(slopes))

    def test_overlay_lighting_has_no_camera_offset(self):
        levels = []
        for i, (rgb, _) in enumerate(chart.draw((768, 504), "hud")):
            # Slope (8,8) at the centre of each of the six copies.
            y, x = 4 * 24 + 12, 2 * 24 + 12
            row = rgb[y::168, x::384, 1].astype(float).flatten() - 128
            np.testing.assert_array_equal(row[1:], chart.lighting(i)[1:])
            levels.append(row[0])
        np.testing.assert_array_equal(levels, [4, -2, 2, -4] * 6)

    def test_rounding_ties_and_real_light_changes(self):
        frame = np.zeros((1, 1, 3, 4), "u1")
        frame[0, 0, :, :3] = [90, 90, 90]
        pos = np.arange(3)
        row = chart.measure(frame, pos, np.array([89.5, 90.5, 89.25]))
        self.assertEqual(row[3], 1)
        frames = np.repeat(frame, 8, axis=0)
        change = np.arange(8)[:, None]
        frames[:, :, :, :3] += change[:, None, :, None].astype("u1")
        self.assertEqual(chart.measure(frames, pos, 90 + change), [3, 0, 0, 0, 0])
        frames[-1, 0, 0, :3] += 1
        self.assertAlmostEqual(
            chart.measure(frames, pos, 90 + change)[3], 1 / (7 * 3) ** 0.5
        )

    def test_trace_requires_complete_responses_and_matching_labels(self):
        dispatch = "Grid dispatches or matched responses: 1"
        reply = "Replayed 1 aligned knot frames. Timings exclude inference."
        for labels, errors in [
            ("0 0", dispatch),
            ("0 1", dispatch + "\n" + reply),
            ("0 0", reply),
        ]:
            with self.assertRaises(ValueError):
                chart.check("0 0", labels, errors, "worker", False, 1)

    def test_paired_receipts_and_rounding_floor(self):
        report = scores.audit(self.data, self.baseline)
        self.assertEqual(len(report), 18)
        for key, row in report.items():
            for role in ("gpu", "worker"):
                current = row["current-" + role]
                prior = row["prior-" + role]
                self.assertLess(current, prior)
                if key.endswith("single"):
                    self.assertEqual(current, row["current-zero"])
                else:
                    self.assertLess(current, prior * 0.25)
            if key.endswith("hud"):
                for role in ("current-gpu", "current-worker"):
                    fixed = self.data["runs"][key][role]["results"]["fixed"]
                    self.assertEqual(fixed[3:], [0, 0])

    def test_blinking_points_keep_peak_error_and_history(self):
        delta = history.audit(self.lights, self.data)
        self.assertEqual(set(delta), {"gpu", "worker"})
        for values in delta.values():
            self.assertEqual(values.shape, (24, 3, 4))
            np.testing.assert_array_equal(values, 0)

    def test_reject_changes_to_history_inputs_and_peaks(self):
        first, second = list(self.lights["runs"])[:2]
        another = self.lights["runs"][second]["gpu"]["history"]
        for mutate in (
            lambda r: r.update(labels="1" * 64),
            lambda r: r["gpu"].update(history=another),
            lambda r: r["worker"]["history"].update(current="0" * 64),
            lambda r: r["worker"].pop("history"),
            lambda r: r["gpu"]["prior"]["peaks"][1].__setitem__(2, -1),
            lambda r: r["worker"]["current"]["peaks"][0].__setitem__(3, float("nan")),
        ):
            bad = copy.deepcopy(self.lights)
            mutate(bad["runs"][first])
            with self.assertRaises(ValueError):
                history.audit(bad, self.data)

    def test_reject_unpaired_cases_bad_counts_and_invalid_scores(self):
        for mutate in (
            lambda r: r.pop("prior-zero"),
            lambda r: r["current-gpu"].update(history="b" * 64),
            lambda r: r["prior-worker"].pop("history"),
            lambda r: r["current-gpu"].update(phase="2" * 17),
            lambda r: r["current-worker"]["results"].pop("exact"),
            lambda r: r["current-worker"]["results"]["all"].__setitem__(0, 1),
            lambda r: r["current-gpu"]["results"]["all"].__setitem__(3, 75),
        ):
            bad = copy.deepcopy(self.data)
            mutate(bad["runs"]["960x540-jitter"])
            with self.assertRaises(ValueError):
                scores.audit(bad, self.baseline)
        for row in (
            [6, 0.4, 0.5, 6, 0.1],
            [6, 2.0, 1.0, 3, 0.2],
            [6, 0.4, 1.0, 0, 0],
            [6, 0.4, 0.5, 0, float("nan")],
        ):
            with self.assertRaises(ValueError):
                scores.check_metrics(row, 6, False)
