"""Check paired sharp pans, the scale sweep and independent restart schedules."""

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
        import lift_results as lift


@unittest.skipIf(np is None, "requires NumPy")
class LiftEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = json.loads(lift.RECORD.read_bytes())
        cls.data = lift.verify(cls.raw)

    def test_mismatches(self):
        for group, path, value in (
            ("wide", ("truth",), "0" * 64),
            ("wide", ("results", "lift_gpu", "metrics", 5, 0), 0),
            ("ratios", ("inputs", "replies"), "1" * 64),
            ("fresh", ("offset", 31), 1),
            ("reentry", ("info", "ids", 0), -1),
            ("reentry", ("inputs", "input"), self.raw["wide"][0]["inputs"]["input"]),
            ("reentry", ("results", "lift_worker", "wrong"), [0]),
            ("reentry", ("results", "focal_worker", "ms", 0), -1),
        ):
            obj = copy.deepcopy(self.raw)
            target = obj[group][0]
            for k in path[:-1]:
                target = target[k]
            target[path[-1]] = value
            with self.subTest(group=group, path=path), self.assertRaises(ValueError):
                lift.verify(obj)
        obj = copy.deepcopy(self.raw)
        obj["control"]["fresh"][0]["inputs"]["input"] = "0" * 64
        with self.assertRaises(ValueError):
            lift.verify(obj)
        obj = copy.deepcopy(self.raw)
        obj["reentry"].pop()
        with self.assertRaises(ValueError):
            lift.verify(obj)

    def test_sharp_detail_and_motion(self):
        pans = dict(lift.pans(self.data, False))
        self.assertEqual([len(rows) for rows in pans.values()], [9, 6, 1])
        for k, ref in zip(lift.BOTH, lift.focal.BOTH, strict=True):
            for group in ("all", "original"):
                rows = pans[group]
                self.assertTrue(
                    np.all(
                        lift.glide.pool(rows, k, "wide")
                        < lift.glide.pool(rows, ref, "wide")
                    )
                )
                self.assertGreater(
                    lift.crest.contrast(rows, k), lift.crest.contrast(rows, ref)
                )
                self.assertLess(
                    lift.crest.contrast(rows, k),
                    lift.crest.contrast(rows, k.replace("lift", "balanced")),
                )
            for row in pans["all"]:
                self.assertGreater(
                    lift.crest.contrast([row], k), lift.crest.contrast([row], ref)
                )
            rows = pans["vertical"]
            self.assertEqual(rows[0]["step"], [0, 0.5])
            for base in ("full", k.replace("lift", "glide")):
                self.assertLess(
                    lift.glide.pool(rows, k, "wide")[2],
                    lift.glide.pool(rows, base, "wide")[2],
                )

    def test_scale_support(self):
        self.assertEqual(len(self.data["ratios"]), 108)
        for row in self.data["ratios"]:
            for key, old in zip(lift.BOTH, lift.focal.BOTH, strict=True):
                a, b = row["results"][key], row["results"][old]
                self.assertEqual(a["phase"], b["phase"])
                if row["info"]["size"][0] in (128, 192, 240, 272, 288, 320):
                    self.assertEqual(a["history"], b["history"])
                    self.assertEqual(a["picture"], b["picture"])
        for row in self.data["orders"]:
            self.assertEqual(
                row["results"]["lift_worker"]["wrong"],
                row["results"]["focal_worker"]["wrong"],
            )

    def test_phase_only_changes_six_clips(self):
        rows = [r for name in lift.EVENTS for r in self.data[name]]
        self.assertEqual(len(rows), 224)
        before, after = (
            lift.recovery(rows, k) for k in ("focal_worker", "phase_worker")
        )
        self.assertEqual((before[1], after[1]), (272, 256))
        self.assertEqual((before[5], after[5]), (16, 15))
        self.assertLess(after[4], before[4])
        changes = {
            (name, i)
            for name in lift.EVENTS
            for i, r in enumerate(self.data[name])
            if r["results"]["phase_worker"]["picture"]
            != r["results"]["focal_worker"]["picture"]
        }
        self.assertEqual(
            changes,
            {
                ("skip", 4),
                ("skip", 23),
                ("fresh", 27),
                ("fresh", 29),
                ("pilot", 2),
                ("reentry", 1),
            },
        )
        self.assertEqual(self.data["skip"][4]["results"]["phase_worker"]["wrong"], [22])

    def test_disruptions(self):
        bursts = self.data["pilot"] + self.data["more"]
        for rows, label, errors, ends in (
            (bursts, "stalled", (10, 6), (3, 2)),
            (bursts, "rapid", (17, 17), (1, 1)),
            (self.data["fresh"], "split", (40, 32), (0, 0)),
            (self.data["fresh"], "triple", (35, 35), (2, 2)),
            (self.data["reentry"], "spaced", (33, 31), (2, 2)),
            (self.data["reentry"], "restart", (13, 13), (2, 2)),
        ):
            with self.subTest(label=label):
                group = [r for r in rows if r["event"] == label]
                self.assertEqual(len(group), 16)
                before, after = [
                    lift.recovery(group, k) for k in ("focal_worker", "lift_worker")
                ]
                ctrl = lift.recovery(group, "phase_worker")
                self.assertEqual((*ctrl[:3], ctrl[5]), (*after[:3], after[5]))
                self.assertEqual(before[0], after[0])
                self.assertEqual((before[1], after[1]), errors)
                self.assertEqual((before[5], after[5]), ends)
                if label in ("stalled", "split"):
                    self.assertLess(after[4], before[4])
