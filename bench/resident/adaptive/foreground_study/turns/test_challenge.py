"""Check packet order and seam accounting without the camera renderer."""
from collections import Counter
from io import BytesIO
from pathlib import Path
import subprocess
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import challenge
import turns


class TestChallenge(unittest.TestCase):
    def test_disjoint_schedule(self):
        prior = {turns.spec(kind, seed) for kind, (seeds, _) in turns.SERIES.items() for seed in seeds}
        rows = challenge.layout()
        self.assertEqual(len(rows), 96)
        self.assertEqual(sum(r["gap"] - 1 for r in rows), 192)
        self.assertEqual(len({tuple(r.values())[1:6] for r in rows}), len(rows))
        layers = Counter()
        for n, row in enumerate(rows):
            self.assertEqual(n, row["id"])
            cfg = tuple(row[k] for k in ("seed", "speed", "spin", "layer", "gap"))
            self.assertNotIn(cfg, prior)
            layers[row["layer"], row["gap"], row["orientation"], row["speed"] > 0] += 1
        self.assertEqual(list(layers.values()), [1] * len(rows))

    def test_input_isolation(self):
        src = SimpleNamespace(stdin=BytesIO(), stdout=BytesIO(b"01234567"))
        self.assertEqual(challenge.estimate(src, b"abcd", b"wxyz", 3), b"01234567")
        self.assertEqual(src.stdin.getvalue(), b"\x03abcdwxyz")
        with self.assertRaises(ValueError):
            challenge.estimate(src, b"abcd", b"wxyz", 3)
        with patch("subprocess.check_output", return_value=b"\x02"):
            with self.assertRaises(ValueError):
                challenge.render("unused", 720, challenge.layout()[0])

    def test_seams(self):
        # Two altered, adjacent top-row pixels. Three crossing edges
        # remain inside the frame and one gradient is entirely internal.
        with tempfile.TemporaryDirectory() as temp:
            exe = Path(temp) / "score"
            subprocess.run(["c++", "-std=c++17", "-DRESIDENT_HEIGHT=720",
                            challenge.HERE / "challenge_score.cpp", "-o", exe], check=True)
            base = bytes(turns.size(720))
            changed = bytearray(base)
            changed[0], changed[4] = 64, 192
            item = challenge.layout()[0]
            self.assertEqual(item["gap"], 2)
            triplet = dict(item, gap=3)
            with self.assertRaises(ValueError):
                list(challenge.check_delta(None, 720, triplet, [base], base, changed))
            with subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as child:
                rows = list(challenge.check_delta(child, 720, item, [base], base, changed))
                temporal = list(challenge.check_delta(child, 720, triplet, [base, base],
                                                      base * 2, changed + base))
                child.stdin.close()
                self.assertEqual(child.stdout.read(), b"")
                self.assertEqual(child.wait(), 0)
            self.assertEqual(len(temporal), 8)
            self.assertEqual((temporal[0]["temporal"], temporal[0]["flicker"]), (256, 2))
            self.assertEqual((temporal[4]["temporal"], temporal[4]["flicker"]), (256, 2))
            self.assertEqual(temporal[4]["changed"], 0)
            whole = rows[0]
            self.assertEqual(whole["changed"], 2)
            self.assertEqual((whole["rgb"], whole["severe"]), (256, 2))
            self.assertEqual((whole["temporal"], whole["flicker"]), (512, 4))
            self.assertEqual((whole["inside"], whole["internal"]), (128, 1))
            self.assertEqual((whole["cross"], whole["boundary"]), (448, 3))
            self.assertEqual((whole["gradient"], whole["edges"]), (576, 4))
            self.assertEqual(sum(row["pixels"] for row in rows[1:]), whole["pixels"])


if __name__ == "__main__":
    unittest.main()
