"""Check recorded sample coordinates independently of any particular reconstruction."""

import sys
import unittest
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

if np is not None:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "temporal_bench"))
    try:
        import camera_burst as burst
        import camera_samples as bench
        import camera_truth as reference
    finally:
        del sys.path[0]


@unittest.skipIf(np is None, "needs NumPy")
class CameraSamples(unittest.TestCase):
    def test_dispatch(self):
        log = "Grid dispatches or matched responses: 23\n"
        replies = "Replayed 23 aligned knot frames. Timings exclude inference.\n"
        burst.validate_dispatch(log, "gpu", True)
        burst.validate_dispatch(log + replies, "knot", True)
        burst.validate_dispatch(log.replace("23", "0"), "stock", False)
        for text, route in (
            (log + log, "gpu"),
            (log, "knot"),
            (log + replies, "gpu"),
            (log + replies, "feature"),
            (log.replace("23", "22"), "gpu"),
            (log.replace("23", "0"), "stock"),
        ):
            with self.assertRaises(ValueError):
                burst.validate_dispatch(text, route, True)

    def test_recording_and_locked_trace(self):
        stream = ["# 1280x720: recorded"]
        for i in range(32):
            p = (3 + i) % 4
            x, y = bench.JITTER[p]
            stream.append(f"{2033 + i} {p} {x} {y} 1 2 {1000 + i}")
        rows, phase = burst.ledger("\n".join(stream))
        self.assertEqual((len(rows), phase), (32, 3))
        for position, replacement in ((0, 9999), (1, 0), (2, 1), (3, -1), (5, 5)):
            bad = stream.copy()
            fields = bad[1].split()
            fields[position] = str(replacement)
            bad[1] = " ".join(fields)
            with self.assertRaises(ValueError):
                burst.ledger("\n".join(bad))
        for temporal in (False, True):
            labels = bench.replay_labels(phase, temporal)
            trace = []
            for i, line in enumerate(labels.splitlines()):
                f, p, _, _ = line.split()
                locks = max(i - 6, 0) if temporal else 0
                suffix = " 1 3 0.00" if locks else ""
                trace.append(f"{f} {p} 1 {locks} 80{suffix}")
            trace = "\n".join(trace)
            burst.validate_trace(trace, labels, temporal)
            with self.assertRaises(ValueError):
                burst.validate_trace(trace, labels, not temporal)
            with self.assertRaises(ValueError):
                burst.validate_trace(trace.split("\n", 1)[1], labels, temporal)
            if temporal:
                with self.assertRaises(ValueError):
                    burst.validate_trace(trace.replace("1 3 0.00", "1 2 0.00"), labels, True)

    def test_ledger(self):
        for phase in range(4):
            for temporal in (True, False):
                rows = bench.replay_labels(phase, temporal).splitlines()
                self.assertEqual(len(rows), 23)
                for i, row in enumerate(rows):
                    k, p, x, y = row.split()
                    self.assertEqual(int(p), (phase + i) % 4)
                    if temporal:
                        self.assertEqual(int(k) % 4, int(p))
                    self.assertEqual(
                        (float(x), float(y)), tuple(bench.JITTER[int(p)]) if temporal else (0, 0)
                    )
        with self.assertRaises(ValueError):
            bench.replay_labels(-1, True)

    def test_analytic_reprojection(self):
        # A bilinear surface has a closed form between any four samples.
        # The two output axes have different scales and a cropped origin.
        phase = 3
        w, h = 79, 65
        out = (143, 113)
        ox, oy = -8, -6

        def picture(x, y, offset):
            u = x - offset[0]
            v = y - offset[1]
            return (50 + u * 0.61 + v * 0.85 + u * v * 0.012).astype("f4")

        sy, sx = np.mgrid[:48, :64]
        raw = np.stack([picture(sx, sy, bench.JITTER[(i + phase) % 4]) for i in range(24)])
        mask = (sx + 4 * sy) % 7 == 0
        y, x = np.mgrid[: out[1], : out[0]]
        x = (x + 0.5) * w / out[0] - 0.5 + ox
        y = (y + 0.5) * h / out[1] - 0.5 + oy
        for accumulated in (True, False):
            frames = [
                picture(x, y, (0, 0) if accumulated else bench.JITTER[(phase + i) % 4])
                for i in range(15, 23)
            ]

            def score(lock, values=frames):
                return bench.measure(iter(values), raw, 15, (w, h), (ox, oy), mask, phase, lock)

            record = score(accumulated)
            self.assertEqual(record["repeat"], 0)
            self.assertEqual(record["points"], int(mask.sum()))
            self.assertGreater(record["copy"], 0.3)
            for f in ("next", "hold", "current", "change", "cycle"):
                self.assertLess(record["bilinear"][f], 0.00004)
                self.assertLess(record["lanczos"][f], 0.04)
            self.assertAlmostEqual(record["bilinear"]["contrast"], 1, places=5)
            self.assertGreater(score(not accumulated)["bilinear"]["next"], 0.2)
            with self.assertRaises(ValueError):
                score(accumulated, frames[:-1])
            with self.assertRaises(ValueError):
                score(accumulated, [*frames, frames[0]])

    def test_input_only_selection(self):
        y, x = np.mgrid[:96, :112]

        def scene(phase):
            dx, dy = bench.JITTER[phase]
            return (128 + 48 * np.sin(0.62 * (x - dx)) + 52 * np.cos(0.73 * (y - dy))).astype("f4")

        raw = np.stack([scene((i + 2) % 4) for i in range(32)])
        start, mask = bench.window(raw, 2)
        self.assertEqual(start, 0)
        self.assertTrue(mask[2:-2, 2:-2].all())
        self.assertFalse(mask[:2].any())
        self.assertFalse(bench.tiles(raw[:24], 1).any())
        self.assertFalse(bench.tiles(np.repeat(raw[:1], 24, 0), 2).any())
        moved = raw[:24].copy()
        moved[16:, 24:32, 40:48] += 6
        self.assertFalse(bench.tiles(moved, 2)[3, 5])
        moved = raw[:24].copy()
        moved[-1, 24:32, 40:48] += 12
        self.assertFalse(bench.tiles(moved, 2)[3, 5])

    def test_sampler_limits(self):
        for method in bench.METHODS:
            with self.assertRaisesRegex(ValueError, "boundary"):
                bench.sample(
                    np.zeros((8, 8)),
                    (8, 8),
                    (np.arange(8), np.arange(8)),
                    (0, 0),
                    (0.25, 0.25),
                    True,
                    method,
                )
        with self.assertRaisesRegex(ValueError, "method"):
            bench.sample(
                np.zeros((8, 8)), (8, 8), (np.arange(8), np.arange(8)), (0, 0), (0.25, 0.25), True, "bad"
            )
        with self.assertRaisesRegex(ValueError, "phase contrast"):
            bench.measure([], np.zeros((24, 8, 8)), 15, (8, 8), (0, 0), np.ones((8, 8), bool), 0, True)

    def test_reprojection_can_favour_the_wrong_reference(self):
        def scene(x, y, dx=0.0, dy=0.0):
            return (128 + 48 * np.sin(0.62 * (x - dx)) + 52 * np.cos(0.73 * (y - dy))).astype("f4")

        y, x = np.mgrid[:72, :96]
        # A camera can attenuate contrast even if the high resolution target is sharp.
        low = 0.6 * np.stack([scene(x, y, *d) for d in bench.JITTER]) + 0.4 * 128
        y, x = np.mgrid[:144, :192] / 2 - 0.25
        world = np.stack([scene(x, y, *d) for d in bench.JITTER])
        centre = scene(x, y)
        for temporal in (False, True):
            perfect = (
                np.repeat(centre[None], 4, axis=0) if temporal else np.concatenate([world, centre[None]])
            )

            def evaluate(v, temporal=temporal):
                return reference.calibration(low, v, world, centre, temporal)

            exact = evaluate(perfect)
            smooth = evaluate(0.6 * perfect + 0.4 * 128)
            self.assertEqual(exact["image"], 0)
            self.assertEqual(exact["masked"], 0)
            self.assertGreater(smooth["image"], 10)
            self.assertLess(smooth["lanczos"]["next"], exact["lanczos"]["next"])
            self.assertEqual("plain" in exact, not temporal)
            with self.assertRaises(ValueError):
                evaluate(perfect[:-1])
