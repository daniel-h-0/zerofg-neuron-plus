"""Independent checks for the two trajectories and their common observations."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import paths
import turns


class PathTests(unittest.TestCase):
    def test_schedule(self):
        for h in turns.HEIGHTS:
            train = paths.schedule(h, "development")
            held = paths.schedule(h, "held")
            self.assertEqual((len(train), len(held)), (6, 8))
            self.assertTrue(set(x[0] for x, _ in train).isdisjoint(x[0] for x, _ in held))
            for cfg, hashes in train + held:
                self.assertEqual(cfg[0] % 5, 2)
                self.assertNotEqual(hashes["euler"], hashes["fixed"])
        with self.assertRaises(ValueError):
            paths.schedule(1080, "all")

    def test_bad_pins_and_inputs(self):
        source = json.loads((paths.HERE / "paths.json").read_text())
        for args in ([182, 72, 0, 2], [183, 72, -40, 2], [182, True, 4, 2]):
            source[0]["arguments"] = args
            with patch.object(json, "loads", return_value=source), self.assertRaises(ValueError):
                paths.schedule(720, "development")
        with patch.object(Path, "read_bytes", return_value=b"changed"), self.assertRaises(ValueError):
            paths.fixed_source()
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            paths.stage(1080, "held", Path(tmp))

    @patch.object(turns, "size", return_value=1)
    def test_reject_moved_endpoint_or_duplicate_path(self, _size):
        cfg = [182, 72, -40, 2]
        first = bytes((2, 182)) + b"ABa"
        other = bytes((2, 182)) + b"ABb"

        def check(second, pin=None):
            outputs = {"euler": turns.digest(first), "fixed": pin or turns.digest(second)}
            with patch.object(paths.subprocess, "check_output", side_effect=(first, second)):
                return paths.render({"euler": "", "fixed": ""}, 720, cfg, outputs)

        self.assertEqual(check(other)["fixed"], b"ABb")
        for item in (first, other[:-1], bytes((2, 182)) + b"ACb"):
            with self.assertRaises(ValueError):
                check(item)
        with self.assertRaises(ValueError):
            check(other, "0" * 64)

    @patch.object(turns, "size", return_value=1)
    def test_chronological_files(self, _size):
        cfg = [182, 72, -40, 3]
        raws = {key: bytes((3, 182)) + val for key, val in (("euler", b"AB12"), ("fixed", b"AB34"))}
        pins = {k: turns.digest(v) for k, v in raws.items()}
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "pack"
            with (patch.object(turns, "build", return_value=""),
                  patch.object(paths, "build_fixed", return_value=""),
                  patch.object(paths, "schedule", return_value=[(cfg, pins)]),
                  patch.object(paths.subprocess, "check_output", side_effect=raws.values())):
                receipt = paths.stage(720, "development", out)
            manifest = json.loads((out / "gap3.json").read_text())
            for key, ref in (("euler", b"A12B"), ("fixed", b"A34B")):
                name = "path_182_" + key
                self.assertEqual(receipt["cases"][name]["endpoints_sha256"], turns.digest(b"AB"))
                self.assertEqual((out / manifest[name]["rgba"]).read_bytes(), ref)
                self.assertEqual(manifest[name]["rgba_sha256"], turns.digest(ref))


if __name__ == "__main__":
    unittest.main()
