"""Motion bins, sample isolation and denominator checks for clip_midpoints."""
import hashlib
import importlib.util
import unittest
from unittest.mock import patch

import numpy as np

if __package__:
    from . import clip_midpoints as mid
else:
    import clip_midpoints as mid


class Midpoint(unittest.TestCase):
    def test_bins(self):
        for value, label in ((0, "near_static"), (.499, "near_static"), (.5, "slow"),
                             (4, "slow"), (4.1, "gentle"), (16, "gentle"),
                             (16.1, "moderate"), (32, "moderate"), (32.1, "fast")):
            self.assertEqual(mid.classify(144, 6, value, 40, 1, 1, 0, 0)["speed"], label)
        self.assertEqual(mid.classify(144, 6, 3, 35, .59, 1, 0, 0)["kind"], "mixed")
        self.assertEqual(mid.classify(144, 6, 3, 35, .6, 1, 0, 0)["kind"], "pan")
        self.assertEqual(mid.classify(144, 6, 0, 4, .8, .1, 0, 0)["kind"], "local")
        self.assertEqual(mid.classify(144, 6, 0, 1, .8, .1, 0, 0)["kind"], "still")
        for n, cells in ((143, 6), (144, 5), (0, 0)):
            self.assertEqual(mid.classify(n, cells, 0, 0, 0, 0, 0, 0)["speed"], "uncertain")
        for value in (-1, 3, float("nan"), float("inf")):
            with self.assertRaises(ValueError):
                mid.classify(144, 6, value, 2, 1, 1, 0, 0)

    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV")
    def test_translation(self):
        # Horizontal and vertical shifts, in units of 1/640 frame width.
        source = np.random.default_rng(651).integers(0, 255, (360, 640), dtype="u1")
        for dx, dy, kind in [(0, 0, "near_static"), (1, 0, "slow"), (-4, 2, "gentle"),
                             (13, 0, "moderate"), (19, 0, "fast")]:
            p = mid.motion(source, np.roll(source, (dy, dx), axis=(0, 1)))
            self.assertEqual(p["speed"], kind)
            self.assertAlmostEqual(p["dx"], 2*dx, delta=.2)
            self.assertAlmostEqual(p["dy"], 2*dy, delta=.2)
        self.assertEqual(mid.motion(0*source, 0*source)["kind"], "uncertain")

    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV")
    def test_baselines(self):
        # Half-up rounding matches the worker. Ignore alpha, count a 64
        # in any channel once and exercise the upper end without overflow.
        a = np.array([[[0, 128, 191, 0], [255, 254, 255, 0]]], dtype="u1")
        b = np.array([[[127, 0, 63, 255], [255, 255, 254, 128]]], dtype="u1")
        truth = np.array([[[64, 64, 127, 155], [255, 255, 255, 255]]], dtype="u1")
        self.assertEqual(mid.baselines(a, b, truth), dict(
            abs_pair=385, abs_hold=193, abs_next=192, abs_blend=0,
            severe_hold=1, severe_next=1, severe_blend=0))
        # Coincident endpoints can still conceal a different midpoint.
        self.assertEqual(mid.baselines(a, a, truth)["abs_blend"], 193)
        self.assertEqual(mid.baselines(b, a, b)["abs_hold"], 0)
        self.assertEqual(mid.baselines(truth, a, a)["abs_hold"], 193)
        self.assertEqual(mid.baselines(a, b, a)["abs_next"], 385)
        close = np.array([[[63, 63, 63, 255]]], dtype="u1")
        far = np.array([[[0, 0, 64, 255]]], dtype="u1")
        check = mid.baselines(close, far, np.zeros_like(close))
        self.assertEqual((check["severe_hold"], check["severe_next"]), (0, 1))

    @patch.object(mid, "baselines", return_value={})
    def test_midpoint_is_hidden_and_hashed(self, costs):
        size = 1280*720*4
        even, odd = b"a"*size, b"b"*size

        def run(alt, suffix=b""):
            frames = iter([even if i % 2 == 0 else alt for i in range(13)] + [suffix])

            class Stream:
                def read(self, count):
                    return next(frames)

            return mid.measure(Stream(), 720, [7], 13, digest.hexdigest())

        digest = hashlib.sha256()
        for i in range(13):
            digest.update(even if i % 2 == 0 else odd)

        def plane(x):
            self.assertEqual(int(x[0, 0, 0]), ord("a"))
            return 1

        with patch.object(mid, "plane", plane), patch.object(mid, "motion", return_value={}) as check:
            self.assertEqual(list(run(odd)), list(range(7, 19, 2)))
            self.assertEqual(check.call_count, 6)
            self.assertEqual(costs.call_count, 6)
            self.assertEqual([int(x[0, 0, 0]) for x in costs.call_args.args], [97, 97, 98])
            with self.assertRaisesRegex(ValueError, "different decoded frames"):
                run(even)
            with self.assertRaisesRegex(ValueError, "surplus"):
                run(odd, b"x")
            with self.assertRaisesRegex(ValueError, "short"):
                run(odd[:-1])

    def test_displayed_prefix(self):
        from tempfile import TemporaryDirectory

        size = 1280*720*4
        raw = bytes(size*5)
        settings = dict(height=720, frames=4, gap=2, input_sha256=hashlib.sha256(raw).hexdigest())
        with TemporaryDirectory() as tmp, patch.object(mid.chain, "read", return_value=(settings, ())), \
                patch.object(mid, "plane"), patch.object(mid, "motion", return_value={}), \
                patch.object(mid, "baselines", return_value={}), patch.object(mid, "scored", return_value=[]):
            source = mid.Path(tmp)/"sample.rgba"
            source.write_bytes(raw + b"x"*size)
            self.assertEqual(mid.compare(source, None), dict(settings, pairs=[]))
            source.write_bytes(raw[:-1] + b"y")
            with self.assertRaisesRegex(ValueError, "different decoded frames"):
                mid.compare(source, None)
            settings["gap"] = 4
            with self.assertRaisesRegex(ValueError, "gap 2"):
                mid.compare(source, None)

    def test_pair_identity(self):
        def example(frame, mode, cost):
            row = dict.fromkeys(mid.chain.FIELDS, "0")
            row.update(frame=str(frame), gap="2", phase="1", mode=str(mode), abs=str(cost))
            return row

        before = [example(1, 65, 10), example(3, 65, 20)]
        after = [example(3, 66, 25), example(1, 66, 10)]
        after[0].update(cut="1", changed="1")
        after.append(dict(after[0], gap="4", phase="3"))
        frames = {1: dict(kind="pan"), 3: dict(kind="mixed")}
        a, b = mid.scored((before, after), frames, 720)
        self.assertEqual((a["mae_before"], a["changed"]), (a["mae_after"], 0))
        self.assertEqual((b["abs_before"], b["abs_after"], b["path_after"]), (20, 25, "cut"))
        for values in (before[1:], before+before, before+[example(4, 65, 1)],
                       [before[0], dict(before[1], phase="2")]):
            with self.assertRaises(ValueError):
                list(mid.scored((values, after), frames, 720))


if __name__ == "__main__":
    unittest.main()
