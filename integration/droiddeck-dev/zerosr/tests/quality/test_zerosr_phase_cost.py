"""Host-only separation of sample placement, reconstruction and sharpening."""

import copy
import json
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
with patch.object(
    sys, "path", [str(ROOT / "tests/resolve"), str(ROOT / "spatial"), *sys.path]
):
    import current_sample

    try:
        import numpy as np
    except ImportError:
        np = None
    else:
        import phase_cost as cost


class SampleShaderTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.spatial = (ROOT / "compositor/zsr_out.frag").read_text()
        cls.temporal = (ROOT / "compositor/jsr_acc.frag").read_text()

    def test_placement_and_display_only(self):
        centered = current_sample.display(self.spatial, self.temporal, centered=True)
        sampled = current_sample.display(self.spatial, self.temporal)
        self.assertEqual(
            centered,
            sampled.replace("p += (B.w > 0. ? move : vec2(0.));", "p += (vec2(0.));"),
        )
        marker = "    col = vec4(shown, 1);"
        left, right = self.temporal.split(marker)
        self.assertTrue(sampled.startswith(left))
        self.assertTrue(sampled.endswith(right))
        draw = sampled[len(left) : -len(right)]
        self.assertIn("p += (B.w > 0. ? move : vec2(0.));", draw)
        self.assertIn("zsr_correction(p, TEX.zw) * pc.st.y", draw)
        self.assertEqual(draw.count("textureGather(u_cur,"), 3)
        self.assertIn("zsr_ramp_gain(", draw)
        self.assertIn("vec4(1. / pc.size.xy, pc.size.xy)", draw)
        self.assertIn("VIEW = pc.size.zw;", draw)
        self.assertIn("area = (TEX.z / VIEW.x) * (TEX.w / VIEW.y);", draw)
        self.assertIn("mix(base, c, 1.0 * quiet)", draw)
        self.assertNotIn("pc.out_size.", draw)
        self.assertNotIn("ZSR_MISSED", draw)
        self.assertNotIn("keep =", draw)

    def test_offset_is_applied_once_on_both_spatial_layouts(self):
        previous = self.spatial.replace(" highp vec2 shift;", "").replace(" + pc.shift;", ";")
        self.assertNotEqual(previous, self.spatial)
        for centered in (True, False):
            now = current_sample.display(self.spatial, self.temporal, centered=centered)
            old = current_sample.display(previous, self.temporal, centered=centered)
            self.assertEqual(now, old)
            self.assertNotIn("pc.shift", now)
            self.assertEqual(now.count("p += ("), 1)
        with self.assertRaisesRegex(ValueError, "spatial offset"):
            current_sample.display(self.spatial.replace("+ pc.shift;", "- pc.shift;"), self.temporal)

    def test_reject_stale_shader_and_wrong_coordinates(self):
        for spatial in [
            self.spatial.replace("pc.size.z /", "pc.out_size.x /"),
            self.spatial.replace("pc.size.xy", "pc.extra.xy"),
            self.spatial.replace("zsr_correction", "replacement"),
            self.spatial.replace("#ifndef ZSR_MISSED", "#ifndef OTHER", 1),
        ]:
            with self.assertRaises(ValueError):
                current_sample.display(spatial, self.temporal)
        with self.assertRaises(ValueError):
            current_sample.display(self.spatial, self.temporal * 2)


@unittest.skipIf(np is None, "needs NumPy")
class SamplingTrialTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((cost.EVIDENCE / "phase-cost-27.json").read_bytes())
        cls.values = cost.audit(cls.data)

    def test_change_one_piece_at_a_time(self):
        self.assertEqual(
            [cost.controls(stage) for stage in cost.STAGES],
            [
                ("chain", "raw", "sharp=0"),
                ("sample", "rgss", "sharp=0"),
                ("chain", "rgss", "sharp=0"),
                ("chain", "rgss", "sharp=0.20"),
            ],
        )
        with self.assertRaises(ValueError):
            cost.controls("centered-history")

    def test_complete_including_per_clip_changes(self):
        self.assertEqual(self.values.shape, (24, 4, 3, 4, 4))
        soft = self.values[:, cost.sweep.KINDS.index("soft"), :, :, 1]
        np.testing.assert_allclose(
            soft.mean(0),
            [
                [0.9058, 1.4268, 1.2499, 1.2546],
                [0.8853, 1.4517, 1.2271, 1.2326],
                [0.8681, 1.4397, 1.2235, 1.2291],
            ],
            rtol=0,
            atol=0.000051,
        )
        np.testing.assert_array_equal(
            (soft[:, :, 1] > soft[:, :, 0]).sum(0), [24, 24, 24]
        )
        np.testing.assert_array_equal(
            (soft[:, :, 2] < soft[:, :, 1]).sum(0), [19, 23, 21]
        )
        np.testing.assert_array_equal(
            (soft[:, :, 3] > soft[:, :, 2]).sum(0), [24, 24, 24]
        )
        paired = 100.0 * (soft[:, 1:, 3] / soft[:, 1:, 0] - 1.0)
        np.testing.assert_allclose(
            paired.mean(0), [78.398, 79.702], rtol=0, atol=0.00051
        )

    def test_direct_input_uses_the_same_placed_sample_control(self):
        direct = self.values[:, cost.sweep.KINDS.index("direct"), :, :, 1]
        self.assertTrue((direct[:, :, 2] < direct[:, :, 1]).all())
        np.testing.assert_array_equal(
            (direct[:, 1:, 2] < direct[:, 1:, 0]).sum(0), [18, 18]
        )

    def test_partial_run_cannot_substitute_for_bank(self):
        a = copy.deepcopy(self.data)
        a["cameras"] = a["cameras"][:1]
        a["cases"] = a["cases"][:4]
        self.assertEqual(len(cost.audit(a, subset=True)), 1)
        with self.assertRaises(ValueError):
            cost.audit(a)

    def test_profile_comparisons_match_their_own_input(self):
        d = cost.comparisons(self.values, self.data["cameras"])
        for key, expected in [
            (("gpu", "single/full"), [-4.658, -1.874]),
            (("npu", "single/full"), [-6.942, -4.490]),
            (("gpu", "jitter/full"), [-9.603, -8.343]),
            (("npu", "jitter/full"), [-10.952, -10.188]),
        ]:
            np.testing.assert_allclose(
                d[key].mean((0, 1)), expected, rtol=0, atol=0.00051
            )
        # The pilot option must use its own camera even when the index
        # is nonzero. Pairing with the first bank row changes the answer.
        p = cost.comparisons(self.values[17:18], [17])
        for key, values in d.items():
            np.testing.assert_array_equal(p[key][0], values[17])

    def test_stale_or_incomplete_results(self):
        for edit in [
            lambda a: a.update(bank="0" * 64),
            lambda a: a["tools"].update(reference="1" * 64),
            lambda a: a["tools"].update(sample=a["tools"]["chain"]),
            lambda a: a["cases"][0].update(camera=1),
            lambda a: a["cases"][0].update(group="soft"),
            lambda a: a["cases"][0]["routes"].pop("npu"),
            lambda a: a["cases"][0]["routes"]["gpu"].pop("placed"),
            lambda a: a["cases"][0]["routes"]["neutral"]["center"].__setitem__(1, 0),
            lambda a: a["cases"][0]["routes"]["gpu"]["sharp"].__setitem__(
                2, float("nan")
            ),
            lambda a: a["cases"][0]["routes"]["npu"]["placed"].__setitem__(4, "bad"),
        ]:
            bad = copy.deepcopy(self.data)
            edit(bad)
            with self.assertRaises(ValueError):
                cost.audit(bad)
