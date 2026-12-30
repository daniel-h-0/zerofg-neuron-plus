"""Audit Beam's matched comparisons and reject broken joins or shader pins."""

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
        import beam_results as b


@unittest.skipIf(np is None, "requires NumPy")
class BeamEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = json.loads(b.RECORD.read_bytes())
        cls.data = b.verify(cls.raw)

    def test_reject_bad_pairing(self):
        for fields, bad in [
            (("baseline",), "0" * 64),
            (
                ("compiler", "beam", "phase", "frag"),
                self.raw["compiler"]["arc"]["phase"]["frag"],
            ),
            (("compiler", "beam", "show_any", "Registers used"), -1),
            (("wide", 0, "inputs", "input"), "0" * 64),
            (("reverse", 0, "truth"), "0" * 64),
            (("fresh", 0, "results", "beam_worker", "wrong"), [-1]),
            (("signal", 1, "inputs", "labels"), "0" * 64),
            (("signal", 3, "info", "ids", 0), -1),
            (("signal", 2, "offset", -1), 31),
            (("signal", 0, "results", "beam_worker", "ms", 0), float("nan")),
        ]:
            with self.subTest(fields=fields):
                obj = copy.deepcopy(self.raw)
                z = obj
                for field in fields[:-1]:
                    z = z[field]
                z[fields[-1]] = bad
                with self.assertRaises(ValueError):
                    b.verify(obj)

    def test_pooled_motion_and_contrast(self):
        for arm, prior in zip(b.BOTH, b.prior.BOTH, strict=True):
            for covered in (True, False):
                pans = dict(b.pans(self.data, covered))
                for group in ("all", "original"):
                    rows = pans[group]
                    with self.subTest(arm=arm, covered=covered, group=group):
                        self.assertTrue(
                            np.all(
                                b.glide.pool(rows, arm, "wide")
                                < b.glide.pool(rows, prior, "wide")
                            )
                        )
                        self.assertGreater(
                            b.crest.contrast(rows, arm), b.crest.contrast(rows, prior)
                        )
                if not covered:
                    rows = pans["original"]
                    before = b.crest.contrast(rows, prior)
                    gap = (
                        b.crest.contrast(rows, arm.replace("beam", "balanced")) - before
                    )
                    gain = b.crest.contrast(rows, arm) - before
                    self.assertTrue(0.13 < gain / gap < 0.16)
                    # The vertical half-pixel difference is small but nonzero.
                    vertical = pans["vertical"]
                    delta = b.glide.pool(vertical, arm, "wide") - b.glide.pool(
                        vertical, prior, "wide"
                    )
                    self.assertTrue(0 < delta[2] < 0.0001)
            for group in ("wide", "ratios"):
                for row in self.data[group]:
                    x, y = row["results"][arm], row["results"][prior]
                    self.assertEqual(x["phase"], y["phase"])
                    if group == "ratios" and row["info"]["size"][0] not in (
                        252,
                        256,
                        260,
                    ):
                        self.assertEqual(x["picture"], y["picture"])
                        self.assertEqual(x["history"], y["history"])

    def test_compiler_counters(self):
        counters = self.raw["compiler"]
        for stage in ("any", "show_any", "phase"):
            for model, regs, waves in (("arc", 48, 2), ("beam", 24, 4)):
                row = counters[model][stage]
                self.assertEqual(
                    row["Registers used"], 48 if stage == "phase" else regs
                )
                self.assertEqual(
                    row["Max Waves Per Core"], 2 if stage == "phase" else waves
                )
                self.assertEqual(row["STP Count"] + row["LDP Count"], 0)
        self.assertGreater(
            counters["beam"]["phase"]["Instruction Count"],
            counters["arc"]["phase"]["Instruction Count"],
        )

    def test_individual_pans_and_order(self):
        six = dict(b.pans(self.data, False))["original"]
        for arm, prior in zip(b.BOTH, b.prior.BOTH, strict=True):
            delta = np.array(
                [
                    b.glide.pool([row], arm, "wide")
                    - b.glide.pool([row], prior, "wide")
                    for row in six
                ]
            )
            self.assertEqual((delta < 0).sum(axis=0).tolist(), [5, 6, 4, 6])
            self.assertEqual(
                sum(
                    b.crest.contrast([row], arm) > b.crest.contrast([row], prior)
                    for row in six
                ),
                5,
            )
        for group, arms in (("reverse", b.BOTH), ("orders", b.BOTH[-1:])):
            for row in self.data[group]:
                for arm in arms:
                    self.assertEqual(
                        row["results"][arm]["phase"],
                        row["results"][arm.replace("beam", "arc")]["phase"],
                    )
        for arm, prior in zip(b.BOTH, b.prior.BOTH, strict=True):
            for covered in (True, False):
                rows = [
                    r for r in self.data["reverse"] if r["info"]["covered"] == covered
                ]
                self.assertGreater(
                    b.crest.contrast(rows, arm), b.crest.contrast(rows, prior)
                )
                # Preserve the observed tradeoff on the smaller averaged patches.
                self.assertEqual(
                    bool(
                        b.glide.pool(rows, arm, "wide")[2]
                        > b.glide.pool(rows, prior, "wide")[2]
                    ),
                    covered,
                )

    def test_earlier_recovery(self):
        rows = [r for name in b.EVENTS for r in self.data[name]]
        self.assertEqual(len(rows), 224)
        arc, beam = [b.recovery(rows, key) for key in ("arc_worker", "beam_worker")]
        self.assertEqual((*arc[:3], arc[-1]), (48, 255, 151, 15))
        self.assertEqual((*beam[:3], beam[-1]), (48, 201, 161, 5))
        self.assertGreater(beam[3], arc[3])
        self.assertLess(beam[4], arc[4])
        for event, old, new in (
            ("triple", 35, 26),
            ("split", 32, 25),
            ("stalled", 6, 3),
            ("spaced", 31, 22),
            ("restart", 13, 6),
            ("rapid", 17, 21),
            ("pair", 22, 24),
        ):
            subset = [r for r in rows if r["event"] == event]
            self.assertEqual(len(subset), 16)
            for k, n in (("arc_worker", old), ("beam_worker", new)):
                self.assertEqual(b.recovery(subset, k)[1], n)

    def test_new_patch_outcomes(self):
        rows = self.data["signal"]
        self.assertEqual(len(rows), 96)
        for event, before, after in (
            ("acceleration", (6, 10, 19, 0), (6, 5, 21, 0)),
            ("isolated", (6, 15, 18, 0), (6, 15, 18, 0)),
            ("burst", (6, 48, 12, 3), (6, 37, 13, 2)),
            ("stall", (6, 33, 18, 5), (6, 30, 19, 4)),
        ):
            with self.subTest(event=event):
                sample = [r for r in rows if r["event"] == event]
                self.assertEqual(len(sample), 24)
                for key, target in (("arc_worker", before), ("beam_worker", after)):
                    scores = b.recovery(sample, key)
                    self.assertEqual((*scores[:3], scores[-1]), target)
