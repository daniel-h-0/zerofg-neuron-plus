"""Keep genuine first arrivals, speed changes and prefix errors distinct."""

import copy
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
        import kestrel_pairs as pairs
        import lark_results as lark


@unittest.skipIf(np is None, "requires NumPy")
class KestrelPairs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = lark.read(lark.RECORD)
        cls.arms = (pairs.REFERENCE,)

    def test_onsets(self):
        collected = pairs.collect(self.data, self.arms)
        for n, total, valid in (
            (2, (136, 105, 102, 76, 46, 11), (125, 96, 97, 73, 44, 0)),
            (3, (274, 121, 195, 86, 82, 25), (249, 114, 183, 82, 81, 0)),
        ):
            rows = [p for p in collected if p.gap == n]
            self.assertEqual(pairs.counts(rows, pairs.REFERENCE), total)
            self.assertEqual(
                pairs.counts(filter(pairs.clean, rows), pairs.REFERENCE), valid
            )
        self.assertFalse(any(p.group == "fresh" for p in collected))

    def test_forged_pair(self):
        def check(rows):
            return pairs.check_pair(pairs.lark_control, "triplet", rows, 0, self.arms)

        for what in (
            "event",
            "onset",
            "inputs",
            "votes",
            "early",
            "labels",
            "step",
            "length",
        ):
            rows = copy.deepcopy(self.data["triplet"][:2])
            t = check(rows).start
            loss, speed = rows
            result = speed["results"][pairs.REFERENCE]
            if what == "event":
                speed["event"] = "triple"
            elif what == "onset":
                loss["offset"][t] -= 1
            elif what == "inputs":
                speed["inputs"]["input"] = loss["inputs"]["input"]
            elif what == "votes":
                result["wrong"].append(40)
            elif what == "early":
                result["phase"] = "1" + result["phase"][1:]
                result["wrong"] = pairs.skip.wrong(result["phase"], speed["offset"])
            elif what == "labels":
                loss["inputs"]["labels"] = "a" * 64
            elif what == "length":
                result["ms"].pop()
            else:
                loss["info"]["step"][0] *= -1
            with self.subTest(what=what), self.assertRaises(ValueError):
                check(rows)

    def test_fixed_cohort_and_churn(self):
        rows = copy.deepcopy(self.data["triplet"][:2])
        for row in rows:
            old = row["results"][pairs.REFERENCE]
            phase = "1" + old["phase"][1:-1] + "2"
            row["results"]["probe"] = dict(
                old, phase=phase, wrong=pairs.skip.wrong(phase, row["offset"])
            )
        item = pairs.check_pair(
            pairs.lark_control, "triplet", rows, 0, (*self.arms, "probe")
        )
        self.assertTrue(pairs.clean(item))
        self.assertEqual(pairs.counts([item], "probe").earlier_misses, 1)
        self.assertEqual(pairs.changes(rows, pairs.REFERENCE, "probe"), (0, 2, 2, 2, 2))
        self.assertEqual(pairs.changes(rows, "probe", pairs.REFERENCE), (2, 0, 0, 0, 2))
