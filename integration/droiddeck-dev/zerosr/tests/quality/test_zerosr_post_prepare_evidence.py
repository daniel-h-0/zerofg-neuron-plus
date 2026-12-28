"""Recheck the private preparation experiment from its portable receipts."""
from hashlib import sha256
import json
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2] / "measurements"
FILES = ROOT / "evidence/turnip"
PAGE = (ROOT / "POST_CACHE.md").read_text()
DATA = json.loads((FILES / "post-prepare.json").read_bytes())
BASE = json.loads((FILES / "post-cache.json").read_bytes())


def table(label, *values):
    return "| " + label + " | " + " | ".join(f"{v:.3f}" for v in values) + " |"


class PreparationEvidence(unittest.TestCase):
    def test_inputs_and_programs(self):
        self.assertEqual(DATA["baseline"], sha256((FILES / "post-cache.json").read_bytes()).hexdigest())
        self.assertEqual(DATA["driver"], BASE["driver"])
        self.assertEqual(DATA["clock_hz"], 615000000)
        self.assertEqual(DATA["modules"], BASE["switch"]["modules"])
        self.assertEqual(DATA["inputs"]["in.rgba"], BASE["switch"]["clip"])
        self.assertEqual(DATA["inputs"]["labels.txt"], BASE["switch"]["labels"])
        self.assertEqual(len(DATA["verification_controls"]), 8)
        self.assertEqual(set(DATA["hardware"]), {"pg", "pn", "ph", "pv"})
        for trial, capture in DATA["hardware"].items():
            self.assertNotEqual(capture["artifact"], DATA["excluded"]["artifact"])
            self.assertTrue(capture["artifact"].startswith(f"sr-{trial}-"))
            for field in ("audit", "records", "runner", "manifest", "contract"):
                self.assertRegex(capture[field], r"^[0-9a-f]{64}$")
            for arm, commit in (("w1", "6b968ed2"), ("p1", "38110612")):
                build = DATA["programs"][trial][arm]
                self.assertTrue(build["source"].startswith(commit))
                for field in ("binary", "build", "replay", "hook"):
                    self.assertRegex(build[field], r"^[0-9a-f]{64}$")

    def check_job(self, row, count):
        self.assertEqual(row["prepared"], count)
        costs = row["stages_ns"] + [row["worker_register_ns"] or 0]
        self.assertEqual(sum(t > 0 for t in costs), count)
        self.assertGreaterEqual(row["work_ns"], sum(costs))
        self.assertGreaterEqual(row["poll_ns"], row["merge_ns"])
        self.assertEqual(bool(row["merge"]), row["merge_ns"] > 0)
        self.assertEqual(bool(row["launch_ns"]), bool(count))
        self.assertFalse(row["merge"] and row["cancel"])
        self.assertRegex(row["check"], r"^[0-9a-f]{64}$")

    def test_controls_interruptions_and_persistence(self):
        for trial, count in (("pg", 4), ("pn", 5)):
            rows = DATA["short"][trial]
            index = {(r["arm"], r["step"], r["plan"]): r for r in rows}
            self.assertEqual(len(rows), 16)
            self.assertEqual(len(index), len(rows))
            for r in rows:
                step, plan = r["step"], r["plan"]
                self.assertEqual(r["display"], BASE["switch"]["display_sha256"][plan][:16])
                self.assertEqual((r["locks"], r["motion"]), (17, 0) if plan == "00" else (10, 2))
                before, seen, final = r["cache_bytes"]
                self.assertEqual(seen, final)
                self.assertEqual(bool(before), step == "resume")
                self.assertEqual(r["gap_ns"] >= 1_500_000_000, step in ("pause", "lead", "abort", "seed"))
                if step in ("lead", "seed"):
                    self.check_job(r, 1 if plan == "10" else count)
                    self.assertIn(r["merge"], r["snapshots"])
                    self.assertIn(r["merge"], range(8, 13))
                else:
                    early = trial == "pn" and step == "early"
                    self.check_job(r, 3 if early else int(step in ("early", "abort", "close")))
                    self.assertEqual(r["merge"], 0)
                    cancel = {"early": 12 if trial == "pn" else 19, "abort": 8, "close": 24}
                    self.assertEqual(r["cancel"], cancel.get(step, 0))
                for record, graphics in zip(r["record_ns"], r["graphics_ns"], strict=True):
                    self.assertGreater(record, graphics)
            for plan, title in (("01", "ordinary → motion"), ("10", "motion → ordinary")):
                if trial == "pg" and plan == "10":
                    continue
                pair = [index[arm, step, plan] for arm in ("w1", "p1") for step in ("pause", "lead")]
                self.assertIn(table(trial.upper() + " " + title, *(r["record_ns"][1] / 1e6 for r in pair)), PAGE)
            seed = index["w1", "seed", "00"]
            resume = index["w1", "resume", "01"]
            self.assertEqual(seed["cache_bytes"][2], resume["cache_bytes"][0])
            self.assertIn(f'{index["w1", "close", "00"]["drain_ns"] / 1e6:.3f} ms', PAGE)
            if trial == "pn":
                self.assertEqual(resume["cache_bytes"], [765321] * 3)
                self.assertIn(f'{resume["record_ns"][1] / 1e6:.3f} ms', PAGE)
                for arm in ("w1", "p1"):
                    delay = [index[arm, step, "01"]["record_ns"][1] for step in ("plain", "early")]
                    self.assertIn(f"{(delay[1] - delay[0]) / 1e6:.3f} ms", PAGE)
                    for step in ("pause", "lead"):
                        duration = index[arm, step, "01"]["foreground_register_ns"]
                        self.assertIn(f"{duration / 1e6:.3f} ms", PAGE)

    def test_pacing_includes_the_fence(self):
        for trial, count in (("ph", 4), ("pv", 5)):
            rows = DATA["paced"][trial]
            index = {(r["arm"], r["height"], r["step"]): r for r in rows}
            self.assertEqual((len(rows), len(index)), (8, 8))
            fences = []
            for arm in ("w1", "p1"):
                for height in (540, 720):
                    control = index[arm, height, "plain"]
                    lead = index[arm, height, "lead"]
                    self.check_job(control, 0)
                    self.check_job(lead, count)
                    self.assertIn(lead["merge"], (110, 111) if trial == "pv" else (108,))
                    self.assertLess(lead["elapsed_us"], control["elapsed_us"])
                    for r, first in ((control, 155), (lead, 154)):
                        self.assertEqual(r["locks"], 178)
                        self.assertEqual((r["motion_from"], r["motion"]), (first, 192 - first))
                        self.assertEqual(len(r["active_us"]), 96)
                        self.assertLess(max(r["active_us"]) * 60, 1_000_000)
                        self.assertGreater(r["busy151_us"] * 1000, r["record_ns"])
                    fences.append(lead["busy151_us"])
                    if trial == "pv":
                        self.assertIn(table(f"{arm[0].upper()} {height}p", control["record_ns"] / 1e6,
                                            lead["record_ns"] / 1e6, lead["busy151_us"] / 1e3), PAGE)
                        self.assertLess(lead["foreground_register_ns"], 20_000)
                        self.assertGreater(control["foreground_register_ns"], 25_000_000)
            if trial == "pv":
                self.assertEqual(sum(us * 60 > 1_000_000 for us in fences), 1)
                self.assertTrue(all(us < 25_000 for us in fences))
            else:
                self.assertTrue(all(us > 25_000 for us in fences))


if __name__ == "__main__":
    unittest.main()
