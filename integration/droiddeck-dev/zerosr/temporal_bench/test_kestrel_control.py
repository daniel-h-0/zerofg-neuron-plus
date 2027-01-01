"""Pin the clocks and motion of the independent recovery challenge."""

import hashlib
import json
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
        import kestrel_control as panel


@unittest.skipIf(np is None, "requires NumPy")
class KestrelControl(unittest.TestCase):
    def test_design(self):
        old = set(panel.skip.tile_order().ravel())
        fresh = set()
        pins = hashlib.sha256()
        for i in range(panel.SCENES):
            rows = [
                panel.schedule(name, j)
                for name in panel.BANKS
                for j in ([i] if name == "surplus" else [2 * i, 2 * i + 1])
            ]
            self.assertEqual(
                [event for event, _ in rows],
                ["double", "double-speed", "triple", "triple-speed", "mid-speed"],
            )
            info, _, t, first = rows[0][1]
            self.assertTrue(21 <= t <= 25)
            ids = set(info["ids"])
            self.assertEqual(len(ids), 12)
            self.assertFalse((old | fresh) & ids)
            fresh.update(ids)
            for (name, (scene, clock, start, xy)), gap, jump in zip(
                rows, [2, 0, 3, 0, 0], [3, 3, 4, 4, 3.5], strict=True
            ):
                self.assertEqual((scene, start), (info, t))
                self.assertEqual(clock, [j + gap * (j >= t) for j in range(32)])
                np.testing.assert_array_equal(xy[:t], first[:t])
                np.testing.assert_array_equal(
                    xy[t] - xy[t - 1], np.array(info["step"]) * jump
                )
                self.assertLess(np.abs(xy).max(), 28)
                pins.update(
                    json.dumps(
                        [name, info, clock, t, xy.tolist()], sort_keys=True
                    ).encode()
                )
            for j in (0, 2):
                np.testing.assert_array_equal(rows[j][1][-1], rows[j + 1][1][-1])
        self.assertEqual(len(fresh), 960)
        self.assertEqual(
            pins.hexdigest(),
            "f88b229a9a75e80453289ce19254eeb55fe3932c4fa4cf0a93782eed02db2290",
        )

    def test_limits(self):
        for group in panel.BANKS:
            for bad in [-1, panel.COUNTS[group], 1.5]:
                with self.assertRaises(ValueError):
                    panel.schedule(group, bad)
        with self.assertRaises(ValueError):
            panel.schedule("triplet", 0)
