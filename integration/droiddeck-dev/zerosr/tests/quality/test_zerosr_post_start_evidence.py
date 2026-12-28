"""Check first-use measurements, probe cadence and actual temporal coverage offline."""
from hashlib import sha256
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/turnip"
PAGE = (ROOT / "measurements/POST_START.md").read_text()
DATA = json.loads((FILES / "post-start.json").read_bytes())
PROBE = FILES / "post-start-probe.c"
DISPLAY = json.loads((FILES / "post-cache.json").read_bytes())["switch"]["display_sha256"]


def rows(trial):
    return [dict(zip(DATA["columns"], r, strict=True)) for r in DATA["trials"][trial]["rows"]]


def ms(us):
    return f"{us / 1000:.3f}"


def table(*fields):
    return "| " + " | ".join(map(str, fields)) + " |"


class StartupEvidence(unittest.TestCase):
    def test_source_pins_and_counts(self):
        baseline = (FILES / "post-ready.json").read_bytes()
        self.assertEqual(DATA["baseline"], sha256(baseline).hexdigest())
        source = json.loads(baseline)
        self.assertEqual(DATA["source"], source["sources"]["W"]["commit"])
        for k in ("modules", "inputs", "driver", "clock_hz"):
            self.assertEqual(DATA[k], source[k])
        coarse = json.loads((FILES / "post-cache.json").read_bytes())["strip"]["programs"]["strip1"]
        self.assertEqual(DATA["strip"], coarse["coarse"])
        fields = DATA["columns"]
        self.assertEqual(len(fields), len(set(fields)))
        seen = set()
        for name, expected in {"QB": (18, 396, 48), "QD2": (20, 2460, 144), "QF": (24, 3228, 144)}.items():
            trial = DATA["trials"][name]
            for k in ("audit", "manifest", "runner", "records", "contract", "host"):
                self.assertRegex(trial[k], r"^[0-9a-f]{64}$")
            records = rows(name)
            self.assertEqual(expected, (len(records), trial["frames"], trial["readback"]))
            self.assertEqual(trial["frames"], sum(r["frames"] for r in records))
            self.assertEqual(trial["readback"], sum(r["frames"] for r in records if r["display"]))
            for r in records:
                self.assertIn(r["arm"], trial["programs"])
                self.assertNotIn(r["check"], seen)
                self.assertRegex(r["check"], r"^[0-9a-f]{64}$")
                seen.add(r["check"])

    def test_verdict_boundary(self):
        check = DATA["probe"]
        self.assertEqual(check["code"], sha256(PROBE.read_bytes()).hexdigest())
        self.assertEqual(check["gap_us"], 443767)
        self.assertNotEqual(DATA["trials"]["QD2"]["artifact"], check["first_attempt"])
        self.assertNotEqual(DATA["trials"]["QD2"]["runner"], check["runner"])
        intervals = (16666667, 437000000, 499999999, 500000000, 1101000000)
        self.assertEqual(check["cases"], [
            [h, gap, 15 if gap >= 500000000 else 7,
             -1 if h == 540 else (55 if gap >= 500000000 else 57), 185]
            for h in (540, 720) for gap in intervals
        ])
        for name in ("QD2", "QF"):
            observed = set()
            for r in rows(name):
                if r["mode"] == "high":
                    self.assertNotEqual(r["gap8_us"], 500000)
                    self.assertEqual(r["pass"], 55 if r["gap8_us"] > 500000 else 57)
                    observed.add(r["pass"])
                else:
                    self.assertIsNone(r["pass"])
            self.assertEqual(observed, {55, 57})

    @unittest.skipUnless(shutil.which("cc"), "native compiler unavailable")
    def test_probe_on_flat_controls(self):
        # Zero-filled images allow a high-draw lock without a positive motion vote.
        labels = [(-.125, -.375), (.375, -.125), (-.375, .125), (.125, .375)]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            exe = path / "probe"
            subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O1",
                            "-I", ROOT / "compositor", "-I", ROOT / "layer", PROBE,
                            "-lm", "-o", exe], check=True)
            label = path / "labels"
            label.write_text("".join(f"{i} {i%4} {x} {y}\n" for i, (x, y) in enumerate(labels * 48)))
            clip = path / "flat"
            with clip.open("wb") as stream:
                stream.truncate(24 * 960 * 540 * 4)
            result = subprocess.check_output([exe, "540", clip, label], text=True)
        self.assertEqual([list(map(int, line.split())) for line in result.splitlines()],
                         [r for r in DATA["probe"]["cases"] if r[0] == 540])

    def test_draw_and_cache_accounting(self):
        for trial in DATA["trials"]:
            previous = None
            for r in rows(trial):
                n = r["frames"]
                self.assertEqual(r["cache_before"], previous if r["mode"] in ("partial", "warm") else 0)
                previous = r["cache_after"]
                self.assertGreater(previous, 24)
                if r["mode"] == "seed":
                    self.assertEqual((n, r["entry"], r["locks"], r["motion"]), (6, None, 0, 0))
                    continue
                entry = r["entry"]
                self.assertTrue(7 <= entry <= 91)
                self.assertEqual(r["locks"], n - entry)
                self.assertLessEqual(r["merged"], r["jobs"])
                if r["strategy"] == 0:
                    self.assertEqual((entry, r["jobs"]), (7, 0))
                if r["plan"] == "00":
                    self.assertEqual(r["motion"], 0)
                else:
                    self.assertTrue(n - entry - 8 <= r["motion"] <= n - entry - 3)
                if r["mode"] == "pixel":
                    self.assertIsNone(r["fence_us"])
                    self.assertEqual(entry, 11 if r["strategy"] in (3, 4) else 7)
                    continue
                self.assertLessEqual(r["first_us"], r["fence_us"])
                self.assertGreaterEqual(r["entry_us"] * 1000, r["record_ns"])
                self.assertLessEqual(r["motions_1s"], r["temporal_1s"])
                self.assertLessEqual(r["temporal_1s"], r["draws_1s"])
                self.assertEqual(r["temporal_1s"], max(0, r["draws_1s"] - entry))
                if n == 192 and r["jobs"]:
                    self.assertEqual(r["merged"], r["jobs"])
                    self.assertEqual(r["late"], 0)

    def test_display_parity(self):
        delayed = {}
        for trial in DATA["trials"]:
            for plan in ("00", "11"):
                digest = [r["display"] for r in rows(trial) if r["mode"] == "pixel" and r["plan"] == plan]
                self.assertEqual(digest[0], DISPLAY[plan])
                if trial != "QB":
                    self.assertEqual(digest[1], digest[2])
                    self.assertNotEqual(digest[0], digest[1])
                    self.assertEqual(delayed.setdefault(plan, digest[1]), digest[1])

    def test_deferred_table(self):
        for r in rows("QD2"):
            if r["mode"] not in ("pace", "high"):
                continue
            self.assertIn(table("720" if r["mode"] == "high" else "540",
                                "motion" if r["plan"] == "11" else "ordinary", r["jobs"],
                                ms(r["first_us"]), r["entry"], ms(r["entry_us"]), ms(r["fence_us"]),
                                r["temporal_1s"], r["motions_1s"], r["motion"]), PAGE)
            if r["jobs"]:
                self.assertEqual(r["over"], 0)


    def test_submission_bound_preparation(self):
        retry = DATA["software_retry"]
        self.assertIs(retry["software_only"], True)
        self.assertEqual(retry["wait_ns"], 60_000_000_000)
        self.assertEqual(retry["original"], DATA["trials"]["QF"]["programs"]["w3"]["replay"])
        self.assertNotEqual(retry["test"], retry["original"])
        self.assertEqual(len(set(DATA["host_timeouts"])), 3)
        for pin in [DATA["submit_test"], *DATA["host_timeouts"], retry["script"], retry["test"]]:
            self.assertRegex(pin, r"^[0-9a-f]{64}$")
        for r in rows("QF"):
            if r["strategy"] == 4:
                self.assertEqual((r["mode"], r["entry"], r["jobs"], r["merged"]), ("pixel", 11, 3, 0))
            if r["mode"] not in ("pace", "high"):
                continue
            self.assertEqual(r["jobs"], {0: 0, 2: 3, 5: 2}[r["strategy"]])
            self.assertIn(table(720 if r["mode"] == "high" else 540,
                                "motion" if r["plan"] == "11" else "ordinary", r["jobs"],
                                ms(r["first_us"]), r["entry"], ms(r["entry_us"]), ms(r["fence_us"]),
                                r["temporal_1s"], r["motions_1s"], r["motion"], r["over"]), PAGE)


if __name__ == "__main__":
    unittest.main()
