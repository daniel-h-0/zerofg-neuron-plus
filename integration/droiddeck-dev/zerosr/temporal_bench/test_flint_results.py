"""Audit Flint's matched comparisons and reject broken joins or shader pins."""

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
        import flint_results as b


@unittest.skipIf(np is None, "requires NumPy")
class FlintEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = json.loads(b.RECORD.read_bytes())
        cls.data = b.verify(cls.raw)

    def test_reject_bad_pairing(self):
        for fields, bad in [
            (("baseline",), "0" * 64),
            (
                ("compiler", "flint", "phase", "frag"),
                self.raw["compiler"]["beam"]["phase"]["frag"],
            ),
            (("compiler", "flint", "show_any", "Registers used"), -1),
            (("wide", 0, "inputs", "input"), "0" * 64),
            (("reverse", 0, "truth"), "0" * 64),
            (("fresh", 0, "results", "flint_worker", "wrong"), [-1]),
            (("resume", 1, "inputs", "labels"), "0" * 64),
            (("resume", 3, "info", "ids", 0), -1),
            (("resume", 2, "offset", -1), 31),
            (("resume", 2, "results", "flint_worker", "ms", 5), 100000.0),
            (("margin", "program"), "0" * 64),
            (("margin", "observations", 0, "inputs", "input"), "0" * 64),
            (("compiler", "beam", "phase", "Instruction Count"), 1),
            (("resume", 0, "results", "flint_worker", "ms", 0), float("nan")),
        ]:
            with self.subTest(fields=fields):
                obj = copy.deepcopy(self.raw)
                z = obj
                for field in fields[:-1]:
                    z = z[field]
                z[fields[-1]] = bad
                with self.assertRaises(ValueError):
                    b.verify(obj)

    def test_motion_detail(self):
        sharp = dict(b.pans(self.data, False))
        for arm, prior in zip(b.BOTH, b.prior.BOTH, strict=True):
            for group in ("original", "all"):
                rows = sharp[group]
                delta = b.glide.pool(rows, arm, "wide") - b.glide.pool(
                    rows, prior, "wide"
                )
                self.assertTrue(np.all(delta < 0))
                before = b.crest.contrast(rows, prior)
                gain = b.crest.contrast(rows, arm) - before
                if group == "original":
                    gap = (
                        b.crest.contrast(rows, arm.replace("flint", "balanced"))
                        - before
                    )
                    self.assertTrue(0.029 < gain / gap < 0.034)
                else:
                    self.assertLess(gain, 0)
            # Opposite cycle changes on the two fast horizontal pans.
            for index, sign in ((2, 1), (5, -1)):
                selected = [r for r in sharp["all"] if r["case"][0] == index]
                delta = b.glide.pool(selected, arm, "wide") - b.glide.pool(
                    selected, prior, "wide"
                )
                self.assertGreater(sign * delta[2], 0)
                self.assertGreater(
                    b.crest.contrast(selected, arm), b.crest.contrast(selected, prior)
                )
            for foot in (False, True):
                vertical = dict(b.pans(self.data, foot))["vertical"][0]["results"]
                self.assertEqual(vertical[arm]["picture"], vertical[prior]["picture"])
                rows = [r for r in self.data["reverse"] if r["info"]["covered"] == foot]
                delta = b.glide.pool(rows, arm, "wide") - b.glide.pool(
                    rows, prior, "wide"
                )
                self.assertEqual(bool(delta[0] > 0), foot)
                self.assertLess(delta[2], 0)
            rows = dict(b.pans(self.data, True))["all"]
            delta = b.glide.pool(rows, arm, "wide") - b.glide.pool(rows, prior, "wide")
            self.assertTrue(delta[0] > 0 > delta[2])

    def test_phase_and_scaling(self):
        for group in ("wide", "reverse", "ratios", "orders"):
            for row in self.data[group]:
                for key, ref in zip(b.BOTH, b.prior.BOTH, strict=True):
                    if group == "orders" and key == b.BOTH[0]:
                        continue
                    a, c = row["results"][key], row["results"][ref]
                    self.assertEqual(a["phase"], c["phase"])
                    if group == "ratios" and row["info"]["size"][0] not in (
                        252,
                        256,
                        260,
                    ):
                        self.assertEqual(a["picture"], c["picture"])
                        self.assertEqual(a["history"], c["history"])

    def test_compiler_counters(self):
        counters = self.raw["compiler"]
        self.assertEqual(counters["beam"]["phase"]["Registers used"], 48)
        for model, count in (("flint", 4121), ("margin", 4124)):
            self.assertEqual(counters[model]["phase"]["Instruction Count"], count)
            for stage in counters[model].values():
                self.assertEqual(stage["Registers used"], 24)
                self.assertEqual(stage["Max Waves Per Core"], 4)
                self.assertEqual(stage["STP Count"] + stage["LDP Count"], 0)

    def test_development_sets(self):
        earlier = [r for g in b.EVENTS for r in self.data[g]]
        self.assertEqual(len(earlier), 224)
        for rows, expected in (
            (earlier, ((201, 161, 5), (208, 158, 6))),
            (self.data["signal"], ((87, 71, 6), (76, 72, 4))),
        ):
            for arm, target in zip(b.WORKERS, expected, strict=True):
                results = b.recovery(rows, arm)
                self.assertEqual((*results[1:3], results[-1]), target)
        for group, event, target in (
            ("extra", None, [10, 8]),
            ("signal", "burst", [37, 39]),
            ("signal", "stall", [30, 16]),
            ("fresh", "split", [25, 26]),
        ):
            rows = [r for r in self.data[group] if not event or r["event"] == event]
            self.assertEqual([b.recovery(rows, a)[1] for a in b.WORKERS], target)

    def test_paired_pauses(self):
        new = self.data["resume"]
        self.assertEqual(len(new), 64)
        self.assertEqual(
            sum(
                "margin_worker" in row["results"]
                for rows in self.data.values()
                for row in rows
            ),
            152,
        )
        scores = [b.recovery(new, k) for k in b.RELEASE_ARMS]
        self.assertEqual([r[1] for r in scores], [61, 92, 61])
        self.assertLess(scores[2][4], scores[0][4])
        self.assertLess(scores[0][4], scores[1][4])
        for event, baseline, flint in (
            ("queued", [1, 2, 1, 2], [5, 8, 4, 9]),
            ("caught", [1, 2, 1, 4], [1, 2, 1, 4]),
            ("mixed", [1, 2, 1, 2], [5, 8, 3, 6]),
        ):
            rows = [r for r in new if r["event"] == event]
            self.assertEqual(
                [b.releases(rows, k) for k in b.RELEASE_ARMS],
                [baseline, flint, baseline],
            )
        with self.assertRaises(ValueError):
            b.releases(new, b.WORKERS[1])
        stall = [r for r in self.data["signal"] if r["event"] == "stall"]
        self.assertEqual(
            [b.recovery(stall, k)[1] for k in b.RELEASE_ARMS], [30, 16, 32]
        )
