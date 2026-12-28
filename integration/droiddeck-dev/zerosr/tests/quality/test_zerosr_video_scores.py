"""Audit the video score range, metric aggregation and alignment without a decoder."""

import importlib.util
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

PATH = (
    Path(__file__).resolve().parents[2]
    / "temporal_bench/video_scores.py"
)
SPEC = importlib.util.spec_from_file_location("video_scores", PATH)
video = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(video)


def metrics():
    return {
        "version": "stub",
        "frames": [
            {"frameNum": i, "metrics": {"plain": 70 + i, "neg": 68 + i}}
            for i in range(2)
        ],
        "pooled_metrics": {"plain": {"mean": 70.5}, "neg": {"mean": 68.5}},
    }


TEXT = """n:    1  XPSNR y: 30.0  XPSNR u: 35.0  XPSNR v: 34.2
n:    2  XPSNR y: 33.0  XPSNR u: 34.0  XPSNR v: 34.2

XPSNR average, 2 frames  y: 31.25  u: 34.47  v: 34.20  (minimum: 31.25)
"""


class VideoScores(unittest.TestCase):
    def test_pooled_readings(self):
        self.assertEqual(
            video.parse(metrics(), TEXT, 2),
            {
                "vmaf": 70.5,
                "vmaf_neg": 68.5,
                "xpsnr_y": 31.25,
                "xpsnr_u": 34.47,
                "xpsnr_v": 34.2,
            },
        )

    def test_missing_or_inconsistent_readings(self):
        for text in (
            TEXT.replace("n:    2", "n:    3"),
            TEXT.replace("2 frames", "3 frames"),
            TEXT.replace("v: 34.20", "v: inf"),
            TEXT.split("average")[0],
        ):
            with self.assertRaises(ValueError):
                video.parse(metrics(), text, 2)
        for name, value in (("plain", 71), ("neg", float("nan"))):
            doc = metrics()
            doc["pooled_metrics"][name]["mean"] = value
            with self.assertRaises(ValueError):
                video.parse(doc, TEXT, 2)
        doc = metrics()
        doc["frames"].reverse()
        with self.assertRaises(ValueError):
            video.parse(doc, TEXT, 2)

    def test_full_or_tail_hashes_precede_measurement(self):
        with (
            tempfile.TemporaryDirectory() as tmp,
            patch.object(video.subprocess, "run") as run,
        ):
            ref = Path(tmp) / "ref"
            show = Path(tmp) / "shown"
            frame = 320 * 180 * 4
            ref.write_bytes(bytes(frame * 5))

            def fake(args, *, cwd, **kwargs):
                (Path(cwd) / "metrics.json").write_text(json.dumps(metrics()))
                (Path(cwd) / "xscores.log").write_text(TEXT)
                self.assertIn(
                    "version=vmaf_v0.6.1neg", args[args.index("-filter_complex") + 1]
                )
                self.assertEqual(
                    [args[i + 1] for i, flag in enumerate(args) if flag == "-i"],
                    [str(show.resolve()), str(ref.resolve())],
                )
                skips = [
                    int(args[i + 1])
                    for i, flag in enumerate(args)
                    if flag == "-skip_initial_bytes"
                ]
                self.assertEqual(skips, [frame * (1 if tail else 3), frame * 3])
                return video.subprocess.CompletedProcess(args, 0)

            run.side_effect = fake
            for tail in (False, True):
                show.write_bytes(b"A" * frame * (3 if tail else 5))
                hashes = {
                    "truth_sha256": video.digest(ref),
                    "output_sha256": video.digest(show),
                }
                args = (ref, show, 320, 180, 30)
                result = video.score(*args, first=3, tail=tail, **hashes)
                self.assertEqual(result["frames"], 2)
                with self.assertRaises(ValueError):
                    video.score(*args, first=3, tail=not tail, **hashes)
                for key in hashes:
                    with self.assertRaises(ValueError):
                        video.score(
                            *args, first=3, tail=tail, **{**hashes, key: "0" * 64}
                        )
            self.assertEqual(run.call_count, 2)
