"""Keep Focal isolated, bounded and reproducible on the host."""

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
        import recurrent_burst as burst
        import recurrent_focal as focal
        import recurrent_rapid as rapid


@unittest.skipIf(np is None, "requires NumPy")
class Focal(unittest.TestCase):
    def setUp(self):
        self.pins = json.loads(focal.RECORD.read_bytes())

    def test_no_new_reads_and_same_display_limit(self):
        base = focal.base
        prior = focal.crest.sources(json.loads(focal.crest.RECORD.read_bytes()))
        out = focal.sources(self.pins)
        self.assertEqual(out.keys(), prior.keys())
        self.assertEqual(
            {k for k in out if out[k] != prior[k]}, {base.r.FRAGMENT, base.m.PHASE}
        )
        for name in (base.m.PHASE, base.r.FRAGMENT):
            for op in ("textureLod(", "texture(", "texelFetch("):
                self.assertEqual(prior[name].count(op), out[name].count(op))
        limit = "shown.x += clamp(delta,-11./255.,11./255.)"
        self.assertEqual(
            out[base.r.FRAGMENT].split(limit)[1], prior[base.r.FRAGMENT].split(limit)[1]
        )
        self.assertIn("if (!following && prior == 0", out[base.m.PHASE])
        self.assertIn("range > 3. / 255.", out[base.r.FRAGMENT])
        self.assertNotIn("@", out[base.r.FRAGMENT])

    def test_rejects_malformed_or_changed_adapters(self):
        for v in ([], np.full((3, 13), np.nan), np.zeros((2, 13))):
            with self.assertRaises(ValueError):
                focal.adapter({**self.pins["adapters"]["vertical"], "right": v}, 3)
        self.pins["adapters"]["fast"]["left"][0][0] += 0.5
        with self.assertRaises(ValueError):
            focal.sources(self.pins)
        self.pins["adapters"].pop("fast")
        with self.assertRaises(ValueError):
            focal.sources(self.pins, check=False)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(FileExistsError):
            focal.stage(Path(tmp), None)

    def test_separate_triple_and_split_schedules(self):
        seen = {
            i
            for extra in (True, False)
            for j in range(burst.COUNT)
            for i in burst.schedule(j, extra)[1][0]["ids"]
        }
        for j in range(rapid.COUNT):
            event, (scene, offset, start, positions) = rapid.schedule(j)
            self.assertTrue(seen.isdisjoint(scene["ids"]))
            seen.update(scene["ids"])
            self.assertEqual(offset[:start], list(range(start)))
            jumps = np.diff(offset)[start - 1 :] - 1
            pattern = rapid.PATTERNS[event]
            self.assertEqual(tuple(jumps[: len(pattern)]), pattern)
            self.assertTrue((jumps[len(pattern) :] == 0).all())
            self.assertLessEqual(abs(positions).max(), 28)
            expected = "".join(str((x - i) % 4) for i, x in enumerate(offset) if i >= 7)
            self.assertEqual(rapid.single.wrong(expected, offset), [])
        with self.assertRaises(ValueError):
            rapid.schedule(rapid.COUNT)
