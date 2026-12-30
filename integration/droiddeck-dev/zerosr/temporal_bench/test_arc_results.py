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
        import arc_results as arc


@unittest.skipIf(np is None, "requires NumPy")
class ArcEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = json.loads(arc.RECORD.read_bytes())
        cls.data = arc.verify(cls.raw)

    def test_reject_mismatched_evidence(self):
        for group, path, value in (
            ("reverse", ("info", "step", 0), -1),
            ("wide", ("truth",), "0" * 64),
            ("ratios", ("results", "arc_gpu", "history"), "none"),
            ("reentry", ("results", "arc_worker", "ms", 0), -1),
            ("surge", ("info", "ids", 1), -1),
            ("transfer", ("offset", 23), -1),
            ("pulse", ("offset", 23), -1),
            ("pulse", ("info", "ids", 0), -1),
            ("pulse", ("results", "surge_worker", "wrong"), [1]),
            ("control", ("skip", 4, "inputs", "replies"), "0" * 64),
            ("control", ("fresh", 0, "results", "surge_worker", "phase"), "3" * 25),
        ):
            with self.subTest(group=group, path=path):
                obj = copy.deepcopy(self.raw)
                target = obj[group] if group == "control" else obj[group][0]
                for part in path[:-1]:
                    target = target[part]
                target[path[-1]] = value
                with self.assertRaises(ValueError):
                    arc.verify(obj)
        obj = copy.deepcopy(self.raw)
        obj["control"]["pilot"].pop()
        with self.assertRaises(ValueError):
            arc.verify(obj)

    def test_original_six_and_extended_sweep(self):
        for route in ("gpu", "worker"):
            arc_key, prism, balanced = (
                n + "_" + route for n in ("arc", "prism", "balanced")
            )
            for label, rows in arc.pans(self.data, False):
                with self.subTest(route=route, group=label):
                    for older in (prism, "full"):
                        self.assertTrue(
                            np.all(
                                arc.glide.pool(rows, arc_key, "wide")
                                < arc.glide.pool(rows, older, "wide")
                            )
                        )
                    c, p, b = [
                        arc.crest.contrast(rows, key)
                        for key in (arc_key, prism, balanced)
                    ]
                    self.assertLess(c, b)
                    self.assertGreater(
                        (c - p) / (b - p), 0.30 if label == "original" else 0.12
                    )
            rows = [row for row in self.data["wide"] if row["case"][1]]
            for baseline in (prism, "lift_" + route):
                self.assertLess(
                    arc.glide.pool(rows, arc_key, "wide")[2],
                    arc.glide.pool(rows, baseline, "wide")[2],
                )
            for row in rows:
                a, b = [arc.glide.pool([row], k, "wide") for k in (arc_key, prism)]
                self.assertLess(a[2], b[2])

    def test_paired_scales(self):
        for key, old in zip(arc.BOTH, arc.prior.BOTH, strict=True):
            for w in (256, *arc.glide.WIDTHS):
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
                            arc.glide.pool(rows, key, "fraction")
                            < arc.glide.pool(rows, old, "fraction")
                        )
                    )
        for row in self.data["orders"]:
            results = row["results"]
            self.assertEqual(
                results["arc_worker"]["wrong"], results["prism_worker"]["wrong"]
            )

    def test_phase_changes(self):
        rows = [r for g in arc.EVENTS for r in self.data[g]]
        self.assertEqual(len(rows), 224)
        for r in rows:
            a = r["results"]
            self.assertEqual(a["arc_worker"]["wrong"], a["prism_worker"]["wrong"])
            self.assertEqual(a["surge_worker"], a["revised_worker"])
        for group, event, n, old, new in (
            ("pulse", "isolated", 20, 11, 1),
            ("pulse", "acceleration", 20, 20, 4),
            ("surge", "isolated", 24, 9, 9),
            ("surge", "acceleration", 24, 19, 12),
        ):
            with self.subTest(group=group, event=event):
                rows = [r for r in self.data[group] if r["event"] == event]
                self.assertEqual(len(rows), n)
                for k, total in zip(arc.CONTROLS, (old, new, old, new), strict=True):
                    self.assertEqual(arc.recovery(rows, k)[1], total)
                for r in rows:
                    a = r["results"]
                    self.assertTrue(
                        set(a["arc_worker"]["wrong"]) <= set(a["prism_worker"]["wrong"])
                    )

    def test_post_fit_pairs(self):
        rows = self.data["transfer"]
        self.assertEqual(len(rows), 48)
        for i in range(0, 48, 2):
            a, b = rows[i : i + 2]
            self.assertEqual(a["info"], b["info"])
            self.assertNotEqual(a["inputs"]["input"], b["inputs"]["input"])
            self.assertEqual(a["inputs"]["labels"], b["inputs"]["labels"])
            self.assertNotEqual(a["offset"], b["offset"])
        for key, counts in (("prism_worker", (13, 12)), ("arc_worker", (13, 9))):
            for index, misses in enumerate(counts):
                summary = arc.recovery(rows[index::2], key)
                self.assertEqual((summary[0], summary[1], summary[-1]), (0, misses, 0))

    def test_reversed_motion(self):
        for covered in (False, True):
            rows = [r for r in self.data["reverse"] if r["info"]["covered"] == covered]
            self.assertEqual(len(rows), 12)
            for key, ref in zip(arc.BOTH, arc.prior.BOTH, strict=True):
                self.assertTrue(
                    np.all(
                        arc.glide.pool(rows, key, "wide")
                        < arc.glide.pool(rows, ref, "wide")
                    )
                )
                if not covered:
                    self.assertGreater(
                        arc.crest.contrast(rows, key), arc.crest.contrast(rows, ref)
                    )
