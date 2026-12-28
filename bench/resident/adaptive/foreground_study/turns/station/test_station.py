"""Station's packet identity, edit isolation and input checks."""

from itertools import groupby
from pathlib import Path
import unittest
from unittest.mock import patch

import offsets
import station


class StationTest(unittest.TestCase):
    def test_layout(self):
        rows = station.layout()
        station.encoded(rows, station.SCHEDULE)
        self.assertEqual([r["id"] for r in rows], list(range(222)))
        self.assertEqual(sum(r["change"] for r in rows), 9)
        self.assertEqual(sum(len(r["targets"]) for r in rows), 384)
        self.assertEqual(sum(len(r["targets"]) for r in rows if r["change"]), 18)

        key = lambda r: (r["camera"], r["stride"], r["gap"])
        groups = [(k, list(g)) for k, g in groupby(rows, key)]
        self.assertEqual(len(groups), 54)
        for (camera, stride, gap), group in groups:
            end = 0
            for slot, row in enumerate(group):
                self.assertEqual(row["slot"], slot)
                self.assertEqual(row["left"], end)
                self.assertEqual(row["right"], end + stride * gap)
                self.assertEqual(row["targets"], [end + i * stride for i in range(1, gap)])
                self.assertLess(abs(30 * row["elapsed_ns"] - stride * gap * 10**9), 16)
                end = row["right"]
            self.assertLess(end, station.FRAMES)
            self.assertGreaterEqual(end + stride * gap, station.FRAMES)
            self.assertEqual(sum(r["change"] for r in group), int(camera == "cut"))

    def test_shifted(self):
        rows = offsets.layout()
        self.assertEqual(len(rows), 116)
        self.assertEqual(station.sha(offsets.encoded()), offsets.SHA256)
        known = {(r["left"], r["right"]) for r in station.layout() if r["camera"] == "cut"}
        pairs = {(r["start"], r["stop"]) for r in rows}
        self.assertEqual(len(pairs), 87)
        self.assertFalse(pairs & known)
        self.assertEqual(sum(len(r["targets"]) for r in rows), 228)
        edits = [r for r in rows if r["start"] < 12 <= r["stop"]]
        self.assertEqual(len(edits), 46)
        self.assertEqual(sum(len(r["targets"]) for r in edits), 98)
        for r in rows:
            self.assertEqual(r["stop"] - r["start"], r["gap"] * r["dt"])
            self.assertEqual(r["targets"], list(range(r["start"] + r["dt"], r["stop"], r["dt"])))

    def test_native_only(self):
        with patch("subprocess.check_output", return_value=b"") as decoder:
            for camera, key in [("other", "truth.rgba"), ("turn", "flow.bin")]:
                with self.assertRaises(ValueError):
                    station.frames(camera, Path("."), key)
            decoder.assert_not_called()
            with self.assertRaises(ValueError):
                station.frames("turn", Path("."))
            decoder.assert_called_once()
            with self.assertRaises(ValueError):
                station.encoded(station.layout()[1:], station.SCHEDULE)


if __name__ == "__main__":
    unittest.main()
