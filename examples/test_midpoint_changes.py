"""Gross pixel gains, new defects and signed jumps on checked ×2 pairs."""
import hashlib
import unittest
from unittest.mock import patch

import numpy as np

if __package__:
    from . import midpoint_changes as audit
else:
    import midpoint_changes as audit


class Changes(unittest.TestCase):
    def test_redistributing_the_same_error(self):
        ref = np.zeros((1, 4, 3), dtype=np.uint8)
        a, b = ref.copy(), ref.copy()
        a[0, 0, 0] = b[0, 1, 0] = 64
        a[0, 2, 0] = b[0, 2, 1] = 63
        r, _ = audit.measure(a, b, ref)
        self.assertEqual((r["changed"], r["better"], r["worse"]), (3, 1, 1))
        self.assertEqual((r["saved"], r["spent"]), (64, 64))
        self.assertEqual((r["repaired"], r["introduced"]), (1, 1))
        for side in ("before", "after"):
            self.assertEqual(r["absolute_"+side], 127)
            self.assertEqual(r["severe_"+side], 1)
            self.assertEqual(r["squared_"+side], 64**2+63**2)

    def test_axis_and_phase(self):
        # White against black switches sign at 32. A wrap in a 16-bit
        # square would put the entire peak in the wrong population.
        ref = np.zeros((2, 36, 3), dtype=np.uint8)
        ref[:, 32:] = 255
        b = ref.copy()
        b[:, 7:16] = 255
        for a, c in ((ref, b), (ref.transpose(1, 0, 2), b.transpose(1, 0, 2))):
            r, old = audit.measure(255-a, c, a)
            self.assertEqual(r["edge_before"], 2*2040)
            self.assertEqual(r["grid0_before"], 2*2040**2)
            self.assertEqual(r["interior_before"], 0)
            self.assertEqual(r["grid16_after"], 2*1020**2)
            self.assertEqual(r["interior_after"], 2*1020**2)
            self.assertEqual(r["grid0_after"], 0)
            self.assertEqual(r["temporal_before"], "")
            z, _ = audit.measure(a, c, a, old)
            self.assertEqual(z["temporal_before"], 72*1020)
            self.assertEqual(z["temporal_after"], 0)

    def test_reject_unpaired_residual_and_broadcast(self):
        a = np.zeros((2, 3, 3), dtype=np.uint8)
        with self.assertRaises(ValueError):
            audit.measure(a, a[:1], a)
        with self.assertRaises(ValueError):
            audit.measure(a, a, a, (np.zeros((2, 3), np.int16), None))

    def test_replay_reconciles_each_generated_frame(self):
        raw = np.zeros((5, 1, 2, 4), np.uint8)
        raw[3, 0, 1, 0] = 80
        before = np.zeros((2, 1, 1, 2, 4), np.uint8)
        after = before.copy()
        after[1, 0] = raw[3]
        after[0, 0, 0, 0, 3] = 255  # Alpha is outside the comparison.
        zero = dict(abs="0", large="0", sq="0", changed="0")
        sides = [{42: zero, 44: dict(zero, abs="80", large="1", sq="6400")},
                 {42: zero, 44: dict(zero, changed="1")}]

        def run():
            with patch.object(audit.clip_quality, "render", side_effect=(before, after)):
                return list(audit.replay(raw, None, 66, 42, sides))

        results = run()
        self.assertEqual([frame for frame, _ in results], [42, 44])
        self.assertEqual(results[0][1]["changed"], 0)
        self.assertEqual(results[1][1]["repaired"], 1)
        sides[1][44]["changed"] = "0"
        with self.assertRaisesRegex(ValueError, "changes"):
            run()
        sides[1][44]["sq"] = "2"
        with self.assertRaisesRegex(ValueError, "different image score"):
            run()

    def test_source_and_renderer_must_match_trace(self):
        src = np.zeros((5, 2, 3, 4), np.uint8)
        settings = dict(gap=2, height=720, frames=4, renderer="build",
                        input_sha256=hashlib.sha256(src).hexdigest())
        side = [dict(gap=2, phase=1, frame=i) for i in (0, 2)]
        with patch.object(audit.chain, "read", return_value=(settings, (side, side))), \
             patch.object(audit, "digest", return_value="build") as digest, \
             patch.object(audit.clip_quality, "window", return_value=src) as window:
            _, _, scores = audit.checked_window("rgba", "trace", "exe")
            self.assertEqual(list(scores[0]), [0, 2])
            window.assert_called_once_with("rgba", 720, 4, 2)
            src[-1, 0, 0, 0] = 1  # Closing endpoint beyond the four displayed frames.
            with self.assertRaisesRegex(ValueError, "decoded input"):
                audit.checked_window("rgba", "trace", "exe")
            digest.return_value = "another build"
            with self.assertRaisesRegex(ValueError, "renderer"):
                audit.checked_window("rgba", "trace", "exe")
            settings["gap"] = 4
            with self.assertRaisesRegex(ValueError, "gap 2"):
                audit.checked_window("rgba", "trace", "exe")

    def test_compare_rechecks_the_renderer_after_generation(self):
        settings = dict(candidate=66, height=720, input_sha256="clip", renderer="first")
        with patch.object(audit, "checked_window", return_value=(settings, None, ())), \
             patch.object(audit, "replay", return_value=[(2, {"changed": 7})]), \
             patch.object(audit, "digest", side_effect=("first", "second")):
            row, = audit.compare("rgba", "trace", "exe")
            self.assertEqual((row["frame"], row["target"], row["changed"]), (2, 3, 7))
            with self.assertRaisesRegex(ValueError, "renderer"):
                audit.compare("rgba", "trace", "exe")
