"""Check Kestrel's follow-up training passes and projection inputs."""

import copy
import importlib.util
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
        import kestrel_angle as angle
        import kestrel_display as display


@unittest.skipIf(np is None, "requires NumPy")
class KestrelExtensions(unittest.TestCase):
    def test_probe(self):
        data = angle.profile()
        files = angle.sources()
        self.assertEqual(angle.core.v.r.pins(files), data["base"])
        self.assertEqual(
            set(data["shaders"]), {"quad", "any", "show_any", "phase", "tally"}
        )
        self.assertEqual(data["order"], angle.probe.profile()["order"])
        self.assertEqual(data["order"], angle.scale_profile()["order"])
        self.assertNotIn("aperture", files[angle.core.FRAG])
        self.assertNotIn("cautious", files[angle.core.QUAD])
        self.assertIn("response", files[angle.core.FRAG])
        for plan, n in ((angle.plan, 24), (angle.scale_plan, 16)):
            for i in (-1, n, True, 0.0):
                with self.assertRaises(ValueError):
                    plan(i)
            wide = plan is angle.scale_plan
            sequence = [plan(i) for i in range(n)]
            routes = [x[3] for x in sequence]
            self.assertEqual(routes.count("worker"), 10 if wide else 12)
            self.assertEqual(routes.count("gpu"), 6 if wide else 12)
            for g in range(4):
                batch = sequence[g * n // 4 : (g + 1) * n // 4]
                indices = [0, 1, 2, 3]
                if not wide:
                    indices += [4, 5] if g < 2 else [6, 7]
                self.assertEqual([item[0] for item in batch], indices)
                self.assertEqual({item[2] for item in batch}, {g >= 2})
                dx, dy = (1.25, -0.5) if wide else (1.0, -0.75)
                if g % 2:
                    dx, dy = -dx, -dy
                self.assertEqual({item[1] for item in batch}, {(dx, dy)})
        self.assertEqual(
            [angle.resolution(i)[1] for i in range(24)],
            [720, 720, 702, 738, 720, 720] * 4,
        )
        rows = data["records"] + angle.scale_profile()["records"]
        self.assertEqual(len({r["digest"] for r in rows}), 40)
        self.assertEqual(len({r["inputs"]["input"] for r in rows}), 40)
        self.assertEqual({r["phase"] for r in rows}, {"0" * 25})

    def test_three_scales(self):
        rec = angle.band_profile()
        self.assertEqual(len(rec["records"]), 32)
        self.assertEqual(angle.selection(False, True), rec)
        self.assertEqual(angle.selection(True, False), angle.scale_profile())
        common = angle.profile()
        self.assertEqual(angle.selection(False, False), common)
        for f in (angle.selection, lambda a, b: angle.sample(0, wide=a, near=b)):
            with self.assertRaises(ValueError):
                f(True, True)
        for i in (-1, 32, 0.0, True):
            with self.assertRaises(ValueError):
                angle.sample(i, near=True)
        for i, row in enumerate(rec["records"]):
            case, size = angle.sample(i, near=True)
            self.assertEqual(size, (1280, 720) if i < 16 else (1248, 702))
            self.assertEqual(angle.sample(i % 16, wide=True), (case, (1312, 738)))
            self.assertEqual(case, angle.scale_plan(i % 16))
            self.assertEqual("replies" in row["inputs"], case[3] == "worker")
            self.assertEqual(row["phase"], "0" * 25)
        meta = {
            "tiles": None,
            "worker": common["worker"],
            "probe": common["probe"],
            "records": rec["records"],
        }
        with patch.object(angle.probe, "order_digest", return_value=common["order"]):
            self.assertTrue(all(angle.validate(meta, near=True).values()))
            with self.assertRaises(ValueError):
                angle.validate(meta, wide=True)
            with self.assertRaises(ValueError):
                angle.validate(meta)
            with self.assertRaises(ValueError):
                angle.validate(dict(meta, records=meta["records"][::-1]), near=True)
        self.assertNotEqual(rec["weights"], angle.scale_profile()["weights"])
        self.assertEqual(
            display.scale_projection(rec["weights"]).count("dot("), 4 * (5 + 6 + 1)
        )

    def test_density_features(self):
        record = angle.band_profile()
        weights = record["weights"]
        self.assertEqual(record["format"], "kestrel-band-v2")
        self.assertEqual([len(r) for r in weights["right"]], [26] * 4)
        self.assertEqual(display.scale_projection(weights).count(",density)"), 4)
        for invalid in (
            weights["right"][0][:24],
            weights["right"][0][:25],
            [0.0] * 25 + [float("nan")],
        ):
            clone = copy.deepcopy(weights)
            clone["right"][0] = invalid
            with self.assertRaises(ValueError):
                display.scale_projection(clone)

    def test_checked_replay(self):
        # A local rebuild need not have the same executable hash, but
        # the captured samples, replies and rendered pixels must match.
        for wide, rec in ((False, angle.profile()), (True, angle.scale_profile())):
            common = angle.profile()
            row = {
                "probe": common["probe"],
                "worker": common["worker"],
                "tiles": None,
                "records": rec["records"],
            }
            with patch.object(
                angle.probe, "order_digest", return_value=common["order"]
            ):
                self.assertTrue(all(angle.validate(row, wide=wide).values()))
                self.assertFalse(
                    angle.validate(dict(row, worker="0" * 64), wide=wide)["worker"]
                )
                for bad in (
                    dict(row, records=row["records"][1:]),
                    dict(row, probe="Z" * 64),
                    dict(row, worker=""),
                ):
                    with self.assertRaises(ValueError):
                        angle.validate(bad, wide=wide)
                with self.assertRaises(ValueError):
                    angle.validate(row, wide=not wide)
            with (
                patch.object(angle.probe, "order_digest", return_value="0" * 64),
                self.assertRaises(ValueError),
            ):
                angle.validate(row, wide=wide)

    def test_projection_dimensions(self):
        base = angle.probe.profile()["fit"]
        diag = angle.profile()["weights"]
        wide = angle.scale_profile()["weights"]
        self.assertEqual(np.shape(diag), (6, 8))
        self.assertEqual(np.shape(wide["left"]), (4, 20))
        self.assertEqual(np.shape(wide["right"]), (4, 24))
        self.assertEqual(display.projection(base, diag).count("dot("), 6 * (6 + 7))
        self.assertEqual(display.scale_projection(wide).count("dot("), 4 * (5 + 6))
        for invalid in [None, float("nan")]:
            clone = copy.deepcopy(diag)
            if invalid is None:
                clone[0].pop()
            else:
                clone[0][0] = invalid
            with self.assertRaises(ValueError):
                display.projection(base, clone)
            for side in ("left", "right"):
                clone = copy.deepcopy(wide)
                if invalid is None:
                    clone[side].pop()
                else:
                    clone[side][0][0] = invalid
                with self.assertRaises(ValueError):
                    display.scale_projection(clone)

    @unittest.skipUnless(importlib.util.find_spec("torch"), "requires PyTorch")
    def test_fit_on_cpu(self):
        with patch.object(sys, "path", [str(HERE), *sys.path]):
            import torch

            import kestrel_angle_fit as diagonal
            import kestrel_band_fit as band
            import kestrel_scale_fit as scale
        # Exercise both the float and rounded residuals on four small
        # independent groups. Keep this separate from training or scoring.
        with torch.random.fork_rng(devices=[]):
            torch.manual_seed(4)
            x = torch.randn(4, 2, 12, 5, 5, 49)
            with patch.object(diagonal, "STEPS", 2), patch.object(scale, "STEPS", 2):
                d = diagonal.fit(x)
                w = scale.fit(x)
            with patch.object(band, "STEPS", 2):
                u = band.fit(x.repeat(3, 1, 1, 1, 1, 1))
                for y in (x, x[..., 1:].repeat(3, 1, 1, 1, 1, 1)):
                    with self.assertRaises(ValueError):
                        band.fit(y)
        display.scale_projection(u)
        display.projection(angle.probe.profile()["fit"], d)
        display.scale_projection(w)


if __name__ == "__main__":
    unittest.main()
