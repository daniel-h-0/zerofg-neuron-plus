"""Validate the opt-in Lark composition and matched clocks without a device."""

import re
import sys
import tempfile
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
        import lark_control as control
        import recurrent_lark as trial


@unittest.skipIf(np is None, "requires NumPy")
class Lark(unittest.TestCase):
    def test_composition(self):
        record = trial.profile()
        files = trial.sources(record)
        original = trial.smooth.sources()
        base = trial.flint.base
        self.assertEqual(original.keys(), files.keys())
        self.assertEqual(
            {k for k, v in original.items() if v != files[k]},
            {base.r.FRAGMENT, base.m.PHASE},
        )
        shaders = trial.smooth.profile()["shaders"]
        self.assertEqual(shaders.keys(), record["shaders"].keys())
        self.assertEqual(
            {k for k, v in shaders.items() if v != record["shaders"][k]},
            {"phase", "any", "show_any"},
        )
        fragment = files[base.r.FRAGMENT]
        self.assertIn(
            trial.wren.finch.project(trial.wren.profile()["weights"]), fragment
        )
        self.assertIn("(1. + .18*strong) * detail, -6./255., 6./255.", fragment)
        self.assertIn("dot(clean,vec4(.10))", fragment)
        with self.assertRaises(ValueError):
            trial.sources({**record, "source": {}})
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            trial.stage(Path(tmp), Path(tmp))

    def test_phase_work(self):
        phase = trial.compose()[trial.flint.base.m.PHASE]
        self.assertEqual(phase.count("matchCost(4.*pace)"), 1)
        self.assertEqual(phase.count("matchCost(origin+cur(2)+3.*pace)"), 1)
        self.assertIn("changed<20.; base+=4", phase)
        # The prefix can overshoot 20. Every subsequent comparison must
        # still give the same answer as a full 40-point scan.
        uses = [line.strip() for line in phase.splitlines() if "changed" in line]
        self.assertIn("float changed = 0.;", uses)
        self.assertIn("changed += float(samplePair.x != samplePair.y);", uses)
        for line in uses:
            if line.startswith(("float changed", "changed +=")):
                continue
            self.assertRegex(line, r"changed *(?:== *0|(?:>=|<) *(?:8|12|20))\.")
            self.assertEqual(len(re.findall(r"\bchanged\b", line)), 1)

    def test_clocks(self):
        occupied = set(control.skip.tile_order()[:420].ravel())
        for i in range(0, control.COUNT, 2):
            expected = None
            for name, lost in zip(control.BANKS, (2, 3), strict=True):
                event, (scene, ticks, start, path) = control.schedule(name, i)
                other, (same, clock, at, fast) = control.schedule(name, i + 1)
                self.assertEqual(other, event + "-speed")
                self.assertEqual((scene, start), (same, at))
                self.assertEqual(clock, list(range(32)))
                self.assertEqual(ticks, [j + lost * (j >= start) for j in clock])
                np.testing.assert_array_equal(path, fast)
                if expected is None:
                    self.assertEqual(len(set(scene["ids"])), 12)
                    self.assertTrue(occupied.isdisjoint(scene["ids"]))
                    occupied.update(scene["ids"])
                    expected = (scene, start, path[:start])
                self.assertEqual(expected[:2], (scene, start))
                np.testing.assert_array_equal(expected[2], path[:start])
        for group, i in (("three", 0), ("doublet", -1), ("triplet", control.COUNT)):
            with self.assertRaises(ValueError):
                control.schedule(group, i)
