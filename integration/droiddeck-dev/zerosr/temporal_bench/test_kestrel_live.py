"""Bind visible output to the right owner through resize, loss and camera replays."""

import copy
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
        import kestrel_camera as game
        import kestrel_resize as resize
        import kestrel_stream as stream


@unittest.skipIf(np is None, "requires NumPy")
class Resize(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.table = resize.verify(game.audit.read(resize.RECORD))
        cls.queued = stream.verify(game.audit.read(stream.RECORD), cls.table)

    def test_size_schedules(self):
        seen = set()
        for k, (slot, sign) in enumerate(resize.CASES):
            slots, xy = resize.plan(k)
            self.assertEqual(len(slots), 48)
            self.assertEqual(slots[20:], [slot] * 28)
            seen.add((resize.SIZES[slot][1], sign))
            self.assertTrue(
                (np.diff(xy, axis=0) == np.array([1.25, -0.5]) * sign).all()
            )
            self.assertEqual(list(resize.offsets(slots))[12], (0, 0))
        self.assertEqual(seen, {(h, s) for h in (702, 720, 738) for s in (-1, 1)})
        for bad in (-1, 6, True, 0.0):
            with self.assertRaises(ValueError):
                resize.plan(bad)
        with self.assertRaises(ValueError):
            stream.delivery("guess")
        with self.assertRaises(ValueError):
            stream.harness("")

    def test_landing(self):
        for i, arms in enumerate(self.table["cases"]):
            for row in arms.values():
                owners = row["quality"]["source"]
                self.assertEqual(len(owners), 48)
                count = sum(
                    a != b
                    for a, b in zip(
                        row["display"]["display"][20:],
                        row["cold"]["display"],
                        strict=True,
                    )
                )
                self.assertEqual(count, 6 if i % 2 else 0)
                self.assertEqual(
                    row["display"]["display"][20:], row["repeat"]["display"][20:]
                )
                self.assertTrue(np.all(np.isfinite(resize.stats(row))))

    def test_trace(self):
        def reject(path, value):
            row = copy.deepcopy(self.table["cases"][1]["kestrel"])
            node = row
            for k in path[:-1]:
                node = node[k]
            node[path[-1]] = value
            with self.assertRaises(ValueError):
                resize.check(row, 0, True)

        reject(("display", "owners", 12, 2), 1)
        reject(("repeat", "display", 20), "f" * 64)
        reject(("quality", "metrics", 19, 0), -1.0)
        reject(("quality", "source", 31), 31)
        reject(("quality", "motion", 1, 0), float("nan"))
        reject(("cold", "votes", 27), 2)

    def test_packets(self):
        for arms in self.queued["cases"]:
            for row in arms.values():
                r = row["records"]
                self.assertEqual(r["ready"]["responses"][-1][-1], 31)
                self.assertEqual(r["mixed"]["responses"][-1][-1], 19)
                self.assertEqual(r["stale"]["responses"][-1][-1], 0)
                self.assertEqual(r["missing"]["display"], r["mixed"]["display"])
        source = self.table["cases"][1]["kestrel"]
        for policy, field in (
            ("ready", "responses"),
            ("mixed", "display"),
            ("missing", "display"),
            ("stale", "display"),
        ):
            row = copy.deepcopy(self.queued["cases"][0]["kestrel"])
            trace = row["records"][policy][field]
            if field == "responses":
                trace[12][-1] += 1
            else:
                trace[29] = "0" * 64
            with self.assertRaises(ValueError):
                stream.check(row, 0, source)


@unittest.skipIf(np is None, "requires NumPy")
class Camera(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.table = game.verify(game.audit.read(game.RECORD))

    def test_masks(self):
        cases = self.table["cases"]
        self.assertEqual(len(cases), 21)
        for row in cases:
            for r in row["results"].values():
                self.assertEqual(
                    r["inspection"] is not None, row["clip"] in game.WINDOWS
                )
        for name in game.ARMS:
            values, _ = game.aggregate(cases, name)
            self.assertTrue(np.isfinite(values).all())

    def test_invalid(self):
        for key, bad in (
            ("phase", "0" * 15),
            ("picture", "!"),
            ("inspection", [0.0] * 6),
        ):
            raw = copy.deepcopy(self.table)
            raw["cases"][0]["results"]["kestrel_worker"][key] = bad
            with self.assertRaises(ValueError):
                game.verify(raw)
        for k in ("whole", "inside"):
            raw = copy.deepcopy(self.table)
            raw["cases"][0]["results"]["full"][k][0][0] += 1
            with self.assertRaises(ValueError):
                game.verify(raw)
        raw = copy.deepcopy(self.table)
        raw["windows"][next(iter(game.WINDOWS))][0] += 1
        with self.assertRaises(ValueError):
            game.verify(raw)
        raw = copy.deepcopy(self.table)
        raw["cases"] = raw["cases"][::-1]
        with self.assertRaises(ValueError):
            game.verify(raw)


if __name__ == "__main__":
    unittest.main()
