"""Exercise score continuity across adjacent runs without a game recording."""
import csv
import io
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

if __package__:
    from . import clip_chain as chain, clip_quality as quality
else:
    import clip_chain as chain
    import clip_quality as quality


class ChainTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.paths = [Path(tmp.name) / f"{m}.json" for m in (65, 66)]
        for candidate in (65, 66):
            self.write(candidate)

    def write(self, candidate, source="b", count=6, change=None):
        stream = io.StringIO()
        writer = csv.DictWriter(stream, fieldnames=chain.FIELDS)
        writer.writeheader()
        for start in (0, 4):
            for mode in (candidate-1, candidate):
                for phase in (1, 2, 3):
                    row = dict.fromkeys(chain.FIELDS, 0)
                    row.update(mode=mode, frame=start, phase=phase, gap=4, valid=int(mode == 64),
                               changed=int(mode == candidate))
                    if mode == 65 and phase == 2:
                        row.update(abs=80, sq=6400, large=1)
                    if change:
                        change(row)
                    writer.writerow(row)
        settings = dict(schema=1, height=720, frames=count, gap=4, candidate=candidate,
                        input_sha256=source*64, renderer=("c" if candidate == 65 else "a")*64)
        trace = stream.getvalue()
        scores = quality.read_scores(trace, count, 4, candidate, 720*1280)
        receipt = dict(settings, scores=scores, trace=trace, trace_sha256=quality.trace_digest(settings, trace))
        self.paths[candidate-65].write_text(json.dumps(receipt), encoding="utf-8")

    def test_untimed_clock_and_midpoint_scope(self):
        left = dict.fromkeys(chain.FIELDS, 0)
        left.update(gap=2, phase=1)
        right = dict(left, changed=1)
        chain.check_camera(left, left, 69)
        chain.check_camera(left, right, 70)
        with self.assertRaises(ValueError):
            chain.check_camera(left, right, 69)
        for field, value in (("gap", 3), ("gap", 4), ("cut", 1), ("scroll", 1), ("translation", 1),
                             ("projected", 1), ("sheets", 1), ("stripes", 1)):
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                chain.check_camera({**left, field: value}, {**right, field: value}, 70)
        with self.assertRaises(ValueError):
            chain.check_camera(left, dict(right, shape=1), 70)

    def test_second_motion_only_at_midpoint(self):
        for path in ("scroll", "translation"):
            base = dict.fromkeys(chain.FIELDS, 0)
            base.update(gap=2, phase=1)
            base[path] = 1
            result = dict(base, changed=1)
            chain.check_camera(base, result, 71)
            for key in ("tx", "guide", "cut", "scroll"):
                with self.assertRaises(ValueError):
                    chain.check_camera(base, {**result, key: base[key] + 1}, 71)
            for key, value in (("gap", 3), ("gap", 4), ("cut", 1), ("projected", 1)):
                with self.assertRaises(ValueError):
                    chain.check_camera({**base, key: value}, {**result, key: value}, 71)

    def test_partial_end_and_ties(self):
        a, b = chain.compare(self.paths)
        self.assertEqual((a["images"], a["pairs"], a["changed"]), (4, 2, 4))
        self.assertEqual((a["worse"], b["better"], b["worse"]), (1, 1, 0))
        self.assertEqual((a["abs_after"], b["abs_before"], b["severe_before"]), (80, 80, 1))
        self.assertEqual((b["best_frame"], b["best_phase"], b["best_gap"]), (0, 2, 4))
        self.assertNotEqual(a["renderer"], b["renderer"])

    def test_validate_overlap(self):
        for field in ("tx", "cut", "sq", "abs", "large", "edge"):
            a = dict.fromkeys(chain.FIELDS, "0")
            chain.same_side([dict(a, changed="1")], [a])
            with self.subTest(field=field), self.assertRaises(ValueError):
                chain.same_side([dict(a, **{field: "1"})], [a])
        self.write(65, change=lambda r: r.update(tx=1) if r["mode"] == 65 else None)
        with self.assertRaisesRegex(ValueError, "tx"):
            chain.compare(self.paths)

    def test_input_window_and_order(self):
        for paths in (self.paths[::-1], self.paths[:1], self.paths[:1]*2):
            with self.assertRaises(ValueError):
                chain.compare(paths)
        for args in (dict(source="a"), dict(count=7)):
            self.write(66, **args)
            with self.assertRaisesRegex(ValueError, "different input"):
                chain.compare(self.paths)

    def test_receipt_corruption(self):
        src = self.paths[0]
        original = src.read_text()
        for field in ("trace", "renderer", "scores", "trace_sha256"):
            data = json.loads(original)
            if field == "scores":
                data["scores"][0]["changed"] += 1
            else:
                data[field] += "x"
            src.write_text(json.dumps(data))
            with self.subTest(field=field), self.assertRaises(ValueError):
                chain.compare(self.paths)
        compact = json.loads(original)
        del compact["trace"], compact["trace_sha256"]
        src.write_text(json.dumps(compact))
        with self.assertRaisesRegex(ValueError, "record --trace"):
            chain.compare(self.paths)

    def test_checked_in_pair(self):
        root = Path(__file__).resolve().parents[1] / "docs/progress/grid"
        data = json.loads((root/"measurements.json").read_text(encoding="utf-8"))
        rows = chain.compare([root/f"wheel4-{mode}-trace.json" for mode in (65, 66)])
        self.assertEqual(rows, data["scores"]["wheel4"]["comparisons"])
        self.assertEqual((rows[-1]["better"], rows[-1]["worse"]), (6, 0))

    def test_early_exit(self):
        self.write(65, change=lambda row: row.update(valid=0, sheets=1) if row["mode"] == 64 else None)
        with self.assertRaisesRegex(ValueError, "earlier exit"):
            chain.compare(self.paths)
        self.write(65, change=lambda row: row.update(valid=0))
        with self.assertRaisesRegex(ValueError, "no camera"):
            chain.compare(self.paths)

    def test_invalid_totals_or_path(self):
        for edits in (dict(sq=-1), dict(cut=1), dict(tx="nan"), dict(changed=0)):
            self.write(66, change=lambda row: row.update(edits) if row["mode"] == 66 else None)
            with self.subTest(edits=edits), self.assertRaises(ValueError):
                chain.compare(self.paths)


if __name__ == "__main__":
    unittest.main()
