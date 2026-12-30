"""Arc shader assembly and missed projection controls."""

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
        import recurrent_arc as arc
        import recurrent_surge as surge


@unittest.skipIf(np is None, "requires NumPy")
class Arc(unittest.TestCase):
    def setUp(self):
        self.record = json.loads(arc.RECORD.read_bytes())

    def test_registered_reads_and_unchanged_phase_control(self):
        base = arc.base
        prior = arc.prism
        old = prior.sources(json.loads(prior.RECORD.read_bytes()))
        new = arc.sources(self.record)
        self.assertEqual(new.keys(), old.keys())
        self.assertEqual(
            {k for k in old if new[k] != old[k]}, {base.r.FRAGMENT, base.m.PHASE}
        )
        ctrl = arc.sources(self.record, phase_only=True)
        focal = prior.lift.focal.sources(
            json.loads(prior.lift.focal.RECORD.read_bytes())
        )
        self.assertEqual(ctrl, {**focal, base.m.PHASE: new[base.m.PHASE]})
        frag = new[base.r.FRAGMENT]
        self.assertEqual(
            frag.count("textureLod("), old[base.r.FRAGMENT].count("textureLod(") + 3
        )
        self.assertEqual(
            frag.count("placed("), old[base.r.FRAGMENT].count("placed(") + 4
        )
        self.assertEqual(
            frag.replace(arc.RETAIN, "").replace(
                "\n"
                + arc.DISPLAY.replace(
                    "@PROJECTION@", arc.project(self.record["weights"])
                ),
                "",
            ),
            old[base.r.FRAGMENT],
        )
        self.assertNotIn("@PROJECTION@", frag)
        self.assertIn("clamp(.94 * correction", frag)
        self.assertIn("one < 1.25 * cost", new[base.m.PHASE])

    def test_factors_fail_closed(self):
        params = self.record["weights"]
        for side, value in (
            ("left", np.zeros((16, 5))),
            ("right", np.full((4, 12), np.nan)),
            ("left", np.full((24, 4), np.inf)),
            ("right", []),
        ):
            with self.assertRaises(ValueError):
                arc.project({**params, side: value})
        params["left"][2][0] += 1
        with self.assertRaises(ValueError):
            arc.sources(self.record)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            arc.stage(Path(tmp), None)

    def test_only_skips_change_jitter(self):
        seen = set()
        for i in range(surge.PAIRS):
            a, (scene, offset, start, xy) = surge.schedule(2 * i)
            b, (other, normal, index, ref) = surge.schedule(2 * i + 1)
            self.assertEqual((a, b), ("isolated", "acceleration"))
            self.assertEqual((start, scene), (index, other))
            self.assertTrue(seen.isdisjoint(scene["ids"]))
            seen.update(scene["ids"])
            self.assertEqual(normal, list(range(32)))
            self.assertEqual(offset, [t + int(t >= start) for t in normal])
            np.testing.assert_array_equal(xy, ref)
        self.assertEqual(len(seen), 288)
        for i in (-1, surge.COUNT):
            with self.assertRaises(ValueError):
                surge.schedule(i)

    def test_transfer_changes_content_direction_and_start(self):
        seen = {
            i for n in range(0, surge.COUNT, 2) for i in surge.schedule(n)[1][0]["ids"]
        }
        for n in range(0, surge.COUNT, 2):
            _, (info, _, at, _) = surge.schedule(n)
            _, (alt, offset, start, moved) = surge.schedule(n, transfer=True)
            _, (mate, normal, when, ref) = surge.schedule(n + 1, transfer=True)
            self.assertEqual((start, alt), (when, mate))
            self.assertEqual(alt["foot"], info["foot"])
            self.assertNotEqual(start, at)
            self.assertEqual(offset[start] - normal[start], 1)
            self.assertTrue(seen.isdisjoint(alt["ids"]))
            seen.update(alt["ids"])
            np.testing.assert_array_equal(moved, ref)
            np.testing.assert_array_equal(alt["step"], -np.asarray(info["step"]))
        self.assertEqual(len(seen), 576)
