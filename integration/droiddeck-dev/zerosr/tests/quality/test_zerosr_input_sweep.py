"""Keep the independent inputs registered and the four networks separate."""

import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
with patch.object(sys, "path", [str(ROOT / "spatial"), *sys.path]):
    import paired

    try:
        import numpy as np
    except ImportError:
        np = None
    else:
        import input_sweep as sweep


@unittest.skipIf(np is None, "needs NumPy")
class SamplingTest(unittest.TestCase):
    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV")
    def test_translucent_overlay_does_not_stop_the_world_behind_it(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(sweep, "OUTPUT", (8, 4)):
            folder = Path(tmp)
            world = np.zeros((2, 4, 8, 4), "u1")
            world[:, :, 3, :3] = 200
            world.tofile(folder / "native.rgba")
            screen = np.zeros_like(world)
            screen[:, :, 4] = [100, 0, 0, 128]
            screen.tofile(folder / "screen.rgba")
            case = SimpleNamespace(frames=2, w=8, h=4, index=2)
            sweep.filtered(folder, case, "native", [(0, 0, 0, 0), (1, 1, 1, 0)])
            images = np.fromfile(folder / "in.rgba", "u1").reshape(world.shape)
            np.testing.assert_array_equal(images[0, 2, 4], [100, 0, 0, 255])
            np.testing.assert_array_equal(images[1, 2, 4], [200, 100, 100, 255])
            np.testing.assert_array_equal(images[1, 2, 5], [0, 0, 0, 255])

    def test_pixel_centres_and_anisotropic_scale(self):
        x, y = sweep.coordinates(640, 360)
        self.assertEqual(x.shape, (360, 640))
        self.assertEqual((x[0, 0], x[-1, -1]), (0.5, 1278.5))
        self.assertEqual((y[0, 0], y[-1, -1]), (0.5, 718.5))
        x, y = sweep.coordinates(1280, 517)
        np.testing.assert_array_equal(x[0], np.arange(1280))
        self.assertAlmostEqual(y[0, 0], 360 / 517 - 0.5, places=6)

    def test_partial_rerun_uses_correct_chain_and_sharpness(self):
        q = sweep.qualify
        seen = []
        args = SimpleNamespace(
            chain="proposed",
            previous="original",
            reference=None,
            gpu=0,
            npu=0,
            grid_full=True,
            curves=True,
        )
        frames = 20
        labels = "".join(f"{i} 0 0 0\n" for i in range(frames))

        def run(cmd, here):
            seen.append((cmd[0], cmd[-2:]))
            cmd[3].write_bytes(bytes(frames * 4 * 4 * 4))
            return SimpleNamespace(
                stdout=labels,
                stderr=f"Grid dispatches or matched responses: {frames}\n",
            )

        with tempfile.TemporaryDirectory() as temp, patch.object(q, "run", run):
            folder = Path(temp)
            (folder / "in.rgba").write_bytes(bytes(frames * 2 * 2 * 4))
            (folder / "labels.txt").write_text(labels)
            common = (args, folder, 2, 2, 4, 4, frames, lambda _: len(seen))
            results = q.replay(
                *common, full_chain="released", select={"gpu0", "previous20", "full"}
            )
            self.assertEqual(set(results), {"gpu0", "previous20", "full"})
            self.assertCountEqual(
                seen,
                [
                    ("proposed", ["grid=any", "sharp=0.00"]),
                    ("original", ["grid=any", "sharp=0.20"]),
                    ("released", ["grid=full", "sharp=0.20"]),
                ],
            )
            for unknown in [set(), {"missing"}, {"npu"}]:
                with self.assertRaises(ValueError):
                    q.replay(*common, select=unknown)
            with self.assertRaisesRegex(ValueError, "unexpected temporal lock"):
                q.replay(*common, select={"gpu"}, expected_locks=1)


class SweepEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.table = json.loads(
            (ROOT / "measurements/evidence/temporal/sources-26.json").read_bytes()
        )
        cls.groups = list(paired.cases(cls.table, True))

    def test_identical_targets_for_all_source_types(self):
        self.assertEqual((self.table["output"], self.table["first"]), ("1280x720", 14))
        self.assertEqual(len(self.groups), 96)
        paired.hashes(self.table["binaries"].values())
        shared = {}
        for row in self.table["cases"]:
            i = (row["seed"] - 129011) // 293
            if np is not None:
                c = sweep.case(i)
                for key in ("scene", "seed", "size", "fps", "frames"):
                    self.assertEqual(row[key], getattr(c, key))
            identity = (
                row["reference"],
                [row["tests"][m]["labels"] for m in ("raw", "rgss")],
            )
            self.assertEqual(shared.setdefault(i, identity), identity)
            for mode, record in row["tests"].items():
                names = {"full", "gpu", "npu_reference", "previous"}
                if mode == "raw":
                    names.add("fsr")
                self.assertEqual(set(record["results"]), names)
                self.assertEqual(set(record["video"]), names)
                paired.hashes([record["knots"]])
                for v in record["video"].values():
                    self.assertEqual(len(v), 5)
                    self.assertTrue(all(0 <= x <= 100 for x in v))
        self.assertEqual(set(shared), set(range(24)))

    def test_image_comparisons_and_blurred_motion(self):
        for route in ("gpu", "npu"):
            rows = []
            for mode in ("raw", "rgss"):
                for control in (
                    "lab",
                    "previous",
                    "fsr" if mode == "raw" else "single",
                ):
                    scores = list(
                        paired.pairs(self.groups, route, control, mode, host=True)
                    )
                    self.assertEqual(len(scores), 96)
                    if control == "lab":
                        rows.extend(scores)
            self.assertEqual(
                sum(d[0] < 0 for _, d in rows), 191 if route == "gpu" else 192
            )
            for kind in ("direct", "coverage", "soft", "native"):
                changes = [d for k, d in rows if k[0] == kind]
                self.assertEqual(len(changes), 48)
                if kind == "direct":
                    self.assertEqual(
                        sum(d[1] < 0 for d in changes), 45 if route == "gpu" else 48
                    )
        with self.assertRaises(ValueError):
            paired.names("gpu", "previous", False)

    def test_video_follows_the_same_pairs(self):
        scores = list(
            paired.pairs(self.groups, "gpu", "single", "rgss", host=True, video=True)
        )
        (_, diff) = scores[0]
        row = self.table["cases"][0]
        a, b = (row["tests"][k]["video"]["gpu"] for k in ("rgss", "raw"))
        self.assertEqual(diff[3:], tuple(x - y for x, y in zip(a, b, strict=True)))
        self.assertGreater(sum(r[3] for k, r in scores if k[0] == "direct"), 0)

        bad = json.loads(json.dumps(row))
        del bad["tests"]["rgss"]["video"]["full"]
        with self.assertRaisesRegex(ValueError, "Unpaired video scores"):
            list(paired.cases(dict(self.table, cases=[bad]), True))


if __name__ == "__main__":
    unittest.main()
