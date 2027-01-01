"""Kestrel's sweep changes only the camera footprint and input grid."""

import copy
import hashlib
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
        import kestrel_sweep as sweep


def token(obj):
    return hashlib.sha256(repr(obj).encode()).hexdigest()


def row(i):
    size, step, area = sweep.plan(i)
    obs = {
        "phase": "0" * 25,
        "picture": token((size, step, area)),
        "metrics": [
            [v] * n
            for v, n in zip(
                (4.0, 1.0, 9.0, 4.0, 15.0, 25.0), (12, 11, 8, 12, 12, 12), strict=True
            )
        ],
    }
    return {
        "index": i,
        "inputs": {"labels": token(0), "input": token(i), "replies": token(i + 100)},
        "truth": token(step),
        "results": {"probe_gpu": obs, "probe_worker": copy.deepcopy(obs)},
    }


@unittest.skipIf(np is None, "requires NumPy")
class Sweep(unittest.TestCase):
    def setUp(self):
        self.rows = [row(i) for i in range(sweep.COUNT)]
        self.arms = ("probe_gpu", "probe_worker")
        self.shared = {}
        for i, r in enumerate(self.rows):
            size, step, area = sweep.plan(i)
            if size[1] == 720 or (not area and size[1] in (702, 738)):
                self.shared[size[1], step[0], area] = copy.deepcopy(r)

    def test_grid(self):
        self.assertEqual(list(sweep.HEIGHTS), sorted(set(sweep.HEIGHTS)))
        self.assertTrue({702, 719, 720, 721, 738}.issubset(sweep.HEIGHTS))
        for first in range(0, sweep.COUNT, 4):
            sharp, reverse, area, back = [sweep.plan(first + i) for i in range(4)]
            self.assertTrue(sharp[0] == reverse[0] == area[0] == back[0])
            self.assertFalse(sharp[2] or reverse[2])
            self.assertTrue(area[2] and back[2])
            self.assertEqual(sharp[1], area[1])
            self.assertEqual(reverse[1], back[1])
            np.testing.assert_equal(sharp[1], -np.array(back[1]))
        for bad in (True, -1, sweep.COUNT):
            with self.assertRaises(ValueError):
                sweep.plan(bad)
        sweep.verify(self.rows, self.arms, shared=self.shared)
        np.testing.assert_allclose(
            sweep.metrics(self.rows[0], self.arms[0]), [2.0, 1.0, 3.0, 2.0, 0.6, 0.0]
        )

    def test_changed_observations(self):
        with self.assertRaises(ValueError):
            sweep.verify(self.rows[:-1], self.arms)
        for key in ("input", "labels", "replies"):
            changed = copy.deepcopy(self.rows)
            changed[0]["inputs"][key] = (
                token("bad")
                if key == "labels"
                else (changed[1]["inputs"]["input"] if key == "input" else "")
            )
            with self.assertRaises(ValueError):
                sweep.verify(changed, self.arms)
        for field in ("phase", "picture", "metrics", "truth"):
            changed = copy.deepcopy(self.rows)
            a = changed[4 * sweep.HEIGHTS.index(738)]
            o = a["results"]["probe_gpu"]
            if field == "phase":
                o["phase"] = "1" * 25
            elif field == "picture":
                o["picture"] = token("stale")
            elif field == "metrics":
                o["metrics"][2][0] = float("nan")
            else:
                a["truth"] = token("wrong direction")
            with self.assertRaises(ValueError):
                sweep.verify(changed, self.arms, shared=self.shared)

    def test_zero_jitter_controls(self):
        records = []
        for i in sweep.REPEAT:
            a = row(i)
            a["inputs"] = {
                "labels": sweep.zero_labels(),
                "input": token(("plain", i)),
                "replies": token(("worker", i)),
            }
            result = dict(a["results"]["probe_gpu"], phase="")
            a["results"] = {name: copy.deepcopy(result) for name in sweep.SPATIAL}
            records.append(a)
        self.assertEqual(len(records), 12)
        sweep.verify_spatial(records, self.rows)
        for bad in (
            "geometry",
            "phase",
            "current",
            "reply",
            "labels",
            "missing",
            "full",
            "slider",
            "direct",
            "worker",
            "metric",
            "truth",
        ):
            invalid = copy.deepcopy(records)
            r = invalid[0]
            a = r["results"]
            if bad == "geometry":
                r["index"] += 1
            elif bad == "phase":
                a["full"]["phase"] = "0" * 25
            elif bad == "current":
                r["inputs"]["input"] = self.rows[7]["inputs"]["input"]
            elif bad == "reply":
                r["inputs"]["replies"] = self.rows[r["index"]]["inputs"]["replies"]
            elif bad == "labels":
                r["inputs"]["labels"] = token(0)
            elif bad == "missing":
                invalid.pop()
            elif bad == "full":
                del a["full_zero"]
            elif bad == "slider":
                a["full_zero"]["picture"] = token("slider")
            elif bad == "direct":
                a["full_direct"]["picture"] = token("fetch")
            elif bad == "worker":
                a["kestrel_worker"]["picture"] = token("changed")
            elif bad == "metric":
                a["full"]["metrics"][0][0] = 9.0
            elif bad == "truth":
                r["truth"] = token("mirror")
            with self.subTest(case=bad), self.assertRaises(ValueError):
                sweep.verify_spatial(invalid, self.rows)
        for bad in (0, False, 32, sweep.COUNT):
            with self.assertRaises(ValueError):
                sweep.spatial(None, None, {}, bad)

    def test_repeated_grids_across_validation_bank(self):
        records = []
        arms = (*self.arms, "full")
        for number in range(sweep.FIELDS):
            sheet, index = sweep.field(number)
            item = dict(sheet=sheet, **row(index))
            if sheet != sweep.SHEET:
                item["inputs"]["input"] = token((sheet, index))
                item["truth"] = token((sheet, index % 2))
            item["results"]["full"] = copy.deepcopy(item["results"]["probe_gpu"])
            records.append(item)
        self.assertEqual(len(records), 108)
        sweep.verify_fields(records, arms, self.rows)
        for invalid in (True, -1, sweep.FIELDS):
            with self.assertRaises(ValueError):
                sweep.field(invalid)
        for invalid in (False, -1, sweep.pan.SHEETS):
            with self.assertRaises(ValueError):
                sweep.run(None, None, {}, 0, sheet_index=invalid)
        for fail in ("sheet", "index", "truth", "input", "phase", "control", "missing"):
            with self.subTest(fail=fail), self.assertRaises(ValueError):
                changed = copy.deepcopy(records)
                if fail in ("sheet", "index"):
                    changed[0][fail] += 1
                elif fail == "truth":
                    for item in changed[:12]:
                        item["truth"] = changed[12 + item["index"] % 2]["truth"]
                elif fail == "input":
                    changed[0]["inputs"]["input"] = changed[1]["inputs"]["input"]
                elif fail == "phase":
                    changed[0]["results"]["probe_gpu"]["phase"] = "2" * 25
                elif fail == "control":
                    changed[48]["results"]["probe_gpu"]["picture"] = token("other")
                else:
                    changed.pop()
                sweep.verify_fields(changed, arms, self.rows)
