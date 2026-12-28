"""Bind all route indices and patch locations in the private ZeroSR reader."""

import copy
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

WORKSPACE = Path(__file__).resolve().parents[2]
ROOT = WORKSPACE
FILES = ROOT / "measurements/evidence/temporal"
if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import original_gallery as page
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class OriginalGalleryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        def data(name):
            return json.loads((FILES / (name + ".json")).read_bytes())

        cls.initial = data("camera-26")
        cls.old = data("surfaces-26")
        cls.prior = data("placement-26")
        first_trial = page.highlight_pairs.load(FILES / "highlights-27.json")
        cls.latest = page.extinction_pairs.load(FILES / "extinction-27.json")
        cls.changes = {
            name: run["replays"]["camera"]["changes"]
            for name, run in (("r5", first_trial), ("r6", cls.latest))
        }
        cls.scores = page.combine(cls.initial, cls.old, cls.prior, cls.changes)

    def test_old_view_and_new_history_are_both_available(self):
        self.assertEqual(len(self.scores), 63)
        for i, row in enumerate(self.prior["camera"]):
            key = row["clip"] + "/" + row["size"]
            scores = self.scores[key]
            self.assertEqual(len(scores), 27)
            for profile, numbers in self.initial["cases"][i]["scores"].items():
                self.assertEqual(scores[profile], numbers[:-1])
            for j, route in enumerate(("gpu", "npu")):
                self.assertEqual(
                    scores["single-r3-" + route], row["scores"]["single-" + route][:-1]
                )
                old = row["scores"]["jitter-" + route][:-1]
                self.assertEqual(scores["jitter-r3-" + route], old)
                for name, entries in self.changes.items():
                    self.assertNotIn(f"single-{name}-{route}", scores)
                    changed = entries.get(str(i * 2 + j))
                    self.assertEqual(
                        scores[f"jitter-{name}-{route}"],
                        changed[:-1] if changed else old,
                    )
        self.assertEqual(len({k.split("/")[0] for k in self.scores}), 21)

    def test_reject_misaligned_rows(self):
        shifted = copy.deepcopy(self.prior)
        shifted["camera"].reverse()
        with self.assertRaisesRegex(ValueError, "different recording"):
            page.combine(self.initial, self.old, shifted, self.changes)
        with self.assertRaisesRegex(ValueError, "missing history"):
            page.combine(self.initial, self.old, self.prior, {"0": [1]})
        with self.assertRaisesRegex(ValueError, "incomplete route"):
            page.combine(
                self.initial, self.old, self.prior, {"r5": {}, "r6": {"0": [1]}}
            )

    def test_anchor_count_is_clipped_at_the_edge(self):
        x, y, w, h = page.samples.FIELD
        size = page.samples.CELL
        mask = np.zeros((h // size, w // size), bool)
        with self.assertRaises(ValueError):
            page.anchors(mask)
        mask[0, :3] = True
        mask[0, -3:] = True
        mask[26:28, 70:72] = True
        initial = page.anchors(mask)
        for abscissa, ordinate in initial:
            self.assertIn((abscissa - x) // size, (70, 71))
            self.assertIn((ordinate - y) // size, (26, 27))
        offset = page.anchors(mask[::-1, ::-1])
        for abscissa, ordinate in offset:
            self.assertTrue(
                mask[::-1, ::-1][(ordinate - y) // size, (abscissa - x) // size]
            )

    def test_wrong_burst_fails_before_decoding(self):
        with tempfile.TemporaryDirectory() as td:
            folder = Path(td)
            (folder / "live-ac7i_k1").mkdir()
            (folder / "live-ac7i_k1/in.rgba").write_bytes(b"not the recording")
            with self.assertRaisesRegex(ValueError, "different source recording"):
                page.recording(
                    "live-ac7i_k1", self.initial["inputs"]["live-ac7i_k1"], folder
                )

    def test_patch_map_includes_both_reports_and_every_reflection(self):
        probes = {key: (box, field) for key, _, box, field in page.probes()}
        self.assertEqual(len(probes), 6)
        for tag, field in zip(
            self.latest["local"]["regions"], ("grid", "fine"), strict=True
        ):
            box, m = probes[tag["clip"] + "/" + tag["size"]]
            self.assertEqual((list(box), m), (tag["box"], field))
        for size, pair in self.latest["local"]["sizes"].items():
            old = pair["worst_before"]["surround-phase-change"]["jitter-npu"]
            box, m = probes[old["clip"] + "/" + size]
            self.assertEqual((list(box[:2]), m), (old["xy"], "change"))

    def test_template_contains_local_assets_only(self):
        meter = (WORKSPACE / "temporal_bench/zerosr_gallery_meter.js").read_text()
        value = "</script><img src=x>"
        html = page.render({"test": value}, self.scores, {}, meter)
        self.assertNotIn(value, html)
        self.assertIn(meter.strip(), html)
        self.assertIn("img-src 'self'", html)
        self.assertNotIn("http://", html)
        self.assertNotIn("https://", html)
        self.assertNotIn("/*camera*/null", html)
        self.assertIn('id="glint"', html)
        self.assertIn('id="point"', html)
        with self.assertRaises(ValueError):
            page.render({}, {"bad": float("nan")}, {}, meter)
        with (
            patch.object(Path, "read_text", return_value="/*meter*/"),
            self.assertRaisesRegex(ValueError, "template marker"),
        ):
            page.render({}, {}, {}, meter)


if __name__ == "__main__":
    unittest.main()
