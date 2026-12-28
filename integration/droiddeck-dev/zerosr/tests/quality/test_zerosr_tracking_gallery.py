"""Link comparisons to the exact displayed histories and specialist controls."""

import copy
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from urllib.parse import parse_qs

try:
    import numpy as np
except ImportError:
    np = None

ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/temporal"

if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import tracking_gallery as g
        import tracking_models as models
    finally:
        sys.path.pop(0)


def payload(page):
    return json.loads(page.split("const library=", 1)[1].splitlines()[0])


@unittest.skipIf(np is None, "NumPy required")
class SpecialistPreview(unittest.TestCase):
    def test_origin_and_template(self):
        key = "acecloud2-640x360"
        item = {"title": "</script><a>", "streams": {role: {} for role in g.PREVIEW}}
        for origin in (
            "http://host/panel.html",
            "//host/panel.html",
            "https://host/?data",
            "https://u@host/panel.html",
            "https://host/panel.html#hud",
        ):
            with self.assertRaises(ValueError):
                g.render({key: item}, origin)
        page = g.render({key: item}, "https://host/panel.html")
        self.assertIn("img-src data:", page)
        self.assertIn((ROOT / "temporal_bench/tracking_error.js").read_text(), page)
        self.assertIn('id="readout" hidden', page)
        self.assertIn('value="fine-color"', page)
        self.assertNotIn("<script src", page)
        self.assertNotIn("@@", page)
        self.assertNotIn(item["title"], page)
        data = payload(page)
        self.assertEqual(data["clips"][key], item)
        link = parse_qs(data["bookmarks"]["wing"])
        self.assertEqual(
            [link[k] for k in ("f", "x", "y", "z")], [["16"], ["0.5"], ["0.5"], ["1"]]
        )
        self.assertNotIn("network", data["bookmarks"])
        self.assertNotIn('id="jump"', page)
        with self.assertRaises(ValueError):
            g.render({})

    def test_duplicates_keep_independent_sequences(self):
        a = {"images": ["one", "two", "two"]}
        b = {"images": ["two", "three", "one"]}
        data = {"window": {"streams": {"x": a, "y": b}}}
        scene = payload(g.render(data, "https://host/panel.html"))
        self.assertEqual(scene["images"], ["one", "two", "three"])
        for role, original in (("x", a), ("y", b)):
            seq = scene["clips"]["window"]["streams"][role]["images"]
            self.assertEqual([scene["images"][i] for i in seq], original["images"])
        self.assertEqual(a["images"][0], "one")
        with self.assertRaises(ValueError):
            g.build(None, None, "", compact=True)

    def test_webp_sequence_cannot_be_reordered(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            entries = [root / f"{i}.webp" for i in (14, 15)]
            for i, file in enumerate(entries):
                file.write_bytes(bytes([i]))
            digests = list(map(models.digest, entries))
            seq = models.sequence(digests)
            self.assertNotEqual(seq, models.sequence(digests[::-1]))
            models.check_files(root, ".", 2, seq)
            entries[1].write_bytes(b"a")
            with self.assertRaises(ValueError):
                models.check_files(root, ".", 2, seq)
            entries[1].unlink()
            entries[1].symlink_to(entries[0])
            with self.assertRaises(ValueError):
                models.check_files(root, ".", 2, models.sequence([digests[0]] * 2))
            with self.assertRaises(ValueError):
                models.sequence(["abc"])

    def test_independent_score_columns(self):
        a = {"error": [1, 2, 3, 0.67], "video": [97.0, 92.0, 43.0]}
        b = {"error": [2, 7, 2, 0.71], "video": [99.0, 93.0, 45.0]}
        np.testing.assert_allclose(
            models.difference(a, b), [-50.0, 50.0, -4.0, -1.0], rtol=0, atol=1e-10
        )


@unittest.skipIf(np is None, "NumPy required")
class SpecialistGallery(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.path = FILES / "tracking-models-27.json"
        cls.data = json.loads(cls.path.read_bytes())
        cls.archive, cls.locations, cls.repeats = models.audit(cls.data, FILES)
        cls.page = g.build(cls.path, None, "")
        cls.library = payload(cls.page)

    def test_all_routes_and_original_ledger(self):
        self.assertEqual(
            set(self.locations), {k + "-" + s for k in g.SCENES for s in models.SIZES}
        )
        self.assertEqual(set(self.locations), set(self.library["clips"]))
        self.assertEqual(len(self.locations), 24)
        self.assertEqual(len(g.LABELS), 24)
        self.assertEqual(len(self.data["nulls"]), 6)
        self.assertEqual(sum(x["n"] for x in self.library["clips"].values()), 848)
        self.assertIn("img-src 'self'", self.page)
        self.assertEqual(self.page.count("aria-current=" + '"page"'), 1)
        for key, streams in self.locations.items():
            scene = self.library["clips"][key]
            self.assertEqual(scene["first"], 14)
            self.assertEqual(set(streams), set(g.LABELS))
            for role, path in streams.items():
                trial = scene["streams"][role]
                self.assertEqual(trial["path"], path)
                self.assertIn(path, self.data["frames"])
                self.assertNotIn("images", trial)
                if role in {
                    g.GJ,
                    g.NJ,
                    g.AUTO,
                    g.RG,
                    g.RN,
                    "rgss-matched_gpu",
                    "rgss-matched_npu",
                }:
                    self.assertEqual(len(trial["phase"]), scene["n"] + 7)
                elif role != "truth":
                    self.assertFalse(trial["phase"])
        self.assertEqual(
            set(self.repeats),
            {
                "acecloud2-852x480/rgss-auto_full",
                "sky13pan-852x480/rgss-auto_full",
                "sky7walk-852x480/rgss-auto_full",
                "sky13pan-640x360/raw-single_gpu",
            },
        )
        self.assertEqual(len(self.data["frames"]), 517)
        files = sum(
            v["n"] * len(set(self.locations[k].values()))
            for k, v in self.library["clips"].items()
        )
        self.assertEqual(files, 18350)
        added = sum(
            v["n"] * sum("reuse" not in x for x in self.data["panels"][k].values())
            for k, v in self.library["clips"].items()
        )
        self.assertEqual(added, 7326)

    def test_quiet_reference_tiles_and_period_match_the_displayed_ratio(self):
        data = json.loads((FILES / "tracking-detail-27.json").read_bytes())
        self.assertIn('id="texture"', self.page)
        for k, clip in self.library["clips"].items():
            stats = data["rows"][k]
            self.assertEqual(
                (clip["quiet"], clip["pairs"]), (stats["quiet"], stats["pairs"])
            )
            period = "grid2" if k.endswith("640x360") else "grid3"
            fields = (period, "grain", "contrast", "change", "fine", "other")
            for role, picture in clip["streams"].items():
                if role == "truth":
                    self.assertEqual(picture["texture"], [0, 0, 1, 0, 0, 0])
                else:
                    results = g.detail.reduce_stats(self.archive[k], stats, role)
                    self.assertEqual(
                        picture["texture"], [round(results[f], 8) for f in fields]
                    )

    def test_presets_identify_real_frames(self):
        links = self.library["bookmarks"]
        self.assertEqual(set(links), set(g.marks()))
        for key, value in links.items():
            args = parse_qs(value)
            row = self.library["clips"][args["clip"][0]]
            self.assertIn(
                int(args["f"][0]), range(row["first"], row["first"] + row["n"]), key
            )
            for side in ("a", "b"):
                self.assertIn(args[side][0], row["streams"])
        hud = parse_qs(links["hud"])
        clip = self.library["clips"][hud["clip"][0]]
        index = int(hud["f"][0]) - 7
        votes = [clip["streams"][hud[k][0]]["phase"] for k in ("a", "b")]
        self.assertTrue(votes[0][index] != "0" and votes[1][index] == "0")
        self.assertEqual([sum(v != "0" for v in array) for array in votes], [14, 0])
        for key, (x, y, first) in g.PATCHES.items():
            scene = self.library["clips"][key]
            self.assertLessEqual(first + 8, scene["first"] + scene["n"])
            self.assertTrue(
                0 <= x <= scene["width"] - 160 and 0 <= y <= scene["height"] - 90
            )
            self.assertTrue(g.PREVIEW <= scene["streams"].keys())

    def test_network_and_complete_paths(self):
        for size, mode, route, source, expected in [
            ("640x360", "raw", "gpu", "network", [1.762, 0.808, 1.733, 0.520]),
            ("640x360", "raw", "npu", "Full network", [2.074, -0.341, 1.753, 0.744]),
            ("640x360", "rgss", "gpu", "network", [0.720, 1.440, 2.461, 0.615]),
            ("640x360", "rgss", "npu", "Full network", [0.828, 0.882, 2.469, 0.572]),
            ("640x360", "raw", "npu", "network", [-1.442, -11.399, -8.229, -1.481]),
            ("640x360", "rgss", "npu", "network", [-0.236, -3.358, -1.788, -0.350]),
            ("852x480", "raw", "gpu", "network", [-3.889, 2.033, 9.505, 2.926]),
            ("852x480", "raw", "npu", "Full network", [-3.501, 3.010, 10.493, 3.124]),
            ("852x480", "rgss", "gpu", "network", [-0.541, 2.167, 5.876, 1.317]),
            ("852x480", "rgss", "npu", "Full network", [-0.397, 2.321, 6.432, 1.367]),
            ("852x480", "rgss", "npu", "network", [0.085, 1.234, 3.745, 0.642]),
            ("640x360", "rgss", "gpu", "automatic", [-9.659, -5.877, 9.664, 4.052]),
            ("852x480", "rgss", "npu", "automatic", [-9.657, -6.200, 5.536, 2.571]),
            ("852x480", "rgss", "npu", "labelled", [-5.690, 0.330, 4.143, 1.431]),
            ("852x480", "rgss", "npu", "add jitter", [4.887, 13.379, 0.397, -2.7]),
            ("640x360", "raw", "npu", "predecessor", [-2.979, -12.234, -4.663, 0.226]),
        ]:
            rows = list(
                models.comparisons(self.data, self.archive, size, mode, route, source)
            )
            self.assertEqual(len(rows), 12)
            np.testing.assert_allclose(
                np.mean(rows, 0), expected, rtol=0, atol=0.000501
            )

    def test_changed_source_or_response_cannot_reuse_images(self):
        for field in (
            "input",
            "reply",
            "labels",
            "phase",
            "chain",
            "truth",
            "reuse",
            "output",
            "error",
            "video",
            "extra",
            "control",
        ):
            data = copy.deepcopy(self.data)
            trial = data["panels"]["acecloud2-852x480"][g.NJ]
            if field == "extra":
                data["frames"]["other"] = hashlib.sha256(b"foo").hexdigest()
            elif field == "control":
                data["nulls"].popitem()
            elif field in ("error", "video"):
                trial[field][0] = float("nan")
            elif field == "reuse":
                trial[field] = g.FULL
            else:
                trial[field] = "a" * 64
            with self.assertRaises(ValueError, msg=field):
                models.audit(data, FILES)


@unittest.skipIf(np is None, "NumPy required")
class ZeroPredictionPictures(unittest.TestCase):
    def test_compact_controls_keep_the_same_centres(self):
        for name, (left, top, _) in g.PATCHES.items():
            for compact in (False, True):
                for extras in (False, True):
                    x, y, right, bottom = g.preview_box(
                        name, compact=compact, controls=extras
                    )
                    expected = 160
                    if compact and name.startswith("sky13pan-"):
                        expected = 80
                    elif compact and extras:
                        expected = 128
                    self.assertEqual(right - x, expected)
                    self.assertEqual((bottom - y) * 16, expected * 9)
                    self.assertEqual((x + right) / 2, left + 80)
                    self.assertLessEqual(abs((y + bottom) / 2 - top - 45), 0.5)

    def test_display_includes_motion_predecessor(self):
        shown = np.arange(16 * 5 * 8 * 4, dtype=np.uint8).reshape(16, 5, 8, 4)
        meta = {"phase": "001", "sharp": 20}
        trial = dict(meta, output=hashlib.sha256(shown[13:]).hexdigest())
        shown[12] = 0
        g.neutral.exact(meta, shown, trial)
        with self.assertRaisesRegex(ValueError, "phase"):
            g.neutral.exact(dict(meta, phase="010"), shown, trial)
        for frame in (13, 14, 15):
            changed = shown.copy()
            changed[frame, 0, 0, 0] ^= 1
            with self.assertRaisesRegex(ValueError, "pixels"):
                g.neutral.exact(meta, changed, trial)

    def test_encode_only_scored_frames_without_pixel_changes(self):
        try:
            from PIL import Image, features
        except ImportError:
            self.skipTest("Pillow required")
        if not features.check("webp"):
            self.skipTest("WebP support required")
        shown = np.arange(16 * 5 * 8 * 4, dtype=np.uint8).reshape(16, 5, 8, 4)
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            dest = root / "neutral"
            dest.mkdir()
            key = g.neutral.encode(shown, dest)
            self.assertEqual(
                sorted(p.name for p in dest.iterdir()), ["14.webp", "15.webp"]
            )
            models.check_files(root, "neutral", 2, key)
            for i in (14, 15):
                with Image.open(dest / f"{i}.webp") as im:
                    np.testing.assert_array_equal(im, shown[i, ..., :3])
            with self.assertRaises(FileExistsError):
                g.neutral.encode(shown, dest)
            (dest / "14.webp").write_bytes((dest / "15.webp").read_bytes())
            with self.assertRaisesRegex(ValueError, "wrong display"):
                models.check_files(root, "neutral", 2, key)

    def test_ledger_scores_and_four_pairings(self):
        source = FILES / "tracking-models-27.json"
        data = payload(g.build(source, None, "", controls=True))
        ledger = json.loads((FILES / "tracking-control-frames-27.json").read_bytes())
        base = json.loads((FILES / g.neutral.LEDGER).read_bytes())
        self.assertEqual(set(data["bookmarks"]), set(g.marks(controls=True)))
        self.assertEqual(set(ledger["clips"]), set(data["clips"]))
        self.assertEqual(data["recipes"][-4:], list(map(list, g.CONTROL_PAIRS)))
        self.assertEqual(set(data["labels"]), set(g.LABELS) | set(g.CONTROL_LABELS))
        frames = 0
        for name, item in data["clips"].items():
            for mode in models.MODES:
                view = item["streams"][mode + "-neutral"]
                trial = base["clips"][name][mode]
                video = ledger["clips"][name][mode]["video"]
                self.assertEqual(
                    view["path"], f"panel/{item['scene']}/{item['size']}/{mode}-neutral"
                )
                self.assertEqual(view["phase"], trial["phase"])
                expected = [trial["error"][k] for k in (0, 2, 3)]
                np.testing.assert_allclose(
                    view["scores"], expected + video, atol=5e-9, rtol=0
                )
                self.assertEqual(len(view["texture"]), 6)
                frames += item["n"]
            for _, left, right in g.CONTROL_PAIRS:
                a, b = [item["streams"][role] for role in (left, right)]
                self.assertEqual(a["phase"], b["phase"])
                self.assertEqual(a["kind"], b["kind"])
                self.assertGreater(a["scores"][0], b["scores"][0])
        self.assertEqual(frames, 1696)

    def test_reject_different_replay_or_duplicate_sequence(self):
        ledger = json.loads((FILES / "tracking-control-frames-27.json").read_bytes())
        cases, _, _ = models.audit(
            json.loads((FILES / "tracking-models-27.json").read_bytes()), FILES
        )
        name = next(iter(cases))
        for key in ("output", "frames"):
            bad = copy.deepcopy(ledger)
            bad["clips"][name]["rgss"][key] = bad["clips"][name]["raw"][key]
            with self.assertRaises(ValueError, msg=key):
                g.neutral.audit(bad, FILES, cases)
        ledger["controls"] = "1" * 64
        with self.assertRaisesRegex(ValueError, "wrong parent"):
            g.neutral.audit(ledger, FILES, cases)


if __name__ == "__main__":
    unittest.main()
