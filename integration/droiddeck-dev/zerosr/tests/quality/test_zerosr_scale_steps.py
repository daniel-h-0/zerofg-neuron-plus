"""Hold observations constant while the requested render size moves one pixel."""

import importlib.util
import itertools
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

SPATIAL = Path(__file__).resolve().parents[2] / "spatial"
if np is not None:
    with patch.dict(sys.modules), patch.object(sys, "path", [str(SPATIAL), *sys.path]):
        sys.modules.pop("export", None)
        import scale_steps as steps


@unittest.skipIf(np is None, "NumPy required")
class TestScaleSteps(unittest.TestCase):
    def test_published_steps(self):
        folder = SPATIAL.parent / "measurements/evidence/spatial"
        sources = {
            "gpu": "f427f29f0bfc14485c756f4a6635c265b8554251ff6e9425277f811c48975486",
            "npu": "91c14ec534acd6e63c122a3c8690d146bf60efcf5c8a59045fca970610d5567b",
        }
        grid = steps.intervals()
        for arm, sharp in itertools.product(sources, (0, 10, 100)):
            suffix = f"{sharp}-28" if sharp else "27"
            doc = json.loads((folder / f"scale-steps-{arm}-{suffix}.json").read_bytes())
            self.assertEqual(doc["arm"], arm)
            self.assertEqual(doc.get("sharp", 0), sharp)
            self.assertEqual(doc["source"], sources[arm])
            self.assertEqual(
                doc["validation"],
                "b45a0445bb5957b18c83a88fadc036d2726aefb921f684dd203f2ac6b916e05f",
            )
            self.assertEqual(
                doc["chart"],
                "083bbffa46830808b65810ce1b390cc030431a7e9f5153ddceeb76f113fde0e4",
            )
            self.assertEqual(doc["cells"], 20736)
            self.assertEqual(set(doc["steps"]), set(grid))
            for key, line in grid.items():
                row = doc["steps"][key]
                self.assertEqual(row["count"], len(line) - 1)
                i = line.index(tuple(row["pair"][0]))
                self.assertEqual(tuple(row["pair"][1]), line[i + 1])
                self.assertTrue(0 < row["mean"] < row["p95"] <= row["maximum"])
                self.assertTrue(row["maximum"] < row["max_cell"] <= row["max_knot"])
                self.assertGreater(row["mean_strength"], row["maximum"])
                expected = {f"{w}x{h}" for w, h in steps.ANCHORS if (w, h) in line}
                self.assertEqual(set(row["neighbors"]), expected)
                for size, values in row["neighbors"].items():
                    self.assertEqual(len(values), 4)
                    centre = line.index(tuple(map(int, size.split("x"))))
                    for j, value in enumerate(values, centre - 2):
                        self.assertGreater(value, 0)
                        if j == i:
                            self.assertEqual(value, row["maximum"])
                        else:
                            self.assertLess(value, row["maximum"])
            if arm == "npu" and sharp == 10:
                self.assertEqual(
                    doc["steps"]["width1280"]["pair"], [[1280, 719], [1280, 720]]
                )

    def test_slider_must_be_a_single_frame_percentage(self):
        for bad in ("-1", "101", "0.20"):
            with self.subTest(sharp=bad):
                cmd = [
                    sys.executable,
                    steps.__file__,
                    "test-bank",
                    "unused",
                    "--worker",
                    "missing",
                    "--sharp",
                    bad,
                ]
                result = subprocess.run(cmd, capture_output=True, check=False)
                self.assertEqual(result.returncode, 2)
                self.assertIn(b"--sharp", result.stderr)
                self.assertNotIn(b"Traceback", result.stderr)

    def test_paths(self):
        grid = steps.intervals()
        self.assertEqual(len(grid), 7)
        self.assertEqual(sum(len(p) - 1 for p in grid.values()), 8187)
        for line in grid.values():
            self.assertEqual(len(line), len(set(line)))
            self.assertNotIn((1920, 1080), line)
            sizes = np.array(line)
            self.assertTrue(((sizes >= [480, 270]) & (sizes <= [1920, 1080])).all())
            delta = np.diff(sizes, axis=0)
            self.assertTrue(np.all(delta >= 0))
            self.assertTrue(np.all(delta.max(1) == 1))
        for anchor in steps.ANCHORS:
            self.assertEqual(sum(anchor in path for path in grid.values()), 3)

    def test_shared_edges_and_exact_integral(self):
        width = steps.SPLIT * (steps.CELL - 2 * steps.BORDER + 1)
        values = np.arange(width * width * 4).reshape(1, width, width, 4)
        cells = steps.nine(values)
        stride = steps.CELL - 2 * steps.BORDER
        self.assertEqual(cells.shape, (1, steps.SPLIT**2 * stride**2, 9))
        expected = [0, 1, 4, 2, 3, 6, 4 * width, 4 * width + 1, 4 * width + 4]
        np.testing.assert_array_equal(cells[0, 0], expected)
        np.testing.assert_array_equal(cells[0, 1, [0, 3, 6]], cells[0, 0, [2, 5, 8]])
        np.testing.assert_array_equal(cells[0, stride, :3], cells[0, 0, -3:])
        # The grid skips the outer border of the next tile.
        self.assertEqual(cells[0, stride**2, 0], values[0, 0, stride + 1, 0])
        rng = np.random.default_rng(832)
        z = rng.normal(size=(15, 9))
        nodes, weights = np.polynomial.legendre.leggauss(4)
        x = (nodes + 1) / 2
        basis = np.stack(
            [(1.0 - x) * (1.0 - 2.0 * x), 4.0 * x * (1.0 - x), x * (2.0 * x - 1.0)],
            axis=1,
        )
        field = basis @ z.reshape(-1, 3, 3) @ basis.T
        numeric = weights @ np.square(field) @ weights / 4.0
        np.testing.assert_allclose(((z @ steps.G) * z).sum(1), numeric, atol=1.0e-12)

    def test_batch_boundaries_and_both_sides_of_the_specialist(self):
        path = [(k, 720) for k in range(1260, 1301)]
        calls = []

        def draw(batch):
            # 1280 activates a one-pixel synthetic spike. Every pair is scored once.
            calls.extend(batch.tolist())
            return (batch[:, 0] == 1280).astype(float)

        def score(signal, size):
            return np.repeat(np.abs(np.diff(signal))[:, None], 4, axis=1)

        with patch.object(steps, "stats", score):
            report = steps.sweep(path, draw)
        self.assertEqual(calls, [list(p) for p in path])
        self.assertEqual(report["mean"], 0.05)
        self.assertEqual(report["neighbors"]["1280x720"], [0.0, 1.0, 1.0, 0.0])
        self.assertEqual(report["pair"], [(1279, 720), (1280, 720)])

    @unittest.skipUnless(shutil.which("g++"), "requires a host compiler")
    def test_integer_reference_mode(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "knots"
            subprocess.run(
                [
                    "g++",
                    "-std=c++17",
                    "-O2",
                    "-ffp-contract=off",
                    SPATIAL / "knots_ref.cpp",
                    "-o",
                    exe,
                ],
                check=True,
            )
            w, h = 72, 68
            patch = (
                np.random.default_rng(639)
                .integers(256, size=(h, w), dtype="u1")
                .tobytes()
            )
            args = [exe, "--footprints", str(w), str(h), "0"]

            def words(*values):
                return np.array(values, dtype="<u2").tobytes()

            def run(cmd, data):
                return subprocess.check_output(cmd, input=data)

            control = run([exe, str(w), str(h), str(2 * w), str(2 * h), "0"], patch)
            wide = run([exe, str(w), str(h), str(2 * w), str(h), "0"], patch)
            self.assertNotEqual(control, wide)
            seq = words(960, 540, 1920, 1080, 960, 1080, 1920, 1080, w, h, 2 * w, 2 * h)
            self.assertEqual(run(args, patch + seq), control + wide + control)
            boosted = run([exe, str(w), str(h), str(2 * w), str(2 * h), "20"], patch)
            self.assertNotEqual(boosted, control)
            self.assertEqual(
                run(args[:-1] + ["20"], patch + words(960, 540, 1920, 1080)),
                boosted,
            )
            side = steps.EXTENT
            image = np.random.default_rng(731).integers(
                256, size=(side, side), dtype="u1"
            )
            direct = run(
                [exe, str(side), str(side), str(2 * side), str(2 * side), "10"],
                image.tobytes(),
            )
            pos, _ = steps.xy()
            expected = np.frombuffer(direct, "u1").reshape(side, side, 4)
            got = steps.worker(image, exe, [(960, 540)], sharp=10)
            np.testing.assert_array_equal(got[0], expected[pos[:, None], pos[None, :]])
            for payload in (
                patch,
                patch + seq[:-1],
                patch + words(64, 64, 64, 64),
                patch + words(1281, 720, 1280, 720),
            ):
                self.assertNotEqual(
                    subprocess.run(
                        args, input=payload, capture_output=True, check=False
                    ).returncode,
                    0,
                )
            for bad in (["63", "68", "0"], ["4097", "68", "0"], ["72", "68", "101"]):
                self.assertNotEqual(
                    subprocess.run(
                        [exe, "--footprints", *bad],
                        input=patch + seq,
                        capture_output=True,
                        check=False,
                    ).returncode,
                    0,
                )

    @unittest.skipUnless(
        importlib.util.find_spec("torch"), "requires training environment"
    )
    def test_gpu_reference_with_odd_and_single_axis_sizes(self):
        source = r"""
import torch, numpy as np, scale_steps as s, export, knots, distill
torch.set_num_threads(1)
image=np.random.default_rng(512).integers(256,size=(s.EXTENT,s.EXTENT),dtype='u1')
vec=s.features(image)
weights=export.read(export.HEADER)
model=distill.load(weights,"cpu").eval()
raw=torch.from_numpy(image.astype('f4')/255.)[None]
sizes=np.array([[960,540],[1280,720],[765,543],[1920,461],[1779,1080],[480,270],[1919,1079]])
pos,_=s.xy()
with torch.no_grad():
    for sharp in (0,10,100):
        pred=s.gpu(vec,weights,sizes,sharp=sharp,unpacked=True)
        for i,(w,h) in enumerate(sizes):
            gain=min(1.,10*(1.-min(w/1920,h/1080)))
            terms=torch.tensor([1.,1.-(w/1920)**2,1.-(h/1080)**2,sharp*.01*gain],dtype=torch.float32)
            field=knots.project(model,raw,terms)[0].permute(1,2,0).numpy()
            np.testing.assert_allclose(pred[i],field[pos[:,None],pos[None,:]],atol=.00001,rtol=.0001)
assert not torch.cuda.is_initialized()
"""
        subprocess.run(
            [sys.executable, "-E", "-B", "-c", source],
            check=True,
            cwd=SPATIAL,
            env={**os.environ, "CUDA_VISIBLE_DEVICES": ""},
            timeout=90,
        )


if __name__ == "__main__":
    unittest.main()
