"""Check first-draw preparation using only the portable PZ timing and display records."""
from hashlib import sha256
import json
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2] / "measurements"
FILES = ROOT / "evidence/turnip"
PAGE = (ROOT / "POST_CACHE.md").read_text()
PZ = json.loads((FILES / "post-ready.json").read_bytes())
PREVIOUS = FILES / "post-prepare.json"
BASE = json.loads((FILES / "post-cache.json").read_bytes())
ROWS = {(r["arm"], r["step"]): r for r in PZ["rows"]}


class FirstDrawEvidence(unittest.TestCase):
    def test_source_control_and_inputs(self):
        self.assertEqual(PZ["baseline"], sha256(PREVIOUS.read_bytes()).hexdigest())
        old = json.loads(PREVIOUS.read_bytes())
        for key in ("modules", "driver", "clock_hz"):
            self.assertEqual(PZ[key], old[key])
        self.assertEqual(PZ["inputs"], {k: v for k, v in old["inputs"].items() if k != "in.rgba"})
        self.assertEqual(set(PZ["programs"]), {"w1", "w3", "p1", "p3"})
        for side, commit in (("W", "31e10dc7"), ("P", "f7b16c0")):
            self.assertTrue(PZ["sources"][side]["commit"].startswith(commit))
        for header in ("jsr_post_prepare.h", "jsr_register.h"):
            self.assertEqual(PZ["sources"]["W"]["modules"][header], PZ["sources"]["P"]["modules"][header])
        self.assertEqual(len({p["binary"] for p in PZ["programs"].values()}), 4)
        self.assertNotEqual(PZ["artifact"], PZ["excluded"]["artifact"])
        self.assertEqual(PZ["excluded"]["runs"], 8)
        self.assertEqual(len(ROWS), len(PZ["rows"]))
        self.assertEqual(len(ROWS), 19)
        self.assertEqual(sum(r["frames"] for r in ROWS.values()), 1800)
        for (arm, step), r in ROWS.items():
            self.assertRegex(r["check"], r"^[0-9a-f]{64}$")
            expected = [0, 7]
            if r["merge"]:
                self.assertTrue(arm.endswith("3"))
                self.assertEqual(r["retire"], r["merge"])
                self.assertFalse(r["cancel"])
                expected.append(r["merge"])
            if r["plan"] != "00":
                expected.append(151 if r["frames"] == 192 else 19)
            self.assertEqual(r["snapshots"], expected)
            self.assertEqual(len(r["record_ns"]), 3)
            self.assertEqual(len(r["cache_bytes"]), 3)
            before, seen, final = r["cache_bytes"]
            self.assertEqual(seen, final)
            self.assertEqual(bool(before), step == "resume")
            self.assertEqual(r["gap_ns"] >= 1_500_000_000, step in ("pixel", "back", "seed"))

    def test_paced_request_and_cancellation(self):
        paired = 0
        peak = 0
        for step, size in (("steady", "540"), ("high", "720"), ("early", "540")):
            for side in "wp":
                a, b = [ROWS[side + suffix, step] for suffix in "13"]
                for r in (a, b):
                    self.assertEqual(r["size"], size)
                    self.assertEqual(r["plan"], "01")
                    self.assertGreaterEqual(r["cadence_us"], 16666)
                    self.assertLess(r["record_ns"][2], 1000 * r["switch_us"])
                    self.assertTrue(1.3e9 < r["record_ns"][1] < 1.4e9)
                    self.assertFalse(r["gap_ns"])
                    self.assertNotIn("display", r)
                self.assertEqual((a["merge"], a["cancel"], a["retire"]), (0, 0, 0))
                if step == "early":
                    self.assertEqual((b["merge"], b["cancel"], b["retire"]), (0, 12, 13))
                    for r in (a, b):
                        self.assertEqual((r["locks"], r["motion_first"], r["motion"]), (10, 23, 1))
                        self.assertEqual(len(r["busy_us"]), 4)
                        self.assertTrue(67000 < r["request_us"] < 69000)
                    self.assertIn(f'{a["record_ns"][2]/1e6:.3f}→{b["record_ns"][2]/1e6:.3f} ms', PAGE)
                    continue
                self.assertEqual((a["locks"], b["locks"]), (178, 178))
                self.assertEqual((a["motion_first"], b["motion_first"]), (155, 154))
                self.assertEqual((a["motion"], b["motion"]), (37, 38))
                self.assertIn(b["merge"], range(69, 72))
                self.assertLess(b["register_ns"], 20000)
                self.assertGreater(a["register_ns"], 25000000)
                self.assertLess(b["switch_us"], 16667)
                for r in (a, b):
                    self.assertEqual(len(r["busy_us"]), 136)
                    self.assertGreater(r["request_us"], 2200000)
                    peak = max(peak, max(r["busy_us"]))
                paired += len(a["busy_us"])
                row = [r["record_ns"][2] / 1e6 for r in (a, b)] + [r["switch_us"] / 1000 for r in (a, b)]
                self.assertIn(f"| {side.upper()} {size}p | " + " | ".join(f"{v:.3f}" for v in row) + " |", PAGE)
        self.assertEqual(paired, 544)
        self.assertLess(peak, 16667)
        self.assertIn(f"{peak / 1000:.3f} ms", PAGE)

    def test_display_restart_and_teardown(self):
        pictures = [r for r in ROWS.values() if "display" in r]
        self.assertEqual(sum(r["frames"] for r in pictures), 168)
        for r in pictures:
            self.assertEqual(r["display"], BASE["switch"]["display_sha256"][r["plan"]])
            self.assertEqual((r["locks"], r["motion"]), (17, 0) if r["plan"] == "00" else (10, 2))
            if r["plan"] != "00":
                self.assertLess(r["record_ns"][2], 4_000_000)
        seed, resume, close = (ROWS[key] for key in (("w3", "seed"), ("w1", "resume"), ("w3", "close")))
        self.assertEqual(seed["restart_pin"], resume["restart_pin"])
        self.assertEqual(seed["cache_bytes"][-1], resume["cache_bytes"][0])
        self.assertEqual((seed["merge"], resume["merge"], close["merge"], close["retire"]), (12, 0, 0, 0))
        self.assertLess(close["cache_bytes"][-1], seed["cache_bytes"][-1])
        self.assertIn(f'{resume["record_ns"][2]/1e6:.3f} ms', PAGE)
        self.assertIn(f'{close["close_ns"]/1e6:.3f} ms', PAGE)
        for row in (seed, close):
            self.assertIn(f'{row["cache_bytes"][-1]:,} bytes', PAGE)
