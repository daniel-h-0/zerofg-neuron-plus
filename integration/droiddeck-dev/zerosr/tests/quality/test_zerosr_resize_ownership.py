"""Check delayed source identities on indexed, changing-size replays."""

import copy
import importlib
import json
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2] / "spatial"
try:
    importlib.import_module("numpy")
except ImportError:
    replay = None
else:
    with patch.dict(sys.modules), patch.object(sys, "path", [str(ROOT), *sys.path]):
        replay = importlib.import_module("resize_ownership")

with patch.dict(sys.modules), patch.object(sys, "path", [str(ROOT), *sys.path]):
    pairs = importlib.import_module("ownership_pairs")


class ShortStays(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.before, cls.after = [
            json.loads((pairs.EVIDENCE / f"holds-{k}.json").read_bytes())
            for k in ("before", "after")
        ]

    def test_expected_delay(self):
        self.assertEqual(pairs.old_age(42, 7, False)[:9], "000001110")
        self.assertEqual(pairs.old_age(42, 7, True)[:9], "000111110")
        self.assertEqual(pairs.old_age(33, 5, False).count("1"), 0)
        self.assertEqual(pairs.old_age(17, 7, True).count("1"), 5)
        cases = pairs.compare(self.before, self.after)
        self.assertEqual(len(cases), 112)
        for mode, expected in (("npu", 174), ("temporal", 276)):
            observations = [data for key, data in cases.items() if key[-1] == mode]
            self.assertEqual(pairs.stats(observations)[:2], (56, expected))

    def test_archive_rejects_unmatched_controls(self):
        for fault in ("size", "age", "frame", "target", "arm", "output"):
            after = copy.deepcopy(self.after)
            row = after["rows"][0]
            case = row["cases"][0]
            npu = case["tests"]["npu"]
            if fault == "size":
                case["hold"] = 2
            elif fault == "age":
                npu["delays"] = "0" * 63 + "1"
            elif fault == "frame":
                row["sources"]["1280x720-0"] = row["sources"]["1280x720-1"]
            elif fault == "target":
                row["sources"]["truth.rgba"] = "0" * 64
            elif fault == "arm":
                case["tests"].pop("gpu")
            else:
                npu["output"] = "a" * 64
            with self.subTest(fault=fault), self.assertRaises(ValueError):
                pairs.compare(self.before, after)

    @unittest.skipIf(replay is None, "rendering helpers require NumPy")
    def test_schedule(self):
        self.assertEqual(pairs.SCENES, replay.FPS)
        for hold in range(1, 8):
            slots = replay.schedule(hold)
            self.assertEqual(len(slots), 64)
            self.assertEqual(slots[0], 0)
            for i in range(1, 64):
                self.assertEqual(slots[i] != slots[i - 1], (i - 1) % hold == 0)
        for bad in (0, 8):
            with self.assertRaises(ValueError):
                replay.schedule(bad)

    @unittest.skipIf(replay is None, "rendering helpers require NumPy")
    def test_source_tickets(self):
        shapes = [(144, 81), (145, 81)]
        slots = [0, 1, 1, 0]
        displays = "\n".join(f"{i} {i} 0 0 100" for i in range(4))
        dims = "\n".join(f"record {i} {144 + n} 81 30" for i, n in enumerate(slots))
        current = "\n".join(f"owner {i} {43 + i} {43 + i}" for i in range(4))
        log = f"{dims}\n{current}\nGrid dispatches or matched responses: 0\n"

        def read(lines):
            return replay.age(displays, lines, slots, shapes, False)

        self.assertEqual(read(log), [0, 0, 0, 0])
        self.assertEqual(read(log.replace("45 45", "45 44")), [0, 0, 1, 0])
        self.assertEqual(read(log.replace("45 45", "45 0")), [0, 0, 0, 0])
        for bad in (
            log.replace("44 44", "44 43"),
            log.replace("45 45", "45 43"),
            log.replace("45 45", "45 46"),
            log.replace("owner 2", "owner 3"),
            log.replace("owner 2", "ticket 2"),
            log.replace("145 81", "144 81"),
            log.replace("responses: 0", "responses: 1"),
        ):
            with self.assertRaises(ValueError):
                read(bad)
        gpu = f"{dims}\nGrid dispatches or matched responses: 4"
        self.assertEqual(replay.age(displays, gpu, slots, shapes, True), [0, 0, 0, 0])


if __name__ == "__main__":
    unittest.main()
