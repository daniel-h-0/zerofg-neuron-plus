"""Verify Flint's bounded recovery and the matched queue experiment."""

import json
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
        import recurrent_flint as flint
        import recurrent_resume as resume


@unittest.skipIf(np is None, "requires NumPy")
class Flint(unittest.TestCase):
    def setUp(self):
        self.record = json.loads(flint.RECORD.read_bytes())

    def test_state_layout_and_vote_order(self):
        base = flint.base
        old = flint.beam.sources(json.loads(flint.beam.RECORD.read_bytes()))
        new = flint.sources(self.record)
        self.assertEqual(
            {k for k in old if old[k] != new[k]}, {base.r.FRAGMENT, base.m.PHASE}
        )
        phase = new[base.m.PHASE]
        self.assertEqual(phase.count(flint.GROUPED), 1)
        self.assertIn("base < 40; base+=8", flint.GROUPED)
        self.assertIn("j<8; j++) { int i=base+j;", flint.GROUPED)
        self.assertEqual(phase.count("[[unroll]] for (int i = 0; i < 40; i++)"), 1)
        self.assertEqual(
            phase.count("uniform sampler"), old[base.m.PHASE].count("uniform sampler")
        )
        self.assertIn("if (ready && (following || t != prior))", phase)
        self.assertIn("if (releasing && track.y > 1.5 && track.y < 2.5)", flint.RESUME)
        self.assertEqual(phase.count("matchCost("), 3)
        self.assertIn("if (onHold) forecast = memory;", phase)
        self.assertIn("area > .40 && area < .50", phase)
        self.assertEqual(
            new[base.r.FRAGMENT].replace(
                flint.DETAIL, "            alpha += .48 * stableFlow * (.92 - alpha);"
            ),
            old[base.r.FRAGMENT],
        )

    def test_reject_changes(self):
        self.record["source"][flint.base.r.FRAGMENT] = "0" * 64
        with self.assertRaises(ValueError):
            flint.sources(self.record)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            flint.stage(Path(tmp), None)

    def test_matched_releases(self):
        seen = set()
        self.assertEqual(resume.COUNT, 64)
        for first in range(0, resume.COUNT, 4):
            group = [resume.schedule(i) for i in range(first, first + 4)]
            self.assertEqual(
                [name for name, _ in group], ["queued", "caught", "mixed", "rapid"]
            )
            queued, caught, mixed, rapid = [entry for _, entry in group]
            info, _, start, _ = queued
            self.assertEqual(len(set(info["ids"])), 12)
            self.assertTrue(seen.isdisjoint(info["ids"]))
            seen.update(info["ids"])
            # The queue and catch-up cases must be indistinguishable during the first repeat.
            for scene, offset, at, xy in (queued, caught, mixed, rapid):
                self.assertEqual(scene, info)
                self.assertEqual(at, start)
                self.assertEqual(offset[:start], list(range(start)))
                self.assertLessEqual(np.max(np.abs(xy)), 28)
                np.testing.assert_array_equal(
                    xy, resume.single.positions(offset, info["step"])
                )
            self.assertEqual(
                [r[1][-1] for r in (queued, caught, mixed, rapid)], [27, 31, 29, 37]
            )
            self.assertEqual(queued[1][: start + 2], caught[1][: start + 2])
            self.assertEqual(queued[1][: start + 6], mixed[1][: start + 6])
            self.assertEqual(queued[1][start + 2], start)
            self.assertEqual(caught[1][start + 2], start + 2)
        for i in (-1, 64):
            with self.assertRaises(ValueError):
                resume.schedule(i)
