"""Exercise the published video comparisons, including nonidentical legacy replays."""

import contextlib
import copy
import io
import json
import statistics
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
TABLE = ROOT / "measurements/evidence/temporal/perception-26.json"

with (
    patch.dict(sys.modules),
    patch.object(sys, "path", [str(ROOT / "spatial"), *sys.path]),
):
    sys.modules.pop("comparison", None)
    import video_pairs as video


class VideoEvidence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads(TABLE.read_bytes())
        cls.other = (
            json.loads((TABLE.parent / "continuous-26.json").read_bytes()),
            json.loads((TABLE.parent.parent / "spatial/slider-26.json").read_bytes()),
        )
        cls.groups = video.load(TABLE)

    def test_rendered_and_alternate_counts(self):
        items = self.groups
        original = video.load(TABLE, original_only=True)
        self.assertEqual(len(items), 72)
        self.assertEqual(sum(len(v) for c in items.values() for v in c.values()), 2376)
        affected = []
        for key, tests in items.items():
            for mode, arms in tests.items():
                difference = arms.keys() - original[key][mode].keys()
                if difference:
                    self.assertEqual(difference, {"full"})
                    self.assertEqual(key[2], "1280x720")
                    affected.append([*key, mode])
        self.assertEqual(sorted(affected), [r[:4] for r in self.data["full_retakes"]])
        self.assertEqual(len(affected), 13)
        with contextlib.redirect_stdout(io.StringIO()) as buf:
            video.report(original, "core", "full", ["gpu0"])
            video.report(original, "moved", "single", ["full"])
        self.assertIn("mixed gpu0 21/21", buf.getvalue())

    def test_cameras_and_modes(self):
        for group in ("core", "challenge", "moved", "pause"):
            for route in ("gpu0", "npu0"):
                for mode in (
                    ("raw", "rgss", "aa", "mixed")
                    if group in ("core", "challenge")
                    else ("raw", "rgss")
                ):
                    pairs = [
                        video.pair(t, mode, route, "full")
                        for k, t in self.groups.items()
                        if k[0] == group
                    ]
                    self.assertEqual(
                        len(pairs), {"moved": 16, "pause": 8}.get(group, 24)
                    )
                    deltas = [statistics.fmean(c) for c in zip(*pairs, strict=True)]
                    self.assertTrue(
                        all(x > 0 for x in deltas[3:6]), (group, route, mode)
                    )
        for route in ("gpu0", "npu0"):
            self.assertTrue(
                all(
                    video.pair(t, "mixed", route, "single")[3] < 0
                    for k, t in self.groups.items()
                    if k[0] == "core"
                )
            )

    def test_match_detail_preserves_nonmatches(self):
        for route, counts, delta in (
            ("gpu", (20, 21), -2.326),
            ("npu", (19, 18), -2.401),
        ):
            for mode, n in zip(("raw", "aa"), counts, strict=True):
                pairs = [
                    video.pair(t, mode, route, "previous20", True)
                    for k, t in self.groups.items()
                    if k[0] == "core"
                ]
                valid = [p for p in pairs if p is not None]
                self.assertEqual((len(valid), len(pairs)), (n, 24))
                self.assertLess(max(abs(p[2]) for p in valid), 1e-9)
                if mode == "raw":
                    self.assertAlmostEqual(
                        statistics.fmean(p[3] for p in valid), delta, places=3
                    )
        with self.assertRaises(ValueError):
            video.report(self.groups, "pause", "full", ["gpu"], True)

    def test_continuous_predecessor(self):
        items = video.load(TABLE, c9=True)
        self.assertEqual(sum(map(len, items.values())), 240)
        overlap = 0
        for tests in items.values():
            for arms in tests.values():
                self.assertIn("c9", arms)
                if "previous20" in arms:
                    overlap += 1
                    self.assertEqual(arms["c9"], arms["previous20"])
        self.assertEqual(overlap, 48)
        for route, image, motion, vmaf in (
            ("gpu0", -4.973, -11.345, -1.573),
            ("npu0", -7.264, -14.346, -1.730),
        ):
            pairs = [
                video.pair(t, "rgss", route, "c9")
                for k, t in items.items()
                if k[0] == "core"
            ]
            self.assertEqual(len(pairs), 24)
            self.assertTrue(all(p[0] < 0 and p[1] < 0 for p in pairs))
            for i, target in [(0, image), (1, motion), (3, vmaf)]:
                self.assertAlmostEqual(
                    statistics.fmean(p[i] for p in pairs), target, places=3
                )

    def test_c9_rejects_mismatches(self):
        extra = json.loads((TABLE.parent / "precursor-26.json").read_bytes())

        def check(change, message):
            bad = copy.deepcopy(extra)
            change(bad)
            with self.assertRaisesRegex(ValueError, message):
                video.add_c9(copy.deepcopy(self.groups), bad, self.data, *self.other)

        def bad_phase(d):
            row = next(r for r in d["rows"] if r["votes"])
            row["votes"][6] = 3  # Previous frame for the first motion score.

        def bad_output(d):
            row = next(
                r for r in d["rows"] if r["key"][0] == "core" and r["key"][3] == "raw"
            )
            row["scores"][-1] = "0" * 64

        check(lambda d: d.update(sharp=0), "wrong C9 profile")
        check(lambda d: d["rows"].pop(), "missing C9")
        check(lambda d: d["rows"][0].update(labels="0" * 64), "unpaired C9")
        check(bad_phase, "unverified C9 phase")
        check(bad_output, "slider disagreement")

    def test_incomplete_and_modified_scores(self):
        d = copy.deepcopy(self.data)
        d["cases"][1] = d["cases"][0]
        with self.assertRaisesRegex(ValueError, "unpaired tests"):
            video.join(d, *self.other)
        d = copy.deepcopy(self.data)
        d["full_retakes"].pop()
        with self.assertRaisesRegex(ValueError, "unexpected Full retakes"):
            video.join(d, *self.other)
        d = copy.deepcopy(self.data)
        d["cases"][0]["tests"]["aa"]["fsr"][0] = float("nan")
        with self.assertRaisesRegex(ValueError, "bad video scores"):
            video.join(d, *self.other)
        d = copy.deepcopy(self.data)
        d["fields"].reverse()
        with self.assertRaisesRegex(ValueError, "unknown score layout"):
            video.join(d, *self.other)
        d = copy.deepcopy(self.data)
        d["cases"][0]["tests"]["raw"].pop("gpu10")
        with self.assertRaisesRegex(ValueError, "incomplete"):
            video.join(d, *self.other)
        for name in ("full", "gpu", "npu_reference", "previous20", "fsr1"):
            with self.subTest(profile=name), self.assertRaises(ValueError):
                d = copy.deepcopy(self.data)
                d["cases"][0]["tests"]["raw"][name][-1] = "0" * 64
                video.join(d, *self.other)


if __name__ == "__main__":
    unittest.main()
