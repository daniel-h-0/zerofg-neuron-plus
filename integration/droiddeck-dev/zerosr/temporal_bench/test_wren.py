"""Guard the direction, refit and smooth display trials independently."""

import sys
import tempfile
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
        import finch_direction as direction
        import recurrent_wren as wren
        import wren_fit
        import wren_grain
        import wren_smooth as smooth


@unittest.skipIf(np is None, "requires NumPy")
class Wren(unittest.TestCase):
    def test_source_boundaries(self):
        base = wren.flint.base
        self.assertEqual(
            base.r.pins(direction.sources()), direction.profile()["source"]
        )
        record = wren.profile()
        files = wren.sources(record)
        for other, stages, keys in [
            (direction, {"phase", "any", "show_any"}, {base.m.PHASE, base.r.FRAGMENT}),
            (smooth, {"any", "show_any"}, {base.r.FRAGMENT}),
        ]:
            before = other.sources()
            self.assertEqual({k for k in files if files[k] != before[k]}, keys)
            self.assertEqual(
                {
                    k
                    for k, s in record["shaders"].items()
                    if other.profile()["shaders"][k] != s
                },
                stages,
            )
        phase = files[base.m.PHASE]
        self.assertEqual(
            phase.replace(wren.BEFORE, "").replace(wren.AFTER, ""),
            direction.sources()[base.m.PHASE],
        )
        self.assertIn(wren.finch.project(record["weights"]), files[base.r.FRAGMENT])
        with self.assertRaises(ValueError):
            wren.sources({**record, "source": {}})
        with self.assertRaises(ValueError):
            wren.sources(
                {
                    **record,
                    "weights": {
                        **record["weights"],
                        "right": [[float("nan")] * 12] * 2,
                    },
                }
            )
        with tempfile.TemporaryDirectory() as tmp:
            for trial in direction, wren, smooth:
                with self.assertRaises(FileExistsError):
                    trial.stage(Path(tmp), Path(tmp))

    def test_moments(self):
        for g in (
            np.zeros(1),
            np.zeros((8, 4, 290, 290)),
            np.full((8, 4, 290, 290), np.nan),
        ):
            with self.assertRaises(ValueError):
                wren_fit.fit(g)
        # A perfect copy of the high-pass target has zero orthogonal energy.
        a = np.array([3.0, 4.0, 5.0])
        g = np.tile(np.outer(a, a), (1, 4, 1, 1))
        self.assertTrue(np.allclose(wren_fit.matrices(g)[0][0, 4], 0))

    def test_grain_mask_depends_only_on_target(self):
        ref = np.zeros((2, 5, 5))
        ref[:, 0, 1] = 4
        corrupted = ref.copy()
        corrupted[:, 2, 2] = 6
        self.assertEqual(wren_grain.smooth_error(ref, ref), (16, 0))
        count, score = wren_grain.smooth_error(corrupted, ref)
        self.assertEqual(count, 16)
        self.assertGreater(score, 0)
        with self.assertRaises(ValueError):
            wren_grain.smooth_error(corrupted, ref[:1])
