"""ZeroSR spatial NPU fallback controls and evidence of its limitations."""

import copy
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "temporal_bench"))
sys.path.insert(0, str(ROOT / "tests/resolve"))
try:
    import missed_pairs as bench
    import replay_shader_checks as controls
finally:
    del sys.path[:2]


class MissingReplies(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads(bench.DEFAULT.read_bytes())
        cls.rows = bench.pairs(cls.data, bench.DEFAULT.parent)

    def test_fit_and_shader(self):
        fit = self.data["fit"]
        self.assertEqual(fit["pixels"], 88473600)
        self.assertEqual((fit["truth"], fit["pair"]), (0.14, 1.25))
        versions = json.loads((bench.DEFAULT.parent / "shader-controls-27.json").read_bytes())
        self.assertEqual(versions["missed_before"], self.data["files"][controls.HEADER])
        self.assertEqual(versions, controls.record(ROOT / "compositor"))
        with self.assertRaisesRegex(ValueError, "startup shift changed"):
            controls.unshifted(b"malformed")
        self.assertEqual(
            [round(x, 5) for x in fit["coefficients"]],
            [-0.56211, -0.81513, 2.17987, -0.85776, 0.46710, -0.63143, -1.17874],
        )

    def test_resize_and_steady_cameras(self):
        for k in bench.rp.ORDER:
            if k != "all":
                self.assertEqual(len(self.rows["cameras", k]), 96)
        for key, expected in (
            (("cameras", "none"), (96, [-2.52, -1.53], [96, 82])),
            (("cameras", "half"), (96, [-1.42, -4.55], [96, 96])),
            (("resizes", "short"), (56, [-1.87, -1.81], [56, 56])),
        ):
            n, d, wins = bench.summary(self.rows[key])
            self.assertEqual((n, [round(x, 2) for x in d], wins), expected)

    def test_motion_and_exceptions_in_footage(self):
        n, delta, wins = bench.summary(self.rows["recordings", "half"])
        self.assertEqual((n, wins), (96, [58, 87]))
        self.assertEqual([round(x, 2) for x in delta], [-0.92, -2.51])
        for game, expected in (("Skyrim", [0.34, 0.94]), ("AC7", [-3.83, -1.76])):
            n, delta, _ = bench.summary(self.rows[game, "none"])
            self.assertEqual(n, 48)
            self.assertEqual([round(x, 2) for x in delta], expected)

    def test_incompatible_controls_rejected(self):
        for issue in ("fit", "clip", "digest", "schedule", "hold", "case", "score"):
            d = copy.deepcopy(self.data)
            if issue == "fit":
                d["fit"]["coefficients"][2] += 0.01
            elif issue == "clip":
                d["games"].reverse()
            elif issue == "digest":
                d["files"]["replies-26.json"] = "e" * 64
            elif issue == "schedule":
                del d["raw"][0]["half"]
            elif issue == "hold":
                d["holds"][-1] = d["holds"][0]
            elif issue == "case":
                d["games"].pop()
            elif issue == "score":
                d["raw"][3]["burst"][0] = float("nan")
            with self.subTest(issue=issue), self.assertRaises(ValueError):
                bench.pairs(d, bench.DEFAULT.parent)


if __name__ == "__main__":
    unittest.main()
