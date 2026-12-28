"""A delayed ZeroSR readback has to match both the picture and the worker's source ID."""
import hashlib
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("readback", ROOT / "temporal_bench/readback.py")
readback = importlib.util.module_from_spec(spec)
with patch.object(sys, "path", [str(ROOT / "temporal_bench"), *sys.path]):
    spec.loader.exec_module(readback)


def example(npu=True, temporal=True):
    labels = list(range(4)) * 6
    rows, log = [], []
    for i in range(len(labels) + npu):
        locked = max(0, i - 7) if temporal else 0
        rows.append(f"{i} {i % 4} 0 {locked} 700" + (" 0 0 9.3" if locked else ""))
        log.append(f"rate {i} 615000000 {locked} {max(0, i - 1) if npu else i + 1}")
        if npu:
            log.append(f"answer {i} {i+9} {i} 2000 {i+10} {i+9}")
    if npu:
        log.append("reaped 1 status 0")
    return dict(labels=labels, trace="\n".join(rows), log="\n".join(log), temporal=temporal, npu=npu)


class ReadbackTest(unittest.TestCase):
    @unittest.skipUnless(importlib.util.find_spec("cv2"), "requires OpenCV and NumPy")
    def test_estimated_motion_follows_the_reference_only(self):
        import numpy as np
        with patch.object(sys, "path", [str(ROOT / "temporal_bench"), *sys.path]), patch.dict(sys.modules):
            import recorded
        rng = np.random.default_rng(21)
        texture = rng.integers(24, 210, size=(96, 128, 4), dtype=np.uint8)
        truth = np.stack([np.roll(texture, i, axis=1) for i in range(4)])
        score = recorded.estimated_change(truth, truth + 8, 14)
        self.assertEqual(score["tested"], 96 * 128 * 3 // 4)
        self.assertGreater(score["accepted"], .7 * score["tested"])
        self.assertEqual(score["rms"], 0)
        varying = truth.copy()
        varying[::2] += 10
        changed = recorded.estimated_change(truth, varying, 14)
        self.assertEqual(changed["correspondence"], score["correspondence"])
        self.assertEqual(changed["rms"], 10)
        stripe = np.tile([0, 20], 64).astype("u1")
        attached = np.stack([np.roll(stripe, i) for i in range(4)])
        moving = recorded.estimated_change(truth, truth + attached[:, None, :, None], 14)
        fixed = recorded.estimated_change(truth, truth + stripe[None, None, :, None], 14)
        self.assertEqual(moving["correspondence"], fixed["correspondence"])
        self.assertLess(moving["rms"], fixed["rms"] / 3)
        with self.assertRaisesRegex(ValueError, "predecessor"):
            recorded.estimated_change(truth, varying[1:], 14)
        blank = np.zeros_like(truth)
        blank[::2] = 255
        with self.assertRaisesRegex(ValueError, "no consistent"):
            recorded.estimated_change(blank, blank, 14)

    @unittest.skipUnless(importlib.util.find_spec("numpy"), "requires numpy")
    def test_recorded_odd_sizes_and_host_phase_audit(self):
        import numpy as np

        with patch.object(sys, "path", [str(ROOT / "temporal_bench"), *sys.path]), patch.dict(sys.modules):
            import recorded
        real = recorded.real
        with tempfile.TemporaryDirectory() as tmp, patch.multiple(real, W=9, H=8, SW=5, SH=5):
            folder = Path(tmp)
            source = folder / "in.rgba"
            burst = folder / "burst.txt"
            burst.write_text("# test\n" + "".join(f"{i} {i % 4} 0 0\n" for i in range(24)))
            high = np.random.default_rng(42).integers(0, 255, size=(24, 8, 9, 4), dtype="u1")
            high[..., 3] = 255
            high.tofile(source)
            direct, _ = real.inputs(folder, 1, True)
            phased, jitter = real.inputs(folder, 1, False)
            for size in ("7x5", "9x5", "7x8"):
                w, h = real.parse_size(size)
                a = real.one(direct[3], size=(w, h))
                b = real.one(phased[3], size=(w, h))
                self.assertEqual(a[0], high[3].tobytes())
                self.assertEqual(a[0], b[0])
                self.assertEqual(len(b[1]), 4 * w * h)
                self.assertNotEqual(a[1], b[1])
            for size in ("10x8", "9x8", "7x9", "7", "-1x5", "0x3", "5x5x5"):
                with self.assertRaises(ValueError):
                    real.parse_size(size)

            (folder / "size.txt").write_text("7x5\n")
            (folder / "labels.txt").write_text(jitter)
            (folder / "truth.rgba").write_bytes(high.tobytes())
            source.write_bytes(bytes(24 * 7 * 5 * 4))
            capture = folder / "capture"
            high.tofile(capture)
            trace = example(npu=False)["trace"]
            opts = {
                "trace": trace, "log": "Grid dispatches or matched responses: 24\n",
                "temporal": True, "host": True, "npu": False,
            }
            m = recorded.score(folder, capture, **opts)
            self.assertEqual(m["checks"]["backend"], "host")
            self.assertEqual(m["checks"]["verified"], 11)
            self.assertEqual(m["checks"]["scored"], 10)
            self.assertEqual((m["image_rms"], m["change_rms"], m["detail"]), (0, 0, 1))
            for corrupt in (
                {"size": (5, 7)}, {"tail": True}, {"npu": True}, {"log": ""},
                {"stock": True}, {"stock": True, "host": False},
                {"log": opts["log"] + "Grid dispatches or matched responses: 0\n"},
                {"trace": trace.replace("13 1 0 6 700 0 0", "13 1 0 6 700 0 1")},
                {"trace": trace.replace("21 1 0 14", "21 1 0 13")},
                {"trace": trace.replace("22 2 0 15", "21 2 0 15")},
            ):
                with self.assertRaises(ValueError):
                    recorded.score(folder, capture, **(opts | corrupt))
            rows = [line.split() for line in jitter.splitlines()]
            flat = "".join(f"{i} {p} 0 0\n" for i, p, *_ in rows)
            (folder / "labels.txt").write_text(flat)
            stock = {
                **opts, "stock": True, "temporal": False,
                "trace": "".join(f"{i} {p} 0 0 0\n" for i, p, *_ in rows),
                "log": "Grid dispatches or matched responses: 0\n",
            }
            out = recorded.score(folder, capture, **stock)
            self.assertEqual(out["checks"]["backend"], "host-stock")
            self.assertEqual(out["checks"]["locked"], 0)
            for corrupt in ({"stock": False}, {"log": opts["log"]}, {"log": ""}):
                with self.assertRaises(ValueError):
                    recorded.score(folder, capture, **(stock | corrupt))
            (folder / "labels.txt").write_text(jitter)
            capture.write_bytes(capture.read_bytes()[:-4])
            with self.assertRaisesRegex(ValueError, "incomplete host capture"):
                recorded.score(folder, capture, **opts)

    @unittest.skipUnless(importlib.util.find_spec("numpy"), "requires numpy")
    def test_recorded_crop_preserves_projection_and_exact_ratio(self):
        import numpy as np

        with patch.object(sys, "path", [str(ROOT / "temporal_bench"), *sys.path]), patch.dict(sys.modules):
            import recorded
        real = recorded.real
        self.assertEqual(real.dimensions((852, 480), real.parse_crop("1278x720")), (852, 480))
        for bad in ("0x2", "1279x720", "1282x720", "1278x719", "1278x722", "720", "10x2x3"):
            with self.assertRaises(ValueError):
                real.parse_crop(bad)
        for size in ((1278, 720), (1279, 719)):
            with self.assertRaises(ValueError):
                real.dimensions(size, (1278, 720))
        with tempfile.TemporaryDirectory() as tmp, patch.multiple(real, W=14, H=14):
            folder = Path(tmp)
            source = folder / "in.rgba"
            burst = folder / "burst.txt"
            burst.write_text("# test\n" + "".join(f"{i} {i % 4} 0.25 -0.125\n" for i in range(24)))
            np.random.default_rng(57).integers(0, 256, (24, 14, 14, 4), dtype="u1").tofile(source)
            jobs, labels = real.inputs(folder, 1, False)
            direct, _ = real.inputs(folder, 1, True)
            pairs = [real.one(job, size=(8, 6), crop=(12, 10)) for job in jobs]
            for job, (ref, seen) in zip(direct[:4], pairs):
                high = np.frombuffer(real.one(job, size=(8, 6))[0], "u1").reshape(14, 14, 4)
                self.assertEqual(ref, high[2:-2, 1:-1].tobytes())
                flat = real.one(job, size=(8, 6), crop=(12, 10))
                self.assertEqual(ref, flat[0])
                self.assertNotEqual(seen, flat[1])
            (folder / "size.txt").write_text("8x6\n")
            (folder / "crop.txt").write_text("12x10\n")
            (folder / "labels.txt").write_text(labels)
            target = b"".join(ref for ref, _ in pairs)
            (folder / "truth.rgba").write_bytes(target)
            source.write_bytes(b"".join(frame for _, frame in pairs))
            capture = folder / "capture"
            capture.write_bytes(target)
            opts = {
                "trace": example(npu=False)["trace"], "log": "Grid dispatches or matched responses: 24\n",
                "temporal": True, "npu": False,
            }
            score = recorded.score(folder, capture, host=True, **opts)
            self.assertEqual(score["crop"], [12, 10])
            self.assertEqual(score["image_rms"], 0)
            with self.assertRaisesRegex(ValueError, "host replay"):
                recorded.score(folder, capture, **opts)
            (folder / "crop.txt").write_text("14x10\n")
            with self.assertRaisesRegex(ValueError, "incomplete host"):
                recorded.score(folder, capture, host=True, **opts)

    def test_phase_corrections_compose_on_the_displayed_source(self):
        for worker in (True, False):
            for cpu in range(4):
                for shader in range(4):
                    data = example(worker)
                    data["trace"] = data["trace"].replace("700 0 0 ", f"700 {cpu} {shader} ")
                    if (cpu + shader) % 4:
                        with self.assertRaisesRegex(ValueError, "incorrect rotation"):
                            readback.check(**data)
                    else:
                        readback.check(**data)
        for pair in ("-1 1", "2 6"):
            with self.assertRaisesRegex(ValueError, "out of range"):
                readback.rotation(f"14 2 0 7 700 {pair} 1".split())

    @unittest.skipUnless(importlib.util.find_spec("numpy"), "requires numpy")
    def test_recorded_pair_has_one_truth_and_the_npu_drain_is_scored(self):
        import numpy as np

        with patch.object(sys, "path", [str(ROOT / "temporal_bench"), *sys.path]), patch.dict(sys.modules):
            import recorded
        real = recorded.real
        with tempfile.TemporaryDirectory() as tmp, patch.multiple(real, W=8, H=8, SW=5, SH=5):
            folder = Path(tmp)
            source, burst = folder / "in.rgba", folder / "burst.txt"
            burst.write_text("# test\n" + "".join(f"{i} {i % 4} -0.125 -0.375\n" for i in range(24)))
            high = np.random.default_rng(784).integers(0, 255, size=(24, 8, 8, 4), dtype="u1")
            high.tofile(source)
            direct, labels = real.inputs(folder, 1, True)
            phased, jitter = real.inputs(folder, 1, False)
            a, b = real.one(direct[2]), real.one(phased[2])
            self.assertEqual(a[0], b[0])
            self.assertNotEqual(a[1], b[1])
            self.assertEqual(labels.splitlines()[2], "2 2 0 0")
            self.assertEqual(jitter.splitlines()[2], "2 2 -0.375 0.125")
            with self.assertRaises(ValueError):
                real.inputs(folder, 0, True)
            (folder / "labels.txt").write_text(jitter)
            (folder / "truth.rgba").write_bytes(high.tobytes())
            source.write_bytes(bytes(24 * 5 * 5 * 4))
            with self.assertRaisesRegex(ValueError, "length"):
                real.inputs(folder, 1, False)
            kwargs = example()
            del kwargs["labels"]
            capture = folder / "out.rgba"
            frames = high[13:].copy()
            frames.tofile(capture)
            correct = recorded.score(folder, capture, tail=True, **kwargs)
            self.assertEqual(correct["image_rms"], 0)
            self.assertEqual(correct["change_rms"], 0)
            self.assertEqual(correct["detail"], 1)
            # The first submitted image is a placeholder. Source 23
            # appears on the drain submission and changes just one pair.
            full = np.concatenate([high[:1], high])
            full.tofile(capture)
            self.assertEqual(recorded.score(folder, capture, **kwargs), correct)
            full[-1, ..., :3] = 0
            full.tofile(capture)
            changed = recorded.score(folder, capture, **kwargs)
            self.assertGreater(changed["change_rms"], 0)
            self.assertEqual(changed["change_rms"], changed["image_rms"])
            (folder / "labels.txt").write_text(jitter.replace("2 2 -0.375", "2 2 -0.125"))
            with self.assertRaisesRegex(ValueError, "offset"):
                recorded.score(folder, capture, **kwargs)

    def test_steady_compares_all_corrected_pixels_including_drain_and_alpha(self):
        frame = bytes(range(48))
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            capture = folder / "out.rgba"
            (folder / "in.rgba").write_bytes(b"abcd" * 6)
            for worker in (False, True):
                data = example(worker, False)
                labels = data.pop("labels")
                data.pop("temporal")
                (folder / "labels.txt").write_text("".join(f"{i} {p} 0 0\n" for i, p in enumerate(labels)))
                for tail in (False, True):
                    kwargs = dict(data, size=(3, 2), output=(4, 3), tail=tail)
                    prefix = b"" if tail else bytes((13 + worker) * len(frame))
                    capture.write_bytes(prefix + frame * 11)
                    result = readback.steady(folder, capture, **kwargs)
                    self.assertEqual(result["frame_sha256"], hashlib.sha256(frame).hexdigest())
                    self.assertEqual(result["checks"]["verified"], 11)
                    with self.assertRaisesRegex(ValueError, "one input frame"):
                        readback.steady(folder, capture, **dict(kwargs, size=(3, 1)))
                    with self.assertRaisesRegex(ValueError, "missing correction"):
                        count = 14 if worker else 16
                        bad = data["log"].replace(f"rate 15 615000000 0 {count}",
                                                  f"rate 15 615000000 0 {count - 1}")
                        readback.steady(folder, capture, **dict(kwargs, log=bad))
                    capture.write_bytes(prefix + frame * 10 + frame[:-1] + b"0")
                    with self.assertRaisesRegex(ValueError, r"source 23 at \(3, 2\) channel 3"):
                        readback.steady(folder, capture, **kwargs)
                    capture.write_bytes(prefix + frame * 10)
                    with self.assertRaisesRegex(ValueError, "incomplete output"):
                        readback.steady(folder, capture, **kwargs)

    def test_accepts_all_four_paths(self):
        for worker in (False, True):
            for temporal in (False, True):
                got = readback.check(**example(worker, temporal))
                self.assertEqual(got["scored"], 10)
                self.assertEqual(got["verified"], 11)
                self.assertEqual(got["offset"], int(worker))
                self.assertEqual(got["htp_us"], 2000 if worker else None)

    def test_rejects_bad_source_even_for_predecessor_or_drain(self):
        for i in (14, 15, 24):
            for index in (2, 5, 6):
                with self.subTest(i=i, column=index):
                    data = example()
                    row = next(line for line in data["log"].splitlines() if line.startswith(f"answer {i} "))
                    parts = row.split()
                    parts[index] = str(int(parts[index]) - 1)
                    data["log"] = data["log"].replace(row, " ".join(parts))
                    with self.assertRaisesRegex(ValueError, "NPU source"):
                        readback.check(**data)

    def test_checks_more_than_total_correction_count(self):
        for key, bad, replacement in (
            ("log", "rate 17 615000000 10 16", "rate 17 615000000 10 15"),
            ("log", "rate 14", "rate 15"),
            ("log", "reaped 1 status 0", "reaped 1 status 1"),
            ("log", "reaped 1 status 0", "reaped 1 status 0\ninput 0 10"),
            ("trace", "14 2 0 7 700 0 0", "14 2 0 7 700 0 1"),
            ("trace", "19 3 0 12", "19 2 0 12"),
            ("trace", "20 0 0 13", "20 0 0 12"),
            ("trace", "24 0 0 17 700 0 0 9.3", ""),
        ):
            with self.subTest(bad=bad):
                data = example()
                self.assertIn(bad, data[key])
                data[key] = data[key].replace(bad, replacement)
                with self.assertRaises(ValueError):
                    readback.check(**data)

    def test_rejects_stalled_history_even_if_logs_agree(self):
        data = example(False)
        data["trace"] = data["trace"].replace("13 1 0 6", "13 1 0 5")
        data["log"] = data["log"].replace("rate 13 615000000 6", "rate 13 615000000 5")
        with self.assertRaisesRegex(ValueError, "lock"):
            readback.check(**data)

    def test_paced_warmup_invalidation_keeps_current_source_checks(self):
        data = example()
        lines = data["log"].splitlines()
        for i, line in enumerate(lines):
            if line.startswith("answer ") and int(line.split()[1]) >= 9:
                fields = line.split()
                for index in (2, 5, 6):
                    fields[index] = str(int(fields[index]) + 3)
                lines[i] = " ".join(fields)
        for i in range(25):
            lines.extend([f"input {i} {16700*i}", f"complete {i} {16700*i+3300}"])
        timed = dict(labels=[0, 1, 2, 3], trace=data["trace"], log="\n".join(lines), npu=True, count=25, warmup=10)
        report = readback.timing(**timed)
        self.assertEqual((report["verified"], report["interval_us"], report["fence_us"]), (15, 16700, 3300))
        with self.assertRaisesRegex(ValueError, "NPU source"):
            readback.timing(**dict(timed, warmup=9))
        with self.assertRaisesRegex(ValueError, "incomplete"):
            readback.timing(**dict(timed, count=26))
        with self.assertRaisesRegex(ValueError, "inconsistent"):
            readback.timing(**dict(timed, log=timed["log"].replace("complete 0 3300", "complete 0 20000")))

    def test_delivery_counts_only_matching_corrections(self):
        for temporal in (False, True):
            data = example(temporal=temporal)
            # A real worker completed, but the last frame missed its deadline.
            # Keep the old upload and the previous correction counter.
            lines = data["log"].splitlines()
            last_rate = next(i for i, row in enumerate(lines) if row.startswith("rate 24 "))
            lines[last_rate] = lines[last_rate].rsplit(" ", 1)[0] + " 22"
            lines[last_rate + 1] = "answer 24 32 24 2000 34 33"
            for i in range(25):
                lines += [f"input {i} {8300*i}", f"complete {i} {8300*i+3000}", f"overlap {i} {i+1} 1"]
            lines.append("timeline 25 failed 0")
            log = "\n".join(lines)
            kwargs = dict(labels=data["labels"], trace=data["trace"], log=log,
                          temporal=temporal, npu=True, count=25, warmup=10, overlap=True)
            got = readback.delivery(**kwargs)
            self.assertEqual((got["early"], got["signals"], got["matched"], got["misses"]), (15, 15, 14, [24]))
            self.assertEqual(got["completed"], 15)
            with self.assertRaisesRegex(ValueError, "missing correction"):
                readback.check([*data["labels"], 0], data["trace"], log, temporal=temporal,
                               npu=True, first=10, paced=True)
            for old, bad in [("answer 24 32", "answer 24 33"), ("answer 23 32", "answer 23 31"),
                             ("34 33", "34 32"), ("32 24 2000", "32 1 2000"), ("overlap 23 24", "overlap 23 23"),
                             ("overlap 22 23", "overlap 22 25"), ("timeline 25", "timeline 24"),
                             ("failed 0", "failed 1"), ("reaped 1", "reaped 0")]:
                with self.subTest(bad=bad), self.assertRaises(ValueError):
                    readback.delivery(**dict(kwargs, log=log.replace(old, bad)))
            with self.assertRaises(ValueError):
                readback.delivery(**dict(kwargs, overlap=False))
            if temporal:
                with self.assertRaisesRegex(ValueError, "rotation"):
                    trace = data["trace"].splitlines()
                    trace[-1] = trace[-1].replace("700 0 0", "700 1 0")
                    readback.delivery(**dict(kwargs, trace="\n".join(trace)))
