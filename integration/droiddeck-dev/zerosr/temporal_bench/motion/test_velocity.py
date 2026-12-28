"""Tests for the split, target isolation, sample ledger and post residual bound."""

import contextlib
import io
import json
import tempfile
import unittest
from importlib.util import find_spec
from pathlib import Path
from unittest import mock

import numpy as np

import velocity_examples as ex
import velocity_grid as grid
from motion_plan import setup


def capture():
    t, h, w = 19, 21, 26
    settings = {"input": [2 * w, 2 * h], "output": [4 * w, 4 * h]}
    base = np.ones((t, h, w, 2), dtype="<f2")
    tiles = np.zeros((t, 4, 3, 4, 4), dtype="<f2")
    tiles[:, 0, ..., 0] = 2
    return {
        "meta": json.dumps({"cfg": settings}),
        "green": np.random.default_rng(4).integers(0, 255, (t, 2 * h, 2 * w), dtype="u1"),
        "tiles": tiles,
        "labels": np.zeros((t, 4), "f"),
        "planes": base.view("u1")[:, None],
        "truth": base + 1,
        "edge": np.zeros((t, h, w), "u1"),
        "mask": np.ones((t, h, w), "u1"),
        "status": np.ones((t, 7), "i"),
    }


class Samples(unittest.TestCase):
    def test_split(self):
        plans = [setup(i)[0] for i in range(ex.COUNT)]
        self.assertEqual(len({x["seed"] for x in plans}), 120)
        self.assertEqual(
            [i for i, p in enumerate(plans) if p["validation"]], [*range(16, 24), *range(72, 80)]
        )

    def test_hidden_target(self):
        a = capture()
        rows = grid.extract(a, 0)
        self.assertEqual(len(rows["x"]), 8 * 9 * 14)
        np.testing.assert_allclose(rows["weights"].sum(1), 1.0)
        np.testing.assert_allclose(rows["goal"], 0.5)
        a["truth"] += 3
        a["edge"] += 74
        changed = grid.extract(a, 0)
        np.testing.assert_allclose(changed["goal"], 2.0)
        for name in ("vectors", "weights", "x"):
            np.testing.assert_array_equal(changed[name], rows[name])
        a["mask"][:] = 0
        self.assertFalse(grid.extract(a, 0))

    def test_bad_phase_or_invalid_history(self):
        a = capture()
        a["labels"][15, 3] = 0.25
        with self.assertRaisesRegex(ValueError, "projection"):
            grid.extract(a, 0)
        a["status"][15:, 6] = 0
        self.assertEqual(len(grid.extract(a, 0)["x"]), 4 * 9 * 14)
        a["status"][:] = 0
        self.assertFalse(grid.extract(a, 0))


@unittest.skipUnless(find_spec("torch"), "CPU PyTorch required for fitting")
class Fit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import fit_velocity as fit

        cls.fit = fit
        fit.t.set_num_threads(1)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.rows = grid.extract(capture(), 0, n=10)
        self.identity = {
            "chain": "a" * 64,
            "render": "b" * 64,
            "sampling": ex.digest(Path(ex.__file__)),
            "grid": ex.digest(Path(grid.__file__)),
        }
        self.info = {
            "index": 0,
            "spec": setup(0)[0],
            "programs": self.identity,
            "files": {k: "0" * 64 for k in self.fit.STREAMS},
        }

    def write(self, i=0):
        with contextlib.redirect_stdout(io.StringIO()):
            ex.write_rows(self.root, self.rows, {**self.info, "index": i, "spec": setup(i)[0]})
        return self.root / f"motion-{i:03}.json"

    def test_tamper(self):
        p = self.write()
        self.fit.arrays(self.root, 0, self.identity)
        original = json.loads(p.read_text())
        for item in [
            {"files": {}},
            {"count": 3},
            {"index": False},
            {"sha": "0" * 64},
            {"spec": setup(16)[0]},
            {"programs": {"render": "a" * 64}},
        ]:
            with self.subTest(item=list(item)):
                p.write_text(json.dumps({**original, **item}))
                with self.assertRaises(ValueError):
                    self.fit.arrays(self.root, 0, self.identity)

    def test_invalid_tensors(self):
        self.rows["weights"][0, 0] = 1.25
        self.write()
        with self.assertRaisesRegex(ValueError, "mass"):
            self.fit.arrays(self.root, 0, self.identity)
        self.rows["x"][0, 0, 1] = np.nan
        self.write(1)
        with self.assertRaisesRegex(ValueError, "tensor"):
            self.fit.arrays(self.root, 1, self.identity)

    def test_complete_split_and_residuals(self):
        f = self.fit
        with mock.patch.object(f, "COUNT", 17):
            for i in range(17):
                self.write(i)
            (train, val), sha, identity, ledger = f.load(self.root)
            self.assertEqual(identity, self.identity)
            self.assertEqual(len(sha), 64)
            self.assertNotEqual(ledger, sha)
            self.assertEqual(len(train["goal"]), 16 * 80)
            self.assertEqual(len(val["goal"]), 80)
            self.write(17)
            with self.assertRaisesRegex(ValueError, "mixed"):
                f.load(self.root)
        model = f.fit(train, steps=4)
        self.assertEqual(f.block(model), f.block(f.fit(train, steps=4)))
        x, v = f.encode(val)
        self.assertEqual((tuple(x.shape), tuple(v.shape)), ((80, 4, 16), (80, 4, 4, 2)))
        y = f.predict(model, x, 100000 * v, val["weights"])
        self.assertTrue(f.t.isfinite(y).all())
        self.assertLessEqual(float(y.detach().norm(dim=-1).max()), 2 / 3 + 1e-6)
        self.assertTrue(f.t.equal(f.predict(model, x, v, val["weights"] * 0), y * 0))


if __name__ == "__main__":
    unittest.main()
