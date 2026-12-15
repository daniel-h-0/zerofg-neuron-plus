"""Host checks for the rotation scorer. No compiled driver or fixture needed."""
import csv
from pathlib import Path
import struct
from types import SimpleNamespace
import unittest

import numpy as np

if __package__:
    from . import pair, turns
else:
    import pair
    import turns


class Rotation(unittest.TestCase):
    ids = (11, 22)

    def setUp(self):
        self.xy = np.zeros((23, 40, 2))
        self.visible = np.zeros((23, 40), bool)
        self.visible[1, 3] = True

    def make(self, flags, local=(0, 0), camera=(0, 0)):
        record = bytearray(pair.RECORD)
        struct.pack_into("<8I", record, 0, 0x314D535A, pair.W, pair.H, 1, flags, *self.ids, 0)
        struct.pack_into("<4h", record, 32 + 43*8, *local, *camera)
        return bytes(record)

    def read(self, record):
        return turns.measure(record, self.ids, self.xy, self.visible)

    def test_changing_pair_uses_relative_rotation(self):
        path = SimpleNamespace(focal=1280, steps=((4, 5, 2), (0, 9, 1), (-8, 7, -2)))
        fixture = SimpleNamespace(
            TURNS=[(2, 3)], WIDE=[], DIAGONAL=[], ROLLING=[], changing_turns=lambda: [path],
            expected_motion=lambda turn, heading, **opts: (turn, heading, opts))
        ordinary = list(turns.routes(fixture))
        self.assertEqual(ordinary, [("horizontal", 0, (2, 3, 0, 0))])
        self.assertEqual(list(turns.routes(fixture, True)), ordinary + [("changing", 0, path)])
        for k, curve in enumerate((1, 1280, -2)):
            result, args = turns.reference_pair(fixture, "changing", path, k)
            d, angle, roll = path.steps[k]
            self.assertEqual(result, (d, curve, angle, roll))
            self.assertEqual(args, (path, 0, {"pair": k}))
        fixed = (12, 20, 30, -9)
        self.assertEqual(turns.reference_pair(fixture, "rolling", fixed, 5),
                         (fixed, ((12, 20), 30, {"roll": -9})))

    def test_replay_covers_every_changed_route(self):
        with Path(__file__).with_name("rotations-65.csv").open(newline="") as source:
            routes = list(csv.DictReader(source))
        with Path(__file__).with_name("replay-65.csv").open(newline="") as source:
            rows = list(csv.DictReader(source))
        self.assertEqual(len(routes), 92)
        changed = {(r["set"], r["case"]) for r in routes if int(r["changed_pairs"])}
        self.assertEqual(len(changed), 8)
        self.assertEqual(sum(int(r["changed_pairs"]) for r in routes), 9)
        required = {(name, index, profile, mode) for name, index in changed
                    for profile in ("lines2", "lines3", "lines4") for mode in ("0", "64", "65")}
        self.assertEqual(len(rows), len(required))
        self.assertEqual({(r["set"], r["case"], r["group"], r["mode"]) for r in rows}, required)
        for name, index in changed:
            selected = [r for r in rows if (r["set"], r["case"]) == (name, index)]
            self.assertEqual(len({(r["input"], r["reference"]) for r in selected}), 1)
            self.assertEqual({r["motion"] for r in selected if r["mode"] == "0"}, {""})
            for mode in ("64", "65"):
                streams = {r["motion"] for r in selected if r["mode"] == mode}
                self.assertEqual(len(streams), 1)
                self.assertEqual(len(bytes.fromhex(streams.pop())), 32)

    def test_units_direction_mask(self):
        record = self.make(3, local=(77, 18), camera=(-42, 1))
        self.xy[:] = np.nan
        self.xy[1, 3] = (-2.625, .0625)
        self.assertEqual(self.read(record), (3, 1, 0., 0., 0))
        self.xy[1, 3] = (2.375, .0625)
        self.assertEqual(self.read(record), (3, 1, 5., 5., 1))
        self.xy[1, 3] = (1.375, .0625)
        self.assertEqual(self.read(record), (3, 1, 4., 4., 0))
        self.visible[:] = True
        with self.assertRaises(ValueError):
            self.read(record)

    def test_missing_guide_is_not_a_zero_error(self):
        for flags in (0, 2, 4):
            self.assertEqual(self.read(self.make(flags)), (flags, 0, "", "", ""))
        self.visible[:] = False
        self.assertEqual(self.read(self.make(1)), (1, 0, "", "", ""))

    def test_inactive_and_reset(self):
        for flags in (0, 1, 2, 4, 5, 6):
            with self.subTest(flags=flags), self.assertRaises(ValueError):
                self.read(self.make(flags, (1, 0), (0, -1)))

    def test_header(self):
        record = self.make(3)
        for offset in range(0, 32, 4):
            bad = bytearray(record)
            bad[offset] ^= 128
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                self.read(bad)
        with self.assertRaises(ValueError):
            self.read(record[:-1])

    def test_reindex(self):
        src = [self.make(1, camera=(-n, n)) for n in range(6)]
        batch = turns.chronological(src)
        for i, record in enumerate(src):
            item = batch[i*pair.RECORD:(i+1)*pair.RECORD]
            self.assertEqual(item, record[:12] + struct.pack("<I", i+1) + record[16:])
        with self.assertRaises(ValueError):
            turns.chronological(src[1:])


if __name__ == "__main__":
    unittest.main()
