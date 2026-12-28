import unittest
from pathlib import Path
import tempfile

from pair_delivery import check
from pair_input import RGSS, stage


def log(schedule="normal", count=4):
    gpu = schedule == "gpu"
    same = schedule in ("current", "parallel")
    early = same or schedule == "early"
    lag = int(not same and not gpu)
    result = [
        "driver=18 name=turnip Mesa driver info=fixture gpu=Turnip test",
        f"profile={'any' if gpu else 'npu'}j frames=24 paced=1 depth=2 phase_fixture=1",
        f"paced_pair=3 warm=32 cold_ms=240 early={int(early)} same={int(same)} parallel={int(schedule == 'parallel')}",
        "input=1280x720 output=1920x1080 temporal_detail=0",
        f"early_fold requested={int(early)} submitted={36 if early else 0}",
        f"grid={count if gpu else 2} drains=0 skips_including_warmup=0",
    ]
    if same:
        result.append("same_source requested=1 submitted=36")
    if schedule == "parallel":
        result.append("async_source requested=1 enabled=1 submitted=35 applied=32 missed=3")
    for i in range(1, count + 33):
        # Startup invalidated several tickets before any source was recorded.
        source = i if gpu else i+12
        display = source-lag if i > 1 else source
        due = 25*i
        pair = f"{i-1} {i} 2 2 11.25" if i > 1 else "0 0 0 0 0"
        result.append(f"pair {i} {0 if gpu else source} {pair} {-1 if gpu else 1200} "
                      f"3 1 {due} {due+1} {due+33} {source} {display}")
        if i > 32:
            hit = int(gpu or i in (33, 36))
            residual = display*hit if not gpu else 0
            result.append(f"{i-33},1,27,4,32,0,{hit},{source},{residual},{display},25,33,1")
    result.append(f"retained={(31+count-lag)%24} source={display} grid=1 locked=1 generated=2")
    return "\n".join(result + [f"PASS pairs={count}"])


class PairDelivery(unittest.TestCase):
    def test_knot_confirmation_and_delay(self):
        for schedule in ("normal", "early", "current", "parallel"):
            original = log(schedule)
            trace = "knots_completed=36\n" + original.replace("profile=npuj", "profile=npuknotsj")
            if schedule in ("normal", "early"):
                metrics = check(trace)
                self.assertEqual((metrics["profile"], metrics["lag"]), ("npuknots", 1))
                arbitrary = trace.replace("input=1280x720", "input=1440x810").replace(
                    "temporal_detail=0", "temporal_detail=0 continuous=1")
                self.assertEqual(check(arbitrary)["corrected"], 2)
            else:
                with self.assertRaisesRegex(ValueError, "delayed correction"):
                    check(trace)
            for bad in (trace.replace("knots_completed", "packed_completed"),
                        trace.replace("completed=36", "completed=35"),
                        "knots_completed=36\n" + original):
                with self.assertRaises(ValueError):
                    check(bad)

    def test_sustained_run_and_budget(self):
        sample = log("gpu", count=6000)
        result = check(sample)
        self.assertEqual((result["sources"], result["generated"]), (6000, 12000))
        with self.assertRaisesRegex(ValueError, "150 seconds"):
            check(sample.replace("PASS pairs=6000", "PASS pairs=6001"))
        with self.assertRaises(ValueError):
            check(sample.replace("pair 5573 ", "pair 5572 "))

    def test_real_jitter_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp)
            dest = src / "prepared"
            (src / "in.rgba").write_bytes(bytes(64*64*4*16))
            labels = src / "labels.txt"
            expected = "".join(f"{i} {i%4} {dx} {dy}\n" for i, (dx, dy) in enumerate(RGSS*4))
            kwargs = dict(size="64x64", height=720, multiplier=4, schedule="parallel")
            for bad in (expected.replace("-0.125", "0"), expected.replace("0 0 ", "0 1 ", 1),
                        expected+expected, expected.replace("15 3 ", "16 3 ")):
                labels.write_text(bad)
                with self.assertRaises(ValueError):
                    stage(src, dest, jitter=True, **kwargs)
                self.assertFalse(dest.exists())
            labels.write_text(expected)
            for schedule in ("current", "parallel", "gpu"):
                with self.assertRaisesRegex(ValueError, "Normal or Early"):
                    stage(src, dest, jitter=True, knots=True, **dict(kwargs, schedule=schedule))
                self.assertFalse(dest.exists())
            knots = src / "knots"
            self.assertEqual(stage(src, knots, jitter=True, knots=True, **dict(kwargs, schedule="early")),
                             (16, "npuknotsj", "64x64", "pair=720x4"))
            self.assertIn("npu_knots=1", (knots / "compositor.conf").read_text())
            with self.assertRaises(ValueError):
                stage(src, dest, jitter=False, **kwargs)
            self.assertEqual(stage(src, dest, jitter=True, **kwargs), (16, "npuj", "64x64", "pair=720x4"))
            self.assertIn("async_source=1", (dest / "compositor.conf").read_text())
            self.assertEqual(len((dest / "INPUT.sha256").read_text().splitlines()), 18)
            with self.assertRaises(FileExistsError):
                stage(src, dest, jitter=True, **kwargs)

    def test_alignment_and_cadence(self):
        for name in ("gpu", "normal", "early", "current", "parallel"):
            with self.subTest(name=name):
                result = check(log(name))
                self.assertEqual((result["generated"], result["missing"], result["cadence"]), (8, 0, 40))
                self.assertEqual(result["schedule"], name)
                self.assertEqual(result["image_age_ms"]["p95"], 58 if name in ("normal", "early") else 33)
                self.assertEqual(result["corrected"], None if name == "gpu" else 2)
                self.assertEqual(result["correction_miss_streak"], 0 if name == "gpu" else 2)
                self.assertEqual(result["correction_transitions"], 0 if name == "gpu" else 2)

    def test_missing_generation(self):
        report = check(log().replace("pair 35 47 34 35 2 2", "pair 35 47 34 35 2 0"))
        self.assertEqual((report["generated"], report["missing"], report["missing_streak"]), (6, 2, 1))

    def test_corruption(self):
        good = log()
        for before, after in [
            ("pair 34 46 33 34", "pair 34 46 31 34"),
            ("pair 33 45", "pair 33 46"),
            ("pair 34 ", "absent 34 "),
            ("1,45,44,44", "1,45,45,44"),
            ("1,45,44,44", "1,45,44,43"),
            ("pair 32 44 31 32 2 2 11.25 1200", "pair 32 44 31 32 2 2 11.25 -1"),
            ("pair 35 47 34 35 2 2", "pair 35 47 34 35 3 3"),
            ("25,33,1", "25,32,1"),
            ("3 1 875", "nan 1 875"),
            ("drains=0", "drains=1"),
            ("retained=10", "retained=11"),
            ("grid=2", "grid=4"),
            ("PASS pairs=4", "PASS pairs=4\nPASS pairs=4"),
        ]:
            with self.subTest(before=before, after=after):
                self.assertIn(before, good)
                with self.assertRaises(ValueError):
                    check(good.replace(before, after, 1))
        with self.assertRaises(ValueError):
            check(log("parallel").replace("enabled=1", "enabled=0"))


if __name__ == "__main__":
    unittest.main()
