"""Verify the complete Coast evaluation and keep observed exceptions visible."""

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
        import coast_control as control
        import coast_results as b


@unittest.skipIf(np is None, "requires NumPy")
class CoastEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = json.loads(b.RECORD.read_bytes())
        cls.data = b.verify(cls.raw)

    def test_motion(self):
        for foot in (False, True):
            groups = dict(b.pans(self.data, foot))
            for old, new in zip(b.prior.BOTH, b.BOTH, strict=True):
                for name in ("original", "all"):
                    rows = groups[name]
                    self.assertTrue(
                        np.all(
                            b.glide.pool(rows, new, "wide")
                            < b.glide.pool(rows, old, "wide")
                        )
                    )
                    self.assertGreater(
                        b.crest.contrast(rows, new), b.crest.contrast(rows, old)
                    )
                changed = [
                    r["case"][0]
                    for r in groups["all"]
                    if r["results"][new] != r["results"][old]
                ]
                self.assertEqual(changed, [4])
                if not foot:
                    rows = groups["original"]
                    start = b.crest.contrast(rows, old)
                    gap = (
                        b.crest.contrast(rows, new.replace("coast", "balanced")) - start
                    )
                    fraction = (b.crest.contrast(rows, new) - start) / gap
                    self.assertTrue(0.008 < fraction < 0.009)
        for group in ("reverse", "ratios", "orders"):
            for row in self.data[group]:
                for old, new in zip(b.prior.BOTH, b.BOTH, strict=True):
                    if new in row["results"]:
                        self.assertEqual(row["results"][new], row["results"][old])

    def test_opposite_720(self):
        extra = json.loads(control.RECORD.read_bytes())
        rows = control.directions(self.data, extra)
        self.assertEqual(len(rows), 4)
        self.assertEqual(sum(len(self.data[g]) for g in control.EVENTS), 552)
        for old, new in zip(b.prior.BOTH, b.BOTH, strict=True):
            for i, r in enumerate(rows):
                a = b.glide.pool([r], old, "wide")
                z = b.glide.pool([r], new, "wide")
                self.assertTrue(np.all(z > a if i % 2 else z < a))
            self.assertLess(
                b.crest.contrast(rows[:2], new), b.crest.contrast(rows[:2], old)
            )
        for field, value in {
            "source": "0" * 64,
            "case": rows[2]["case"],
            "step": rows[0]["step"],
            "truth": rows[0]["truth"],
            "inputs": rows[0]["inputs"],
        }.items():
            with self.subTest(field=field):
                bad = copy.deepcopy(extra)
                bad["opposite"][0][field] = value
                with self.assertRaises(ValueError):
                    control.directions(self.data, bad)

    def test_mid_size_tradeoff(self):
        rows = self.data["spacing"]
        for old, new in zip(b.prior.BOTH, b.BOTH, strict=True):
            for direction, sign in ((4, 1), (5, -1)):
                r = rows[direction]
                d = b.glide.pool([r], new, "wide") - b.glide.pool([r], old, "wide")
                self.assertGreater(sign * d[0], 0)
            for group in (rows[:4], rows[4:]):
                self.assertLess(
                    b.glide.pool(group, new, "wide")[0],
                    b.glide.pool(group, old, "wide")[0],
                )
                self.assertGreater(
                    b.crest.contrast(group, new), b.crest.contrast(group, old)
                )

    def test_phase_errors(self):
        for group, events in {
            "signal": {"stall": [16, 16]},
            "resume": {
                "queued": [25, 8],
                "mixed": [22, 8],
                "caught": [10, 10],
                "rapid": [35, 35],
            },
            "exchange": {
                "queued": [6, 3],
                "mixed": [2, 1],
                "caught": [0, 0],
                "reverse": [1, 1],
            },
        }.items():
            for event, expected in events.items():
                rows = [r for r in self.data[group] if r["event"] == event]
                self.assertEqual([b.recovery(rows, k)[1] for k in b.WORKERS], expected)
        for group in (*b.EVENTS, *b.EXTRA, "resume", "exchange"):
            for row in self.data[group]:
                old, new = (row["results"][k] for k in b.WORKERS)
                self.assertTrue(set(new["wrong"]) <= set(old["wrong"]))

    def test_pinned_build(self):
        counters = self.raw["compiler"]["coast"]
        for name, c in counters.items():
            self.assertEqual([c[k] for k in b.COUNTERS[:2]], [24, 4])
            self.assertEqual([c[k] for k in b.COUNTERS[3:]], [0, 0])
            if name != "phase":
                self.assertEqual(c["frag"], self.raw["compiler"]["flint"][name]["frag"])

    def test_invalid_evidence(self):
        for path, bad in [
            (("program",), "0" * 64),
            (("compiler", "coast", "any", "vert"), "0" * 64),
            (("reverse", 0, "truth"), "0" * 64),
            (("ratios", 0, "inputs", "replies"), "0" * 64),
            (("exchange", 1, "offset", 28), 999),
            (("resume", 2, "results", "coast_worker", "ms", 0), -1),
            (("spacing", 2, "truth"), "0" * 64),
        ]:
            with self.subTest(path=path):
                obj = copy.deepcopy(self.raw)
                item = obj
                for field in path[:-1]:
                    item = item[field]
                item[path[-1]] = bad
                with self.assertRaises(ValueError):
                    b.verify(obj)
