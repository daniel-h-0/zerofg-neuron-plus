"""Check the registered game clips, fixed controls and lossless private previews."""

import copy
import hashlib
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

ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/temporal"

if np is not None:
    sys.path.insert(0, str(ROOT / "temporal_bench"))
    try:
        import game_trial as game
        import game_view as view
    finally:
        sys.path.pop(0)


@unittest.skipIf(np is None, "NumPy required")
class RegisteredGames(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cases, cls.history, cls.detail, cls.scores, _, _ = game.context(FILES)
        cls.reference = game.surfaces(FILES)

    def control(self, key, route):
        mode = route.split("-", 1)[0]
        case, history, stats = self.cases[key], self.history[key], self.detail[key]
        base = self.reference[key]
        item = history[route]
        chroma = base[1]
        return {
            **{
                k: item[k]
                for k in (
                    "output",
                    "labels",
                    "input",
                    "truth",
                    "reply",
                    "error",
                    "phase",
                    "video",
                )
            },
            "sharp": 0 if mode == "raw" else 20,
            "patch": list(game.gallery.PATCHES.get(key, (0, 0, game.models.FIRST))),
            "sums": stats["routes"][route],
            "padded": case[mode]["padded"],
            "motion": case["motion"],
            "surface": base[0][route],
            "colour": {
                **{k: chroma[k] for k in ("tiles", "pairs", "signal")},
                "sums": chroma["routes"][route],
            },
            "rgb": "d" * 64,
            "full_frame": "f" * 64,
        }

    def test_both_shutters_and_all_reference_regions(self):
        self.assertEqual(len(self.reference), 24)
        for key in game.gallery.PATCHES:
            for route in (
                "raw-matched_gpu",
                "rgss-matched_gpu",
                "raw-single_npu_reference",
                "rgss-r7_npu_reference",
            ):
                name = "npu" if route.endswith("_reference") else "matched"
                mode = route.split("-", 1)[0]
                sample = self.control(key, route)
                results = game.validate(
                    self.cases[key],
                    self.history[key],
                    self.detail[key],
                    mode,
                    name,
                    sample,
                    self.reference[key],
                )
                self.assertEqual(results["colour"], self.reference[key][2][route])
                self.assertEqual(results["surface"], self.reference[key][0][route])
                got = view.stream(
                    1, mode + "-" + name, sample, results, self.cases[key]["size"]
                )
                self.assertEqual(
                    got["persistent"][:2],
                    [sample["surface"][i] for i in ("excess", "windows")],
                )
                self.assertEqual(got["colour"][1], round(results["colour"]["grain"], 8))
                self.assertEqual(
                    got["scores"][:3], [round(sample["error"][i], 8) for i in (0, 2, 3)]
                )
                self.assertEqual(
                    got["texture"][0],
                    round(results["grid3" if key.endswith("480") else "grid2"], 8),
                )

    def test_all_windows_and_both_modes_are_bound_to_the_scale_comparison(self):
        # In-memory fixture only. Borrow existing measurements and assign
        # distinct test stream identities to each slot.
        meta = {
            "files": {k: game.bank.sha(["test", k]) for k in game.BINS},
            "weights": {k: game.bank.sha(["header", k]) for k in game.ROUTES[1:]},
            "detail": game.models.digest(FILES / game.BASE),
            "colour": game.models.digest(FILES / game.COLOUR),
            "surface": game.models.digest(FILES / game.VISIBLE),
        }
        clips = {}
        for key in self.cases:
            group = clips[key] = {}
            for mode in game.models.MODES:
                prefix = "single" if mode == "raw" else "r7"
                for name in game.ROUTES:
                    role = (
                        "matched_gpu"
                        if name == "matched"
                        else prefix
                        + ("_npu_reference" if name.endswith("npu") else "_gpu")
                    )
                    tag = mode + "-" + name
                    row = group[tag] = self.control(key, mode + "-" + role)
                    row["output"] = game.bank.sha(["test", key, tag])
                    if name == "trial_npu":
                        row["reply"] = game.bank.sha(["reply", key, mode])
        data = {"meta": meta, "clips": clips}
        ref = {**meta, "meta": {"pilot": False}}
        with patch.object(game.bank, "validate"):
            rows = game.audit(data, FILES, reference=ref)
            for k, row in rows.items():
                self.assertEqual(set(row), set(view.LABELS) - {"truth"})
                for mode in game.models.MODES:
                    terms = game.levels.compare(
                        row[mode + "-trial_gpu"],
                        row[game.LINK[mode]],
                        self.cases[k]["size"],
                    )
                    self.assertTrue(np.isfinite(terms).all())
            for change in [
                {"meta": {"pilot": True}},
                {"weights": dict(meta["weights"], npu="c" * 64)},
                {"files": dict(meta["files"], trial="d" * 64)},
            ]:
                with self.assertRaisesRegex(ValueError, "different models"):
                    game.audit(data, FILES, reference={**ref, **change})
        case = next(iter(clips.values()))
        for change in [
            {"patch": [100, 100, 15]},
            {"output": case["raw-matched"]["output"]},
            {"reply": case["rgss-trial_npu"]["reply"]},
        ]:
            with (
                patch.dict(case["raw-trial_npu"], change),
                self.assertRaises(ValueError),
            ):
                game.audit(data, FILES)
        case.pop("rgss-npu")
        with self.assertRaisesRegex(ValueError, "missing replay"):
            game.audit(data, FILES)

    def test_invalid_masks_locks_and_replies(self):
        key = "sky13pan-852x480"
        item = self.control(key, "rgss-r7_npu_reference")

        def check(row, name="npu"):
            game.validate(
                self.cases[key],
                self.history[key],
                self.detail[key],
                "rgss",
                name,
                row,
                self.reference[key],
            )

        check(item)
        for changes in [
            {"sharp": 0},
            {"sharp": 20.0},
            {"phase": "wrong"},
            {"motion": "e" * 64},
            {"labels": "1" * 64},
            {"padded": "1" * 64},
            {"input": "1" * 64},
            {"output": "bad"},
            {"rgb": ""},
            {"reply": "c" * 64},
            {"patch": [0, 0, 14]},
            {"patch": [524, 392, 14.0]},
            {"video": [15, 14, False]},
            {"error": [1.0] * 4},
            {"sums": [1.0] * 10},
        ]:
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                check({**item, **changes})
        for name in ["gpu", "trial_npu"]:
            with self.assertRaises(ValueError):
                check(item, name)
        for section, name in (
            ("colour", "signal"),
            ("colour", "pairs"),
            ("colour", "tiles"),
            ("surface", "grid"),
            ("surface", "windows"),
        ):
            altered = copy.deepcopy(item)
            altered[section][name] += 1
            with (
                self.subTest(section=section, name=name),
                self.assertRaises(ValueError),
            ):
                check(altered)
        altered = copy.deepcopy(item)
        altered["surface"]["bands"][1][1] += 1
        with self.assertRaises(ValueError):
            check(altered)
        altered = copy.deepcopy(item)
        altered["colour"]["sums"][2] = 1e43
        with self.assertRaises(ValueError):
            check(altered)

    def test_isolate_luma_and_colour_grids(self):
        n = game.models.FIRST + 7
        scene = {"size": game.models.SIZES[0], "rgss": {"corrected": n}}
        w = game.detail.TILE
        ref = np.full((n, 2 * w, 3 * w, 4), 100, dtype="u1")
        img = ref.copy()
        img[:, ::2, ::2, :3] = [108, 108, 108]
        luma = game.character(scene, ref, img)
        grid = luma["surface"]
        self.assertGreater(grid["grid"], 0)
        self.assertGreater(grid["windows"], 0)
        self.assertEqual(grid["excess"], grid["windows"])
        self.assertFalse(any(luma["colour"]["sums"]))
        img[:, ::2, ::2, :3] = [108, 100, 92]
        colour = game.character(scene, ref, img)
        self.assertEqual(colour["surface"], game.character(scene, ref, ref)["surface"])
        sums = dict(zip(game.colour.SUMS, colour["colour"]["sums"], strict=True))
        self.assertGreater(sums["grid"], 0)
        self.assertGreater(sums["grain"], 0)
        self.assertEqual(sums["change"], 0)

    def test_local_crop_follows_the_target(self):
        scene = next(k for k in self.cases if k not in game.gallery.PATCHES)
        src = np.zeros((40, 720, 1280, 4), "u1")
        patch = game.choose(scene, src)
        self.assertEqual(patch[2], 23)
        src[27, 330:410, 344:421:2, 0] = 200
        a = game.choose(scene, src)
        self.assertNotEqual(a, patch)
        view1 = game.excerpt(src, a)
        self.assertEqual(view1.shape, (8, 90, 160, 3))
        self.assertTrue(view1.any())
        with self.assertRaises(ValueError):
            game.excerpt(src, [1, 2, 33])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "view.rgb"
            view1.tofile(path)
            sha = hashlib.sha256(view1).hexdigest()
            self.assertTrue(np.array_equal(view1, game.read(path, sha)))
            path.write_bytes(path.read_bytes()[1:] + b"!")
            with self.assertRaises(ValueError):
                game.read(path, sha)


@unittest.skipIf(np is None, "NumPy required")
class GamePreview(unittest.TestCase):
    def test_all_routes_and_channels(self):
        rng = np.random.default_rng(543267)
        shape = (16, 9)
        rgb = rng.integers(0, 256, (13, 8, 16, 20, 3), dtype="u1")
        data = view.codec.pack(rgb, shape)
        self.assertEqual(len(data), 8)
        for i, code in enumerate(data):
            raw = view.codec.unpack(code, shape)
            np.testing.assert_array_equal(raw, rgb[:, i, 3:12, 2:18])
        for invalid in [rgb[:12], rgb[:, :7], rgb[..., 0:2], rgb.astype(float)]:
            with self.assertRaises(ValueError):
                view.codec.pack(invalid, shape)
        with self.assertRaises(ValueError):
            view.codec.pack(rgb, (21, 12))
        self.assertEqual(len(view.LABELS), 13)
        self.assertEqual(len(view.PAIRS), 16)
        for _, a, b in view.PAIRS:
            self.assertIn(a, view.LABELS)
            self.assertIn(b, view.LABELS)

    def test_safe_embedded_preview(self):
        data = {k: {"title": "</script><b>"} for k in game.gallery.PATCHES}
        for origin in (
            "http://host/clips.html",
            "https://host/clips.html?k",
            "https://u@host/clips.html",
            "https://host/clips.html#hud",
            "https://host/other.html",
        ):
            with self.assertRaises(ValueError):
                view.page(data, "only-test", origin)
        local = view.page(data, "only-test", "https://host/clips.html")
        self.assertIn("img-src 'none'", local)
        self.assertNotIn("</script><b>", local)
        self.assertNotIn("<script src", local)
        self.assertNotIn("@@", local)
        self.assertNotIn('href="original.html"', local)
        self.assertIn('id="colour"', local)
        body = json.loads(local.split("const library=", 1)[1].splitlines()[0])
        self.assertEqual(body["ledger"], "only-test")
        self.assertEqual(body["clips"], data)
        self.assertEqual(set(body["bookmarks"]), set(view.MARKS))
        self.assertEqual(body["parents"], list(view.codec.PARENTS))
        served = view.page(data, "only-test")
        self.assertIn('aria-current="page" href="clips.html"', served)
        self.assertIn('href="ratios.html"', served)
