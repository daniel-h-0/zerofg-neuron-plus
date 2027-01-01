"""Keep paired velocities, footprints and scoring independent of candidates."""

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
        import kestrel_motion as panel


@unittest.skipIf(np is None, "requires NumPy")
class KestrelMotion(unittest.TestCase):
    def test_lock(self):
        self.assertEqual([*panel.DEVELOPMENT, *panel.CHALLENGE], list(range(64)))
        payload = [(panel.plan(i), panel.order(i).tolist()) for i in range(64)]
        self.assertEqual(
            hashlib.sha256(json.dumps(payload).encode()).hexdigest(),
            "de5a7e10f805138c89ef19eafeaccb1e20ca749b849a72d275ae9d371e61e1cd",
        )
        for i in (-1, True, 64, 3.0):
            with self.assertRaises(ValueError):
                panel.plan(i)
        for i in range(0, 64, 4):
            (size, step, _), tiles = payload[i]
            self.assertEqual(len(set(tiles)), 192)
            self.assertTrue(any(x % 0.25 for x in step))
            for j in range(4):
                (s, motion, averaged), other = payload[i + j]
                self.assertEqual((s, other), (size, tiles))
                self.assertEqual(averaged, j >= 2)
                self.assertEqual(motion, [x if j % 2 == 0 else -x for x in step])
                self.assertTrue(all((8 * x).is_integer() for x in motion))
        self.assertEqual(
            set().union(*(set(payload[i][1]) for i in range(0, 36, 4))),
            set(range(1728)),
        )

    def test_compare(self):
        # Exercise the real crop, luma and fractional shift code at a small resolution.
        h = w = 32
        z = np.full((32, h, w, 4), 90, dtype="u1")
        z[28:, ..., 1] += 2
        target = np.full((12, h, w), 90.0, dtype="f4")
        xy = np.arange(12)[:, None] * np.array([1.125, -0.375])
        with (
            patch.object(panel.np, "memmap", return_value=z),
            patch.object(panel.sub, "tiles", lambda frame, off: frame),
        ):
            scores = panel.score("unused", target, xy)
            self.assertEqual(scores[0], [0] * 8 + [1] * 4)
            self.assertEqual(scores[1], [0] * 7 + [1] + [0] * 3)
            self.assertEqual(scores[2], [1] * 4)
            self.assertEqual(scores[3:], [[0] * 12] * 3)
            xy[0, 1] += 0.25
            with self.assertRaises(ValueError):
                panel.score("unused", target, xy)

    def test_pair_integrity(self):
        arms = ("full", "lark_gpu", "lark_worker")
        rows = []
        for i in range(4):
            size, step, covered = panel.plan(i)
            rows.append(
                {
                    "index": i,
                    "size": size,
                    "step": step,
                    "covered": covered,
                    "inputs": {
                        "input": str(i) * 64,
                        "labels": "e" * 64,
                        "replies": "f" * 64,
                    },
                    "truth": str(i % 2) * 64,
                    "results": {
                        a: {
                            "phase": "0" * 25,
                            "picture": "c" * 64,
                            "metrics": [[1] * n for n in (12, 11, 4, 12, 12, 12)],
                        }
                        for a in arms
                    },
                }
            )
        panel.verify(rows, arms)
        for obj, changes in (
            (rows[-1], {"truth": "5" * 64, "index": 4, "step": [0, 0], "covered": 1}),
            (rows[2]["inputs"], {"input": "1" * 64, "labels": "9" * 64}),
            (rows[1]["results"]["lark_worker"], {"phase": "3" * 25}),
        ):
            for key, value in changes.items():
                with patch.dict(obj, {key: value}), self.assertRaises(ValueError):
                    panel.verify(rows, arms)
        for item in rows[0]["results"].values():
            item["metrics"][2] *= 2
        with self.assertRaises(ValueError):
            panel.verify(rows, arms)
