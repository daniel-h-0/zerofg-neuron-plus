"""Zero spatial correction through the same two R7 filters as each network."""

import copy
import hashlib
import io
import json
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FOLDER = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import tracking_controls as controls
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class CorrectionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((FOLDER / "tracking-controls-27.json").read_bytes())
        cls.cases, cls.panels, cls.stats, _ = controls.references(
            FOLDER, cls.data["detail"]
        )

    def test_neutral_is_four_zero_codes_per_pixel(self):
        f = io.BytesIO()
        actual = controls.controls.neutral(3, 5, 7, f)
        self.assertEqual(f.getvalue(), bytes([128]) * (3 * 5 * 7 * 4))
        self.assertEqual(actual, hashlib.sha256(f.getvalue()).hexdigest())
        self.assertEqual(actual, controls.controls.neutral(3, 5, 7))

    def test_every_arm_receives_the_same_neutral_reference(self):
        rows = controls.audit(self.data, FOLDER)
        self.assertEqual(len(rows), 24)
        for size in controls.models.SIZES:
            for mode in controls.models.MODES:
                full, old_integer, gpu, npu = controls.roles(mode)
                clips = [r for k, r in rows.items() if k.endswith(size)]
                self.assertEqual(len(clips), 12)
                for role in (gpu, npu):
                    self.assertTrue(all(row[role][0] < 0 for row in clips))
                    self.assertTrue(all(row[role][2] > 0 for row in clips))
                    if mode == "rgss":
                        self.assertTrue(all(row[role][1] > 0 for row in clips))
                if size == "852x480" and mode == "rgss":
                    self.assertEqual(sum(r[full][1] < 0 for r in clips), 8)
                    self.assertAlmostEqual(
                        np.mean([r[gpu][0] for r in clips]), -1.42, places=2
                    )
                    self.assertAlmostEqual(
                        np.mean([r[npu][1] for r in clips]), 2.01, places=2
                    )
                if size == "640x360" and mode == "raw":
                    self.assertEqual(sum(r[old_integer][0] < 0 for r in clips), 6)
                    self.assertEqual(sum(r[gpu][1] < 0 for r in clips), 1)

    def test_reject_modified_trial(self):
        key = next(iter(self.cases))
        case = self.cases[key]
        mode = "rgss"
        current = self.panels[key]["rgss-r7_gpu"]
        original = self.data["clips"][key][mode]
        for field in (
            "padded",
            "input",
            "truth",
            "labels",
            "chain",
            "reply",
            "motion",
            "phase",
            "sharp",
            "sums",
            "error",
            "output",
        ):
            trial = copy.deepcopy(original)
            if field == "sums":
                trial[field][0] *= 1.2
            elif field == "error":
                trial[field][2] = 0
            elif field == "sharp":
                trial[field] = 0
            elif field == "output":
                trial[field] = current["output"]
            else:
                trial[field] = "0" * 64
            with self.subTest(field=field), self.assertRaises(ValueError):
                controls.validate(trial, case, mode, self.stats[key], current)

    def test_incomplete_and_duplicated_trials(self):
        for change in ("lost", "mode", "repeat"):
            data = copy.deepcopy(self.data)
            clips = data["clips"]
            a, b = list(clips)[:2]
            if change == "lost":
                del clips[a]
            elif change == "mode":
                del clips[a]["raw"]
            else:
                clips[b]["raw"]["output"] = clips[a]["rgss"]["output"]
            with self.subTest(change=change), self.assertRaises(ValueError):
                controls.audit(data, FOLDER)


if __name__ == "__main__":
    unittest.main()
