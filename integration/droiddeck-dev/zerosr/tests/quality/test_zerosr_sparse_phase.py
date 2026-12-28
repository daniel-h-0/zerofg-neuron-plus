"""Recount sparse scene votes, including the shifted negative controls."""

import copy
import hashlib
import json
import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import lighting_pairs
        import sparse_phase as sp
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class SparsePhase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((EVIDENCE / "sparse-26.json").read_bytes())

    def test_check_inputs_and_decisions(self):
        self.assertEqual(len({s["input"] for s in self.data["small"]}), 36)
        for row in self.data["small"]:
            self.assertRegex(row["input"], "^[0-9a-f]{64}$")
            if row["kind"] not in sp.SCALES:
                self.assertRegex(row["target"], "^[0-9a-f]{64}$")
                for arm in self.data["systems"]:
                    self.assertRegex(row["scores"][arm][0], "^[0-9a-f]{64}$")
            else:
                self.assertEqual(row["votes"]["r4"], row["votes"]["sparse"])
        groups = sp.summarize(self.data)
        self.assertEqual(len(groups), 15)
        for arm, failures, lamps, wrong, end in [
            ("r3", 15, 23, 681, 22),
            ("r4", 54, 8, 649, 21),
            ("sparse", 0, 0, 649, 21),
        ]:
            for name, n in [("lights", failures), ("lamps", lamps), ("ramp", 0)]:
                row = groups[arm, name]
                self.assertEqual(
                    (row["runs"], row["decisions"], row["wrong"]), (4, 148, n)
                )
            lock = groups[arm, "objects"]
            self.assertEqual(
                (lock["runs"], lock["decisions"], lock["wrong"]), (24, 888, 0)
            )
            slip = groups[arm, "slipped"]
            self.assertEqual(
                (slip["runs"], slip["decisions"], slip["early"]), (72, 1944, 0)
            )
            self.assertEqual((slip["wrong"], slip["end"]), (wrong, end))

        for name, scores in [
            ("lights", [[4.1715, 6.5261], [3.2513, 5.1660], [2.9277, 4.8785]]),
            ("lamps", [[4.9564, 6.9646], [1.9297, 2.6879], [1.8721, 2.6460]]),
            ("ramp", [[2.1048, 3.2372], [2.1049, 3.2378], [2.1049, 3.2378]]),
        ]:
            actual = [groups[k, name]["scores"] for k in ("r3", "r4", "sparse")]
            np.testing.assert_allclose(actual, scores, atol=0.00005, rtol=0)

    def test_borders_and_shifted_outputs(self):
        size = sp.chart.EXTRA_SIZES[0]
        with_border = sp.chart.exposure(size, 23747)
        without = sp.generate("lamps", size)
        self.assertFalse(np.array_equal(with_border[:, 0], without[:, 0]))
        np.testing.assert_array_equal(with_border[:, 30, 40], without[:, 30, 40])
        tiny = sp.generate("tiny", size)
        self.assertEqual(tiny.shape, (44, 230, 408, 4))
        np.testing.assert_array_equal(tiny[:-4], tiny[4:])
        self.assertFalse(np.array_equal(tiny[0], tiny[1]))
        with self.assertRaises(ValueError):
            sp.generate("tiny", sp.chart.SIZES[0])

    def test_reject_shifted_or_corrupted_evidence(self):
        for change in ("order", "missing", "phase", "scores", "ledger"):
            trial = copy.deepcopy(self.data)
            rows = trial["small"]
            if change == "order":
                rows.reverse()
            elif change == "missing":
                del rows[-1]["votes"]["sparse"]["1"]
            elif change == "phase":
                rows[-1]["votes"]["sparse"]["1"] = "4" * 37
            elif change == "scores":
                rows[0]["scores"]["r3"][1][0][1] = float("nan")
            else:
                trial["labels"] = "0" * 64
            with self.assertRaises(ValueError, msg=change):
                sp.summarize(trial)

    def test_trace_rotation_is_relative_to_the_label(self):
        for slip in range(4):
            trace = []
            for t in range(44):
                n = t + (slip if t >= sp.SHIFT else 0)
                row = f"{n} {n % 4} 0 {max(0, t - 6)} 114"
                if t >= 7:
                    # CPU advances one phase. The shader corrects both offsets.
                    row += f" 1 {(t - n - 1) % 4} 0.0"
                trace.append(row)
            votes = sp.decisions("\n".join(trace), slip)
            self.assertEqual(sp.errors(votes, slip), [])
            with self.assertRaises(ValueError):
                sp.decisions("\n".join(trace[1:]), slip)
            trace[-1] = trace[-2]
            with self.assertRaises(ValueError):
                sp.decisions("\n".join(trace), slip)
        with self.assertRaises(ValueError):
            sp.errors("0" * 37, 4)

    def test_padded_recordings(self):
        raw = (EVIDENCE / "panel-placement-26.json").read_bytes()
        self.assertEqual(hashlib.sha256(raw).hexdigest(), self.data["padded"])
        panels = {p["clip"]: p for p in self.data["panels"]}
        self.assertEqual(len(panels), 24)
        lengths = []
        wrong = []
        for c in json.loads(raw)["cases"]:
            case = c["rgss"]
            run = panels[c["clip"] + "-" + c["size"]]
            self.assertEqual(
                (case["padded"], case["labels"]), (run["input"], run["ledger"])
            )
            self.assertEqual(run["votes"].keys(), self.data["systems"].keys())
            self.assertEqual(len(set(run["votes"].values())), 1)
            votes = run["votes"]["sparse"]
            self.assertRegex(votes, "^[0-3]+$")
            self.assertEqual(len(votes), case["locked"])
            lengths.append(len(votes))
            wrong.append(len(votes) - votes.count("0"))
        self.assertEqual(
            (sum(lengths), sum(wrong), sum(map(bool, wrong))), (1016, 22, 3)
        )

    def test_full_replay_and_chart_digests(self):
        lighting = json.loads((EVIDENCE / "lighting-26.json").read_bytes())
        self.assertEqual(
            {k: r["outputs"] for k, r in lighting["replays"].items()},
            self.data["replays"],
        )
        digest = hashlib.sha256()
        for key in lighting_pairs.ROWS:
            sizes = (
                sp.chart.SIZES if key in ("lights", "chart") else sp.chart.EXTRA_SIZES
            )
            for arm in ("gpu-r4", "npu-r4"):
                cases = lighting["charts"][key][arm]["cases"]
                for w, h in sizes:
                    row = cases[f"{w}x{h}"]
                    self.assertEqual(row["labels"], self.data["labels"])
                    digest.update(bytes.fromhex(row["output"]))
        self.assertEqual(digest.hexdigest(), self.data["charts"])


if __name__ == "__main__":
    unittest.main()
