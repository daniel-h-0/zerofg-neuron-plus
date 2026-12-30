"""Check paired sharp pans, the scale sweep and independent acceleration schedules."""

import copy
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
        import prism_results as prism


@unittest.skipIf(np is None, "requires NumPy")
class PrismEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = json.loads(prism.RECORD.read_bytes())
        cls.data = prism.verify(cls.raw)

    def test_reject_mismatched_evidence(self):
        for group, path, value in (
            ("reverse", ("info", "step", 0), -1),
            ("wide", ("truth",), "0" * 64),
            ("ratios", ("results", "prism_gpu", "history"), "none"),
            ("reentry", ("results", "prism_worker", "ms", 0), -1),
            ("pulse", ("offset", 23), -1),
            ("pulse", ("info", "ids", 0), -1),
            ("pulse", ("results", "revised_worker", "wrong"), [1]),
            ("control", ("skip", 4, "inputs", "replies"), "0" * 64),
            ("control", ("fresh", 0, "results", "revised_worker", "phase"), "3" * 25),
        ):
            with self.subTest(group=group, path=path):
                obj = copy.deepcopy(self.raw)
                target = obj[group] if group == "control" else obj[group][0]
                for part in path[:-1]:
                    target = target[part]
                target[path[-1]] = value
                with self.assertRaises(ValueError):
                    prism.verify(obj)
        obj = copy.deepcopy(self.raw)
        obj["control"]["pilot"].pop()
        with self.assertRaises(ValueError):
            prism.verify(obj)

    def test_sharp_pans(self):
        groups = dict(prism.pans(self.data, False))
        self.assertEqual([len(g) for g in groups.values()], [9, 6, 1])
        self.assertEqual(groups["vertical"][0]["step"], [0, 0.5])
        for key, old in zip(prism.BOTH, prism.prior.BOTH, strict=True):
            for group in ("vertical", "all"):
                rows = groups[group]
                self.assertGreater(
                    prism.crest.contrast(rows, key), prism.crest.contrast(rows, old)
                )
                self.assertLess(
                    prism.crest.contrast(rows, key),
                    prism.crest.contrast(rows, key.replace("prism", "balanced")),
                )
                for ref in ("full", old, old.replace("lift", "focal")):
                    self.assertTrue(
                        np.all(
                            prism.glide.pool(rows, key, "wide")
                            < prism.glide.pool(rows, ref, "wide")
                        )
                    )

    def test_scale_sweep(self):
        self.assertEqual(len(self.data["ratios"]), 108)
        for key, old in zip(prism.BOTH, prism.prior.BOTH, strict=True):
            for w in sorted((256, *prism.glide.WIDTHS)):
                rows = [r for r in self.data["ratios"] if r["info"]["size"][0] == w]
                self.assertEqual(len(rows), 12)
                for r in rows:
                    a, b = r["results"][key], r["results"][old]
                    self.assertEqual(a["phase"], b["phase"])
                    if w not in (252, 256, 260):
                        self.assertEqual(a, b)
                if w in (252, 256, 260):
                    self.assertTrue(
                        np.all(
                            prism.glide.pool(rows, key, "fraction")
                            < prism.glide.pool(rows, old, "fraction")
                        )
                    )
        for row in self.data["orders"]:
            a = row["results"]
            self.assertEqual(a["prism_worker"]["wrong"], a["lift_worker"]["wrong"])

    def test_isolated_skip_and_prior_bursts(self):
        rows = [r for g in prism.EVENTS for r in self.data[g]]
        self.assertEqual(len(rows), 224)
        changed = {
            (g, i)
            for g in prism.EVENTS
            for i, r in enumerate(self.data[g])
            if r["results"]["phase_worker"] != r["results"]["revised_worker"]
        }
        self.assertEqual(changed, {("skip", 4)})
        r = self.data["skip"][4]["results"]
        self.assertEqual(r["phase_worker"]["wrong"], [22])
        self.assertEqual(r["revised_worker"]["wrong"], [])
        self.assertEqual(r["revised_worker"], r["focal_worker"])
        before = prism.recovery(rows, "phase_worker")
        after = prism.recovery(rows, "revised_worker")
        self.assertEqual((before[1], after[1], after[2], after[5]), (256, 255, 151, 15))
        self.assertLess(after[4], before[4])
        for r in rows:
            a = r["results"]
            self.assertEqual(a["prism_worker"]["phase"], a["revised_worker"]["phase"])

    def test_acceleration_controls(self):
        for kind, wrong, end in (("isolated", 11, 1), ("acceleration", 20, 0)):
            rows = [r for r in self.data["pulse"] if r["event"] == kind]
            self.assertEqual(len(rows), 20)
            _, misses, _, _, _, last = prism.recovery(rows, "revised_worker")
            self.assertEqual((misses, last), (wrong, end))
            for r in rows:
                self.assertEqual(
                    r["results"]["phase_worker"], r["results"]["revised_worker"]
                )

    def test_reverse_schedules(self):
        cases = self.data["reverse"]
        self.assertEqual(len(cases), 24)
        self.assertEqual(len({i for r in cases for i in r["info"]["ids"]}), 288)
        for start in (0, 12):
            for i in range(start, start + 6):
                a, b = cases[i]["info"], cases[i + 6]["info"]
                self.assertEqual(a["covered"], start != 0)
                self.assertEqual(a["covered"], b["covered"])
                np.testing.assert_array_equal(a["step"], -np.asarray(b["step"]))
