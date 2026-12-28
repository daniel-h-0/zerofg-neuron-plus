"""Check event timing, adjacency and the endpoint-only contract."""
from collections import Counter
import unittest
from unittest.mock import patch
import zlib

import replay
import spliced_replay

import splices
import station


class TestSplices(unittest.TestCase):
    def test_schedule(self):
        rows = splices.layout()
        station.encoded(rows, splices.SCHEDULE)
        self.assertEqual(len(rows), 216)
        self.assertEqual(sum(r["gap"] - 1 for r in rows), 432)
        keys = Counter()
        events = set()
        for index, row in enumerate(rows):
            self.assertEqual(row["id"], index)
            self.assertEqual(row["slot"], index % 3)
            self.assertEqual(row["role"], ("before", "edit", "after")[index % 3])
            if row["slot"]:
                self.assertEqual(rows[index - 1]["right"], row["left"])
                for k in ("gap", "stride", "elapsed_ns"):
                    self.assertEqual(rows[index - 1][k], row[k])
            gap, stride = row["gap"], row["stride"]
            self.assertEqual(row["elapsed_ns"], round(gap * stride * 1e9 / 30))
            first, a = row["left"]
            second, b = row["right"]
            for camera, frame in (row["left"], row["right"], *row["early"], *row["late"]):
                self.assertIn(camera, splices.CAMERAS)
                self.assertIn(frame, range(station.FRAMES - 1))
            self.assertEqual(row["early"], [[second, i] for i in range(b - (gap-1)*stride, b, stride)])
            self.assertEqual(row["late"], [[first, i] for i in range(a+stride, a+gap*stride, stride)])
            if row["role"] == "edit":
                self.assertNotEqual(first, second)
                self.assertNotEqual(row["early"], row["late"])
                keys[first, second, gap, stride] += 1
                events.add((first, a, second, b))
            else:
                self.assertEqual(first, second)
                self.assertEqual(b - a, gap * stride)
                self.assertEqual(row["early"], row["late"])
        self.assertEqual(len(events), 72)
        self.assertEqual(list(keys.values()), [1] * 72)

    def test_only_one_prediction(self):
        sample = next(r for r in splices.layout() if r["role"] == "edit" and r["gap"] == 3)
        a, b = tuple(sample["left"]), tuple(sample["right"])
        frames = [a, b, *map(tuple, sample["early"]), *map(tuple, sample["late"])]
        images = {key: bytes([i]) for i, key in enumerate(frames)}
        item = dict(sample, endpoints=["first", "last"])
        for policy in ("early", "late"):
            item[policy + "_hashes"] = [
                {"crc": f"{zlib.crc32(images[tuple(k)]):08x}"} for k in item[policy]
            ]
        replies = [dict(phase=t, zone=k, pixels=station.PIXELS if k in (0, 1) else 0)
                   for _ in range(4) for t in (1, 2) for k in range(len(replay.LABELS))]
        with patch.object(replay, "predict", return_value=({"flags": "8"}, [images[a], images[b]])) as send, \
             patch.object(replay, "measure") as score, patch.object(replay, "read", side_effect=replies):
            rows = list(spliced_replay.rows([item], None, None, images, None, None))
        self.assertEqual(send.call_count, 1)
        self.assertEqual(send.call_args.args[2], {a: images[a], b: images[b]})
        self.assertEqual(send.call_args.args[1]["targets"], range(1, 3))
        self.assertTrue({"early", "late", "role"}.isdisjoint(send.call_args.args[1]))
        self.assertEqual(score.call_count, 4)
        self.assertEqual(len(rows), 4 * 2 * len(replay.LABELS))
        self.assertEqual({r["hidden"] for r in rows}, {"early", "late"})
        self.assertEqual({r["output"] for r in rows}, {"worker", "nearest"})
        self.assertEqual({r["cut"] for r in rows}, {1})

    def test_wrong_original(self):
        with self.assertRaisesRegex(ValueError, "Wrong native"):
            splices.packets(b"[]")


if __name__ == "__main__":
    unittest.main()
