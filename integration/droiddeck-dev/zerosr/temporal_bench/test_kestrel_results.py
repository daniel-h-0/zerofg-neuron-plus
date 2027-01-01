"""Tie the Kestrel render, direct controls and replay tools to a single record."""

import copy
import hashlib
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import numpy as np
except ImportError:
    np = None

HERE = Path(__file__).resolve().parent
if np is not None:
    with patch.object(sys, "path", [str(HERE), *sys.path]):
        import kestrel_replay as replay
        import kestrel_results as result


@unittest.skipIf(np is None, "requires NumPy")
class ReplayCoverage(unittest.TestCase):
    def test_strided_reference_preserves_sample_order(self):
        sheet = np.arange(48, dtype="u1").reshape(6, 8)
        target = sheet.T.astype("f4", order="F")[:, 1::2]
        self.assertFalse(target.flags.c_contiguous)

        def token(z):
            return hashlib.sha256(np.ascontiguousarray(z)).hexdigest()

        row = {
            "case": [0, False],
            "step": [1.25, -0.5],
            "source": token(sheet),
            "truth": token(target),
        }
        with (
            patch.object(replay.pan, "source", return_value=sheet),
            patch.object(replay.sub, "reference", return_value=target),
        ):
            self.assertIs(replay.reference(None, row)[-1], target)
            for field, image in (("source", sheet), ("truth", target)):
                with self.subTest(field=field), self.assertRaises(ValueError):
                    replay.reference(None, {**row, field: token(image.T)})

    def test_late_disruptions_keep_equal_clip_weight(self):
        # One clip has eight pictures left and one has only two.
        rows = [
            {"results": {"a": {"ms": [1.0] * 8, "wrong": [23, 24]}}},
            {"results": {"a": {"ms": [9.0, 25.0], "wrong": [31]}}},
        ]
        scores = result.arrival_score(rows, "a")
        self.assertEqual(scores[:5], (1, 1, 1, 2, 0))
        self.assertAlmostEqual(scores[5], 5**0.5)
        self.assertEqual(scores[6:], (3.0, 1))
        rows[1]["results"]["a"]["wrong"] = [28]
        self.assertEqual(result.arrival_score(rows, "a")[:5], (1, 2, 2, 1, 1))

    def test_shards(self):
        # A round-robin split must cover each size and direction once.
        for name, n in (
            ("arrivals", 64),
            ("fields", 108),
            ("sweep", 68),
            ("singles", 12),
        ):
            parts = [list(replay.selection(name, n, shard=(i, 7))) for i in range(7)]
            self.assertEqual(sorted(v for part in parts for v in part), list(range(n)))
            self.assertEqual(list(replay.selection(name, n, n - 1)), [n - 1])
            for bad in (n, -1, True, 1.0):
                with self.assertRaises(ValueError):
                    replay.selection(name, n, bad)
            for bad in ((0, 0), (-1, 1), (2, 2), (0, n + 1)):
                with self.assertRaises(ValueError):
                    replay.selection(name, n, shard=bad)
            with self.assertRaises(ValueError):
                replay.selection(name, n, 1, (0, 2))
        for name in ("legacy", "grain"):
            with self.assertRaises(ValueError):
                replay.selection(name, 1, 0)

    def test_programs(self):
        for panel, keys in replay.PANELS.items():
            with self.subTest(panel=panel), self.assertRaises(ValueError):
                replay.replay(panel, None, None, {}, {}, {})
            self.assertNotIn("worker", keys)
            for k, (_, role) in replay.arms(dict.fromkeys(keys)).items():
                if k in result.sweep.CONTROLS:
                    self.assertEqual(role, "matched")
                else:
                    self.assertTrue(k == "full" and role == k or k.endswith("_" + role))
        self.assertEqual(
            set(replay.arms(dict.fromkeys(replay.PANELS["eighths"]))),
            set(result.EIGHTHS),
        )

    def test_identity_and_replay(self):
        keys = replay.PANELS["singles"]
        paths = {k: Path(k) for k in keys}
        worker = Path("worker")
        names = ("worker", *keys)
        raw = {
            "programs": {k: k for k in names},
            "singles": [{"index": i} for i in result.sweep.REPEAT],
        }
        self.assertTrue(set(result.sweep.CONTROLS) <= paths.keys())

        def run(permit):
            replay.replay(
                "singles", None, worker, paths, raw, {}, only=0, allow_rebuilt=permit
            )

        with (
            patch.object(replay.pan, "load_validation", return_value=None),
            patch.object(replay.pan, "digest", side_effect=lambda p: p.name),
            patch.object(
                replay.audit.sweep, "spatial", return_value=raw["singles"][0]
            ) as render,
            patch("builtins.print"),
        ):
            run(False)
            render.assert_called_once_with(None, worker, paths, result.sweep.REPEAT[0])
            raw["programs"]["lark"] = "other"
            with self.assertRaises(ValueError):
                run(False)
            run(True)
            render.return_value = {"index": -1}
            with self.assertRaises(ValueError):
                run(True)

    def test_motion_onset(self):
        cost = result.kestrel_cost
        onset = [[i, 20, 2, 128, 64, 0, 0, 0, 0] for i in range(7, 32)]
        onset[13][6] = 56
        self.assertEqual(cost.counts(onset, cost.ARM, broad=True)[6], 56)
        for index, value in ((3, 136), (4, 0), (5, 96), (6, 57), (7, 128), (8, 32)):
            bad = copy.deepcopy(onset)
            bad[13][index] = value
            with self.subTest(index=index), self.assertRaises(ValueError):
                cost.counts(bad, cost.ARM, broad=True)
        small = [[i, 20, 2, 40, 128, 0, 0, 0, 0] for i in range(7, 32)]
        small[1][6] = 56
        with self.assertRaises(ValueError):
            cost.counts(small, cost.ARM, broad=False)

    def test_counter_bounds(self):
        cost = result.kestrel_cost
        active = [[i, 20, 2, 136, 192, 96, 304, 128, 8] for i in range(7, 32)]
        small = [[i, 20, 2, 48, 256, 0, 0, 0, 0] for i in range(7, 32)]
        for full, rows in ((True, active), (False, small)):
            self.assertEqual(
                cost.counts(rows, cost.ARM, broad=full),
                [25, *[25 * v for v in rows[0][1:]]],
            )
            for idx, num in (
                (0, 8),
                (1, 13),
                (2, 13),
                (3, 127),
                (4, 257),
                (5, 48),
                (6, 305),
                (7, 127),
                (8, 33),
                (8, True),
            ):
                bad = copy.deepcopy(rows)
                bad[0][idx] = num
                with self.subTest(full=full, idx=idx), self.assertRaises(ValueError):
                    cost.counts(bad, cost.ARM, broad=full)


