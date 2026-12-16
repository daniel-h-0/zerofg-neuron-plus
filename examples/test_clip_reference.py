"""Check source and timestamp isolation before classifying a capture."""
import io
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from contextlib import contextmanager
import unittest
from unittest.mock import patch

import numpy as np

if __package__:
    from . import clip_reference as ref
else:
    import clip_reference as ref


class Reference(unittest.TestCase):
    @patch.object(ref.subprocess, "check_output")
    def test_container(self, probe):
        stream = dict(pix_fmt="yuv420p", width=3840, height=2160, color_space="bt709",
                      color_range="tv", avg_frame_rate="120/1", time_base="1/90000",
                      nb_frames="72000")
        probe.return_value = json.dumps(dict(streams=[stream]))
        self.assertEqual(ref.inspect("movie"), (72000, 120, 750))
        for change in (dict(width=3838), dict(color_range="pc"), dict(color_space="bt2020nc"),
                       dict(pix_fmt="yuv420p10le"), dict(avg_frame_rate="60000/1001"),
                       dict(time_base="1/1000"), dict(nb_frames="0"), dict(avg_frame_rate="0/1")):
            probe.return_value = json.dumps(dict(streams=[{**stream, **change}]))
            with self.assertRaises(ValueError):
                ref.inspect("movie")

    def test_stamps(self):
        stream = io.BytesIO(b"[showinfo] n: 0 pts: 3750 checksum:FFFFFFFF plane_checksum:[A B C]\n"
                            b"other text\n[showinfo] n: 1 pts: 4500 checksum:00000003 plane_checksum:[2 3 4]\n")
        rows, tail = [], []
        ref.stamps(stream, rows, tail)
        self.assertEqual(tail, [b"other text\n"])
        np.testing.assert_array_equal(ref.checked(rows, 2, 750, 5), [[2**32-1, 10, 11, 12], [3, 2, 3, 4]])
        for bad in (rows[:1], rows*2, rows[::-1], [rows[0]]*2, [rows[0], rows[1][:-1]],
                    [rows[0], (1, 4500, 2**32, 2, 3, 4)], [rows[0], (1, 4501, 3, 2, 3, 4)]):
            with self.assertRaises(ValueError):
                ref.checked(bad, 2, 750, 5)
        with self.assertRaises(ValueError):
            ref.checked(rows, 2, 750)

    def test_change(self):
        a = np.zeros((180, 320), dtype="u1")
        b = a.copy()
        b[:, :160] = 192
        self.assertEqual(ref.changes(a, a), (0, 0, 0))
        self.assertEqual(ref.changes(a, b), (96, .5, .5))
        self.assertEqual(ref.changes(b, a), ref.changes(a, b))

    def test_every_phase(self):
        v = np.zeros((49, 3), dtype="f")
        v[0] = [99, 1, 1]
        self.assertEqual(ref.classify(v), ("quiet", 0))
        for interval in (1, 2, 3, 4):
            for offset in range(interval):
                x = v.copy()
                x[1+offset::interval, 0] = 4
                self.assertEqual(ref.classify(x), ("regular", interval))
                x[1+offset, 0] = 0
                self.assertEqual(ref.classify(x), ("uneven", 0))
        v[1:, 0] = 3
        v[1, 0] = 16
        self.assertEqual(ref.classify(v), ("uneven", 0))
        v[4] = [21, .4, .8]
        self.assertEqual(ref.classify(v), ("jump", 0))
        v[5, 1] = np.nan
        with self.assertRaises(ValueError):
            ref.classify(v)

    @patch.object(ref, "inspect", return_value=(2, 120, 750))
    def test_receipt(self, inspect):
        @contextmanager
        def decoding(video, filters, records):
            records.extend([(0, 0, 1, 2, 3, 4), (1, 750, 2, 3, 4, 5)])
            yield io.BytesIO(bytes(320*180) + bytes([128])*(320*180))

        with TemporaryDirectory() as tmp, patch.object(ref, "decoding", decoding):
            video, receipt = Path(tmp)/"source", Path(tmp)/"check.npz"
            video.write_bytes(b"local sample")
            with self.assertRaisesRegex(ValueError, "frame count"):
                ref.scan(video, 3)
            with patch("sys.argv", ["audit", str(video), "2", str(receipt)]):
                ref.main()
                with self.assertRaisesRegex(ValueError, "check.npz"):
                    ref.main()
            table = ref.load(video, receipt)
            self.assertEqual(table["checks"].shape, (2, 4))
            self.assertEqual(table["delta"][1].tolist(), [128, 1, 1])
            malformed = Path(tmp)/"incomplete.npz"
            np.savez(malformed, **{**table, "delta": table["delta"][:1]})
            with self.assertRaisesRegex(ValueError, "scan data"):
                ref.load(video, malformed)
            video.write_bytes(b"other")
            with self.assertRaisesRegex(ValueError, "wrong source"):
                ref.load(video, receipt)

    def test_seek_verifies_original_planes(self):
        table = dict(rate=120, step=750, checks=np.zeros((4, 4), dtype=np.uint32))
        table["checks"][2] = [10, 11, 12, 13]

        @contextmanager
        def decoding(video, filters, records, seek):
            self.assertLess(filters.index("showinfo"), filters.index("scale="))
            records.append((0, 1500, 10, 11, 12, 13))
            yield io.BytesIO(bytes(720*1280*4))

        with patch.object(ref, "decoding", decoding):
            sample = ref.excerpt("movie", table, 2, 1, 720)
            self.assertEqual(sample.shape, (1, 720, 1280, 4))
            for i in range(4):
                table["checks"][2, i] += 1
                with self.assertRaisesRegex(ValueError, "pictures changed"):
                    ref.excerpt("movie", table, 2, 1, 720)
                table["checks"][2, i] -= 1

    def test_fixed_windows(self):
        table = dict(rate=120, step=750, checks=np.zeros((5000, 4), dtype="u4"),
                     delta=np.zeros((5000, 3), dtype="f"))
        table["delta"][3577::3, 0] = 6
        windows = list(ref.survey(table))
        self.assertEqual([w["start"] for w in windows], [1176, 3576])
        self.assertEqual([w["stride"] for w in windows], [0, 3])
        self.assertEqual([w["quiet"] for w in windows], [48, 32])
        self.assertEqual([w["same"] for w in windows], [48, 48])
        other = list(ref.survey(table, seconds=10))
        self.assertEqual([w["start"] for w in other], [576, 1776, 2976, 4176])
        for x in windows:
            for y in other:
                self.assertGreaterEqual(abs(x["start"]-y["start"]), 49)
        for seconds in (-1, 0, 42):
            with self.assertRaises(ValueError):
                list(ref.survey(table, seconds=seconds))
        for n in (11, 24, 51):
            with self.assertRaises(ValueError):
                list(ref.survey(table, length=n))
        for start, count in ((-1, 49), (0, 0), (0, 50), (4999, 2)):
            with self.assertRaises(ValueError):
                ref.excerpt("movie", table, start, count, 720)
