"""Projection assistance may disappear while valid phase labels continue."""
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

if np is not None:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] /
                           "temporal_bench"))
    try:
        import projection_changes as q
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class ProjectionTests(unittest.TestCase):
    def test_controller_receives_no_missing_projection_label(self):
        for case in q.CASES:
            if case != "off":
                self.assertEqual(q.ledger("present"), q.ledger(case))
        for row in q.ledger("off").splitlines():
            self.assertEqual(row.split()[2:], ["0", "0"])
        for t in range(q.FRAMES):
            self.assertFalse(q.projected("off", t))
            self.assertFalse(q.projected("absent", t))
            self.assertTrue(q.projected("present", t))
            self.assertTrue(q.projected("late", t))
            self.assertEqual(q.projected("lost", t), t < q.SWITCH)
            self.assertNotEqual(q.projected("restored", t), q.projected("lost", t))
        with self.assertRaises(ValueError):
            q.ledger("unknown")
        with self.assertRaises(ValueError):
            q.projected("lost", q.FRAMES)

    def test_fixed_ui_and_stopped_camera(self):
        size = (384, 216)
        for scene in q.SCENES:
            a = q.picture(scene, size, 0, False)
            b = q.picture(scene, size, 0, True)
            self.assertEqual(a.shape, (216, 384, 4))
            self.assertFalse(np.array_equal(a, b))
            if scene != "chart":
                # This point is inside the unshifted overlay.
                for frame in (a, b):
                    np.testing.assert_array_equal(frame[34, 33], [223, 223, 223, 255])
            with self.assertRaises(ValueError):
                q.picture(scene, q.PANEL, 0, True, truth=True)
        a = q.picture("brake", size, q.SWITCH - 1, False)
        np.testing.assert_array_equal(a, q.picture("brake", size, q.SWITCH, False))
        self.assertFalse(np.array_equal(a, q.picture("pan", size, q.SWITCH, False)))
        np.testing.assert_array_equal(
            q.picture("pan", q.PANEL, q.SWITCH, False, True),
            q.picture("filtered", q.PANEL, q.SWITCH, False, True),
        )

    def test_record_maps_back_to_picture_and_rejects_bad_evidence(self):
        counts = "post_motion_sources=1\n"
        line = "post_evidence 44 0.25 0 0 1 1 0.24 7 0.2 0 0 0 0\n"
        self.assertIn(43, q.evidence(line + counts, lead=1))
        for trace in (
            counts, line, line + line + counts, line + counts * 2,
            line.replace("0.25", "nan") + counts,
            line.replace("1 0.24", "2 0.24") + counts,
            line.replace("0.24 7", "0.24 1") + counts,
            line.replace(" 0 0 0 0", " 0 0 0") + counts,
            line.replace("44", "45") + counts,
            line.replace("44", "0") + counts,
            line + line.replace("44", "34") + "post_motion_sources=2\n",
        ):
            with self.subTest(trace=trace), self.assertRaises(ValueError):
                q.evidence(trace, lead=1)

    def test_measurement_keeps_declined_frames_and_true_max_error(self):
        shape = (q.FRAMES, q.PANEL[1], q.PANEL[0], 4)
        target = np.broadcast_to(np.uint8(255), shape)
        display = target.copy()
        display[q.SWITCH, 0, 0, 0] = 0
        display[q.SWITCH, 0, 1, 2] = 191
        rows = q.measure(display, target, "lost", {q.SWITCH + 1: [0, 0, 0, 0, 1]})
        self.assertEqual([r["t"] for r in rows], list(range(q.WINDOW, q.FRAMES)))
        k = q.SWITCH - q.WINDOW
        self.assertTrue(rows[k - 1]["assisted"])
        self.assertFalse(rows[k]["assisted"])
        self.assertIsNone(rows[k]["fallback"])
        self.assertTrue(rows[k + 1]["fallback"])
        self.assertEqual(rows[k]["severe"], 2)
        self.assertAlmostEqual(rows[k]["mse"], (255**2 + 64**2) / display[0, ..., :3].size)
        with self.assertRaises(ValueError):
            q.measure(display[1:], target, "present", {})
