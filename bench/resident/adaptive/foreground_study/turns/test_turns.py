"""Check the synthetic turn schedule, byte order and frozen checksums."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import turns


class TestTurns(unittest.TestCase):
    def test_schedule(self):
        schedule = {
            "short": ((0, -137, -185, 0, 4), (191, 152, 169, 3, 4), 762),
            "wide": ((0, 256, 52, 0, 4), (127, 391, -42, 3, 3), 726),
            "known": ((180, -240, 35, 0, 2), (255, 384, -96, 0, 2), 453),
        }
        for kind, (first, last, total) in schedule.items():
            seeds, orientations = turns.SERIES[kind]
            self.assertEqual(turns.spec(kind, seeds[0]), first)
            self.assertEqual(turns.spec(kind, seeds[-1]), last)
            self.assertEqual(len(orientations) * sum(turns.spec(kind, i)[-1]-1 for i in seeds), total)

    def test_reversals_preserve_rgba(self):
        frame = b"ABCDabcdEFGHefgh"
        self.assertEqual(turns.orient([frame], 2, "turn"), [b"efghEFGHabcdABCD"])
        self.assertEqual(turns.orient([frame], 2, "mirror"), [b"abcdABCDefghEFGH"])
        self.assertEqual(turns.orient([0, 4, 1, 2, 3], 2, "reverse"), [4, 0, 3, 2, 1])

    def test_invalid_selections(self):
        for kind, seed in (("known", 179), ("short", 192), ("wide", -1), ("extra", 3), ("short", True)):
            with self.assertRaises(ValueError):
                turns.spec(kind, seed)
        with tempfile.TemporaryDirectory() as tmp:
            target = Path(tmp) / "frames"
            for height, kind, seeds, direction in ((900, "short", [1], "normal"), (720, None, [1], "normal"),
                                                   (720, "wide", [1, 1], "normal"), (720, "short", [1], "turn")):
                with self.assertRaises(ValueError):
                    turns.stage(height, target, kind, seeds, direction)
            self.assertFalse(target.exists())
            target.mkdir()
            with self.assertRaises(FileExistsError):
                turns.stage(720, target)

    def test_frozen_pins(self):
        for height in turns.HEIGHTS:
            cases = turns.crown(height)
            self.assertEqual(len(cases), 6)
        cases[0].pop("sha256")
        with patch.object(json, "loads", return_value={"720": cases}):
            with self.assertRaises(ValueError):
                turns.crown(720)

    def test_reject_wrong_frame_count_or_pin(self):
        with patch.object(subprocess, "check_output", return_value=b"\x04\x00"):
            with self.assertRaises(ValueError):
                turns.render("unused", 720, "short", 0)
        with tempfile.TemporaryDirectory() as tmp, patch.object(turns, "build"), \
                patch.object(turns, "render", return_value=(b"a", b"b", b"z")):
            target = Path(tmp) / "frames"
            with self.assertRaisesRegex(ValueError, "differs from"):
                turns.stage(720, target)
            self.assertEqual(list(Path(tmp).iterdir()), [])

    def test_actual_packet_and_chronology(self):
        row = turns.crown(720)[0]
        kind, seed = row["kind"], row["seed"]
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            program = turns.build(720, folder)
            result = subprocess.run([program, "0", "456", "0", "0", "2"], capture_output=True)
            self.assertEqual((result.returncode, result.stdout), (2, b""))
            target = folder / "selected"
            with patch.object(turns, "build", return_value=program):
                turns.stage(720, target, kind, [seed])
            data = json.loads((target / "gap2.json").read_text())
            name, = data.keys()
            record = data[name]
            self.assertEqual((record["height"], record["frames"]), (720, 3))
            raw = (target / record["rgba"]).read_bytes()
            n = turns.size(720)
            self.assertEqual(len(raw), 3*n)
            self.assertEqual(turns.digest(raw), record["rgba_sha256"])
            self.assertEqual(turns.digest(bytes((2, seed)), raw[:n], raw[-n:], raw[n:-n]), row["sha256"])
            receipt = json.loads((target / "receipt.json").read_text())["cases"][name]
            self.assertEqual(receipt["endpoints_sha256"], turns.digest(raw[:n], raw[-n:]))
            self.assertEqual(receipt["packet_sha256"], row["sha256"])


if __name__ == "__main__":
    unittest.main()