@unittest.skipIf(np is None, "requires NumPy")
class KestrelResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = result.read(result.RECORD)
        cls.data = result.verify(cls.raw)
        cls.base = result.read(result.prior.RECORD)

    def test_network_and_history(self):
        rows = result.detail_cases(self.data)
        self.assertEqual(len(rows), 12)
        for control, row in zip(self.raw["detail"], rows, strict=True):
            for arm in result.ABLATIONS:
                self.assertEqual(row["results"][arm], control["results"][arm])
                self.assertEqual(
                    row["results"][arm]["phase"], row["results"]["kestrel_gpu"]["phase"]
                )
        for key in result.BOTH:
            left, right, *_ = result.directions(self.data)
            group = result.pooled([left, right], key)
            numbers = [np.array(r["results"][key]["metrics"][0]) for r in (left, right)]
            self.assertAlmostEqual(group[0], np.sqrt(np.concatenate(numbers).mean()))
            self.assertTrue(np.isfinite(group).all())

    def test_detail_on_other_sheets(self):
        # Omitting any one sheet (including the original) must preserve
        # the contrast lead without hiding new errors in either direction.
        for dx in (1.25, -1.25):
            rows = [
                row
                for row in self.raw["fields"]
                if result.sweep.plan(row["index"])
                == ([1280, 720], [dx, -0.4 * dx], False)
            ]
            self.assertEqual(sorted(r["sheet"] for r in rows), list(range(9)))
            for key in result.BOTH:
                for omitted in range(9):
                    pool = [r for r in rows if r["sheet"] != omitted]
                    trial = result.pooled(pool, key)
                    standard = result.pooled(pool, key.replace("kestrel", "balanced"))
                    old = result.pooled(pool, key.replace("kestrel", "lark"))
                    with self.subTest(dx=dx, route=key, omit=omitted):
                        self.assertGreater(trial[4], standard[4])
                        self.assertLess(trial[4], 1.0)
                        self.assertTrue((trial[:4] < old[:4]).all())
                        self.assertLess(trial[5], old[5])

    def test_projection_control(self):
        record = self.raw["known"]
        forward, reverse = [r for r in record["rows"] if r["index"] in (28, 29)]
        left, right = (forward["results"][k] for k in ("full", "exact_full"))
        self.assertEqual(sum(j != "0" for j in left["phase"]), 2)
        self.assertNotEqual(left["picture"], right["picture"])
        self.assertEqual(reverse["results"]["full"], reverse["results"]["exact_full"])
        for change in ("order", "program", "phase", "same", "target", "picture"):
            z = copy.deepcopy(record)
            candidate = z["rows"][0]["results"]["exact_full"]
            if change == "order":
                z["rows"].reverse()
            elif change == "program":
                z["program"]["known"] = z["program"]["base"]
            elif change == "phase":
                candidate["phase"] = "1" + "0" * 24
            elif change == "same":
                row = next(r for r in z["rows"] if r["index"] == 29)
                row["results"]["exact_full"]["picture"] = "2" * 64
            elif change == "target":
                candidate["metrics"][5][0] += 1
            else:
                candidate["picture"] = "invalid"
            with self.subTest(change=change), self.assertRaises(ValueError):
                result.known.verify(z, self.raw)

    def test_pictures_and_target(self):
        # The reference sheet is replayed independently in the grid
        # and on the other sheets. A single edited hash must not pass.
        for name, loc in (
            ("fields", 4 * 12 + 4),
            ("sweep", result.sweep.HEIGHTS.index(720) * 4),
        ):
            rows = list(self.raw[name])
            item = copy.deepcopy(rows[loc])
            rows[loc] = item
            item["results"]["kestrel_gpu"]["picture"] = "f" * 64
            with self.subTest(panel=name), self.assertRaises(ValueError):
                result.check_grid({**self.raw, name: rows}, self.data)
        noise = copy.deepcopy(self.raw["grain"])
        noise[0]["count"] += 1
        with self.assertRaises(ValueError):
            result.check_grain(noise, self.base, self.data)
        changed = copy.deepcopy(self.raw["compiler"])
        changed["phase"]["frag"] = "e" * 64
        with self.assertRaises(ValueError):
            result.verify({**self.raw, "compiler": changed})

    def test_tally_and_ablation_shader_pins(self):
        for key, route, field in (
            ("tally", "kestrel", "frag"),
            ("tally", "lark", "vert"),
            ("controls", "no-network", "any"),
            ("controls", "no-retention", "show_any"),
        ):
            changed = copy.deepcopy(self.raw[key])
            if key == "tally":
                changed[route][field] = "e" * 64
            else:
                changed[route][field]["frag"] = "e" * 64
            with self.subTest(route=route), self.assertRaises(ValueError):
                result.check_control_shaders({**self.raw, key: changed}, self.base)

    def test_coverage(self):
        self.assertEqual(len(self.raw["arrivals"]), 64)
        self.assertEqual(len(self.raw["early"]), 12)
        self.assertEqual(len(self.raw["singles"]), 12)
        for row in self.raw["singles"]:
            self.assertEqual(set(row["results"]), set(result.sweep.SPATIAL))
            self.assertEqual(row["results"]["full"], row["results"]["full_zero"])
            self.assertEqual(
                row["results"]["full_direct"], row["results"]["full_matched"]
            )
        unseen = result.motion.CHALLENGE
        self.assertEqual(len(unseen), 48)
        for g in result.arrivals.EVENTS:
            rows = [self.raw["arrivals"][i][g] for i in unseen]
            for arm in result.WORKERS:
                first, second, *_ = result.arrival_score(rows, arm)
                for t, n in enumerate((first, second)):
                    expected = 0
                    for row in rows:
                        rec = row["results"][arm]
                        pos = 32 - len(rec["ms"]) + t
                        self.assertLess(pos, 32)
                        expected += pos not in rec["wrong"]
                    self.assertEqual(n, expected)
        self.assertEqual(sum(len(self.data[k]) for k in result.LEGACY), 2804)
        self.assertEqual(sum(len(self.data[k]) for k in result.fresh.BANKS), 400)

    def test_lost_and_recovered_votes(self):
        # A gain on another frame must not erase a new error. Count
        # individual decisions first and report new clips separately.
        for names, corrected, added, last in (
            (result.LEGACY, 423, 0, 231),
            (result.fresh.BANKS, 85, 6, 0),
        ):
            rows = [row for group in names for row in self.data[group]]
            fixes = losses = ending = 0
            for row in rows:
                old, new = (set(row["results"][k]["wrong"]) for k in result.WORKERS)
                fixes += len(old - new)
                losses += len(new - old)
                ending += 31 in new
                event = 32 - len(row["results"][result.WORKERS[1]]["ms"])
                self.assertFalse(any(index < event for index in new - old))
            self.assertEqual((fixes, losses, ending), (corrected, added, last))

    def test_work(self):
        totals = result.cost(self.raw, self.data, self.base)
        cost = result.kestrel_cost
        for name, subset in (
            ("patch", cost.CASES),
            ("full", cost.FULL),
            ("early", cost.EARLY),
        ):
            for key in result.WORKERS:
                frames, *_ = totals[name][key]
                self.assertEqual(frames, len(subset) * 25)
        work = {**self.raw["work"]}
        work["early"] = list(reversed(work["early"]))
        with self.assertRaises(ValueError):
            result.cost({**self.raw, "work": work}, self.data, self.base)

    def test_same_build(self):
        def read(path):
            o = result.read(path)
            if path.name == "kestrel_camera.json":
                o["programs"]["kestrel"] = "0" * 64
            return o

        # The supplementary readers load on demand, even when this test
        # runs in a fresh interpreter without the live replay tests.
        with (
            patch.object(sys, "path", [str(HERE), *sys.path]),
            self.assertRaises(ValueError),
        ):
            result.supplementary(self.raw, read)


if __name__ == "__main__":
    unittest.main()
