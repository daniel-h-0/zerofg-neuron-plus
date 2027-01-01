"""Check the Kestrel head, camera choice, controls and replay receipts."""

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
        import recurrent_kestrel as trial


@unittest.skipIf(np is None, "requires NumPy")
class KestrelTrial(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.records = {v: trial.profile(v) for v in trial.VARIANTS}
        cls.files = {v: trial.sources(obj, v) for v, obj in cls.records.items()}

    def test_pins(self):
        for mode, r in self.records.items():
            with self.subTest(mode=mode):
                self.assertEqual(set(r), {"source", "shaders", "executable"})
                self.assertEqual(
                    set(r["shaders"]), {"any", "show_any", "phase", "quad", "tally"}
                )
                for v in [
                    r["executable"],
                    *r["source"].values(),
                    *r["shaders"].values(),
                ]:
                    self.assertRegex(v, r"^[0-9a-f]{64}$")
                with self.assertRaises(ValueError):
                    trial.sources(
                        {**r, "source": {**r["source"], trial.layout.TALLY: "0" * 64}},
                        mode,
                    )
        with self.assertRaises(ValueError):
            trial.profile("unknown")
        with self.assertRaises(ValueError):
            trial.compose("unknown")
        with (
            patch.object(trial, "fit_digest", return_value="0" * 64),
            self.assertRaises(ValueError),
        ):
            trial.profile()
        with self.assertRaises(FileExistsError):
            trial.stage(Path(__file__), HERE)
        self.assertEqual(len({r["executable"] for r in self.records.values()}), 3)
        for k in ("show_any", "any"):
            self.assertEqual(len({r["shaders"][k] for r in self.records.values()}), 3)

    def test_controls(self):
        core = trial.core
        main, off, raw = (self.files[k] for k in trial.VARIANTS)
        self.assertEqual({k for k in main if main[k] != off[k]}, {core.FRAG, core.QUAD})
        self.assertEqual({k for k in main if main[k] != raw[k]}, {core.FRAG, core.QUAD})
        for arm in [main, off, raw]:
            self.assertIn("smoothstep(.54,.72,min(a.x,a.y))", arm[core.QUAD])
            self.assertIn(core.ANCHOR, arm[core.FRAG])
            vertex = arm[core.QUAD]
            self.assertLess(
                vertex.index("pan.w=max(0.,pan.w)"), vertex.index("float sound = pan.w")
            )
            self.assertIn("float support =", vertex)
            self.assertIn("float changed = measured.w < -1.", vertex)
            self.assertIn("phase[b], 13, 1", arm[core.v.PASS])
            phase = arm[core.PHASE]
            self.assertLess(
                phase.index("if (at.x == 11)"), phase.index("if (at.x == 12)")
            )
            self.assertIn("current.z>.5 && current.z<=2. && current.w>0.", phase)
            self.assertIn("last.z==0. && last.w==-1.", phase)
            self.assertIn("texelFetch(u_was,ivec2(12,0),0).x==1.", phase)
            self.assertIn("movingSteps=3.", arm[core.QUAD])
            self.assertIn("min(2.,movingSteps) * arcFlow", arm[core.FRAG])
            self.assertIn("movingSteps * arcFlow", arm[core.FRAG])
            self.assertNotIn("movingSteps", trial.angle.sources()[core.FRAG])
        self.assertNotIn("float response;", off[core.QUAD])
        for key in (core.v.PASS, core.PHASE, trial.layout.TALLY):
            self.assertEqual(len({arm[key] for arm in (main, off, raw)}), 1)
        for arm in [main, raw]:
            frag = arm[core.FRAG]
            self.assertIn("clamp(restored,-7./255.,7./255.)", frag)
            self.assertLess(frag.index(core.ANCHOR), frag.index("float restored ="))
            self.assertIn("vec4(travel.xy,portion-.5,state2.z)", frag)
            self.assertEqual(frag.count("restored += aperture"), 1)
            self.assertIn("float response;", arm[core.QUAD])
        self.assertNotIn("restored", off[core.FRAG])
        self.assertNotIn("splitX(", off[core.FRAG])
        self.assertNotIn("projected =", raw[core.QUAD])
        for arm in [main, off]:
            self.assertIn(trial.display.HISTORY, arm[core.FRAG])
        self.assertNotIn(trial.display.HISTORY, raw[core.FRAG])

    def test_common_motion_and_onset(self):
        core = trial.core
        prefix = None
        for files in self.files.values():
            vertex = files[core.QUAD]
            for marker in (
                "pan.w=max(0.,pan.w);",
                "float level=float(chain==0.)",
                "if (opening.x==2. && chain==0.)",
                "movingSteps=3.",
            ):
                self.assertIn(marker, vertex)
            start = vertex.index("        vec4 pan = measured;")
            finish = vertex.index("        vec2 axes=abs(travel.xy);", start)
            if prefix is None:
                prefix = vertex[start:finish]
            self.assertEqual(prefix, vertex[start:finish])
            self.assertNotIn("movingSteps", files[core.PHASE])
            self.assertIn(
                "if (at.x==0 && pc.st.z>.5 && now.z>.5", files[trial.layout.TALLY]
            )
            self.assertIn("if (since>0. && chain==0.", vertex)
            frag = files[core.FRAG]
            self.assertEqual(frag.count("float detailWeight = "), 1)
            self.assertEqual(frag.count("detailWeight"), 5)
            self.assertEqual(
                frag.count("usage * portion * clamp((range*255.-3.)/12.,0.,1.)"), 1
            )

    def test_projection(self):
        fit = trial.probe.profile()["fit"]
        adapter = trial.angle.profile()["weights"]

        def compile_head(head):
            return trial.display.projection(head, adapter)

        s = compile_head(fit)
        self.assertEqual(s.count("dot("), 6 * (6 + 7))
        self.assertEqual(s.count("max("), 6)
        for name in (*trial.display.INPUTS, *trial.display.CONTEXT, "split", "expert"):
            self.assertEqual(s.count("," + name + ")"), 6)
        for key in ("left", "right"):
            for edit in ("nan", "shape", "missing"):
                bad = copy.deepcopy(fit)
                if edit == "nan":
                    bad[key][0][0] = float("nan")
                elif edit == "shape":
                    bad[key][0].pop()
                else:
                    bad[key].pop()
                with self.assertRaises(ValueError):
                    compile_head(bad)
        with self.assertRaises(ValueError):
            compile_head({**fit, "meta": {**fit["meta"], "cap": 8}})
        with self.assertRaises(ValueError):
            trial.display.projection(fit, adapter[1:])
        scale = trial.angle.band_profile()["weights"]
        self.assertEqual(trial.display.scale_projection(scale).count("max("), 4)
        for bad in ([0.0], [float("inf")] * 24):
            altered = copy.deepcopy(scale)
            altered["right"][0] = bad
            with self.assertRaises(ValueError):
                trial.display.scale_projection(altered)


if __name__ == "__main__":
    unittest.main()
