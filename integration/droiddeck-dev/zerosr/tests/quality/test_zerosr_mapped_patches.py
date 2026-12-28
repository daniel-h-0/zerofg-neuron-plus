"""Training patches mapped from the .npz must give the batches that reading them gave."""
from pathlib import Path
import sys
import tempfile
import unittest

try:
    import numpy as np
    import torch
except ImportError:
    torch = None

SPATIAL = Path(__file__).resolve().parents[2] / "spatial"


@unittest.skipIf(torch is None, "needs NumPy and torch")
class MappedPatches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        sys.path.insert(0, str(SPATIAL))
        cls.addClassCleanup(sys.path.remove, str(SPATIAL))
        import fit
        cls.fit = fit

    def arrays(self):
        rng, size = np.random.default_rng(3), self.fit.SOURCE
        out = self.fit.OUTPUT
        return dict(low=rng.integers(0, 65536, (2, 7, 2, size, size), "u2"),
                    hi=rng.integers(0, 65536, (2, 7, out, out), "u2"),
                    pos=rng.random((2, 7, 2, 2), "f4"), q=np.array([[.5, .5], [.7, .6]]))

    def test_same_arrays_and_batches_stored_or_compressed(self):
        data = self.arrays()
        batches = []
        for save in (np.savez, np.savez_compressed):
            with tempfile.TemporaryDirectory() as temp:
                save(Path(temp) / "a.npz", **data)
                got = self.fit.mapped(Path(temp) / "a.npz")
                self.assertEqual(isinstance(got["low"], np.memmap), save is np.savez)
                for name, value in data.items():
                    self.assertEqual(got[name].dtype, value.dtype)
                    np.testing.assert_array_equal(got[name], value)
                patches = self.fit.Patches(Path(temp), 5)
                batches.append([patches.batch(4, .3) for _ in range(20)])
        for a, b in zip(*batches):
            for x, y in zip(a, b):
                self.assertTrue(torch.equal(x, y) if torch.is_tensor(x) else x == y)

    def test_replacing_a_file_leaves_a_running_trainer_its_data(self):
        from patches import save
        data = self.arrays()
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "a.npz"
            save(path, **data)
            got = self.fit.mapped(path)
            save(path, **{k: v[:1] * 0 for k, v in data.items()})
            np.testing.assert_array_equal(got["low"], data["low"])
            self.assertEqual([f.name for f in Path(temp).iterdir()], ["a.npz"])


if __name__ == "__main__":
    unittest.main()
