"""Verify cold-only handoff records, cache lifetime controls and matched GPU costs."""
from hashlib import sha256
import json
from pathlib import Path
from statistics import median
import unittest


ROOT = Path(__file__).resolve().parents[2] / "measurements"
FILES = ROOT / "evidence/turnip"
BASE = (FILES / "post-budget.json").read_bytes()
DATA = json.loads((FILES / "post-cell.json").read_bytes())
PAGE = (ROOT / "POST_CELL.md").read_text()
SHA = r"^[0-9a-f]{64}$"
ROWS = [dict(zip(DATA["columns"], row, strict=True)) for row in DATA["rows"]]


def table(*values):
    return "| " + " | ".join(map(str, values)) + " |"


def pair(a, b, field):
    return f"{a[field] / 1000:.3f} / {b[field] / 1000:.3f}"


class ColdCellEvidence(unittest.TestCase):
    def test_build_pins_and_inputs(self):
        self.assertEqual(DATA["version"], 1)
        self.assertEqual(DATA["prior"], sha256(BASE).hexdigest())
        pins = DATA["pins"]
        self.assertEqual(len(pins), 13)
        for digest in pins.values():
            self.assertRegex(digest, SHA)
        trials = json.loads(BASE)["trials"]
        self.assertEqual(pins["replay"], trials["QJ"]["programs"]["w3"]["replay"])
        self.assertEqual(pins["original"], trials["QI"]["shaders"]["ctl"])
        self.assertEqual(pins["startup"], trials["QI"]["shaders"]["n1"])
        self.assertEqual(len(ROWS), 26)
        self.assertEqual(len({r["trace"] for r in ROWS}), 26)
        self.assertEqual(len(set(DATA["columns"])), len(DATA["columns"]))
        self.assertEqual(DATA["frames"], 3612)
        self.assertEqual(DATA["readback"], 144)
        self.assertEqual(sum(r["n"] for r in ROWS), DATA["frames"])
        self.assertEqual(sum(r["n"] for r in ROWS if r["display"]), DATA["readback"])
        self.assertEqual(
            [r["request"] for r in ROWS],
            [0, 100, 6, 106, 206, 0, 100, 0, 100, 0, 100, 206, 106, 6, 6, 106,
             106, 6, 101, 106, 106, 301, 306, 306, 0, 100],
        )

    def test_real_handoff_and_deadline(self):
        for r in ROWS:
            mode, strategy = divmod(r["request"], 100)
            self.assertRegex(r["trace"], SHA)
            self.assertEqual(r["mode"], 0 if r["before"] else min(mode, 2))
            self.assertEqual(r["height"], 720 if r["step"] in ("big", "high") else 540)
            self.assertGreaterEqual(r["after"], 56)
            self.assertGreater(r["cell_ns"], 0)
            self.assertGreater(r["close_ns"], 0)
            self.assertEqual(r["jobs"], 4 if strategy == 6 else 0)
            self.assertEqual(r["joined"], r["jobs"])
            if r["mode"]:
                self.assertGreater(r["join_ns"], 0)
                self.assertGreater(r["compile_ns"], 0)
                self.assertGreaterEqual(r["occupied"], 0)
                self.assertLess(r["occupied"], r["jobs"] or 1)
                if strategy != 6:
                    self.assertEqual(r["launch"], 0)
                elif r["mode"] == 2:
                    self.assertEqual(r["launch"], r["entry"])
                else:
                    self.assertLessEqual(r["launch"], r["entry"])
                if r["handoff"] is None:
                    self.assertEqual(r["step"], "seed")
                    self.assertEqual(r["merged"], r["save"])
                    self.assertLessEqual(r["merged"], r["compiled"])
                else:
                    self.assertEqual((r["compiled"], r["merged"]), (1, 1))
                    self.assertLess(r["launch"], r["handoff"])
                    self.assertLessEqual(r["handoff"] - r["launch"], 90)
                    self.assertLess(r["handoff"], r["n"])
                    self.assertGreater(r["merge_ns"], 0)
                    if r["first_us"] is not None:
                        self.assertGreater(r["busy_switch_us"], 0)
                        self.assertGreater(r["gpu_switch_us"], 0)
            else:
                for k in ("launch", "occupied", "handoff", "join_ns", "compile_ns", "merged", "merge_ns"):
                    self.assertIsNone(r[k])
            if r["step"] == "seed":
                self.assertEqual([r[k] for k in ("n", "entry", "locks", "posts")], [6, None, 0, 0])
                continue
            self.assertEqual(r["locks"], r["n"] - r["entry"])
            self.assertGreaterEqual(r["entry"], 7)
            if not r["jobs"]:
                self.assertEqual(r["entry"], 7)
            if r["first_us"] is None:
                self.assertEqual(r["n"], 24)
                self.assertEqual(r["posts"], 14 if r["plan"] == "11" else 0)
            else:
                self.assertEqual((r["n"], r["plan"]), (192, "11"))
                self.assertLess(r["first_us"], r["entry_us"])
                self.assertLess(r["entry_us"], r["first_post_us"])
                self.assertEqual(r["over"] == 0, r["peak_us"] * 60 <= 1000000)
                self.assertIn(r["posts"], range(r["locks"] - 8, r["locks"] - 2))

    def test_complete_render_digests_and_first_frames(self):
        old = json.loads(BASE)
        trial = old["trials"]["QI"]
        columns = old["columns"][trial["columns"]]
        source = [dict(zip(columns, row, strict=True)) for row in trial["rows"]]
        previous = {(r["height"], r["plan"]): (r["display"], r["first_frame"])
                    for r in source if r["display"] and r["program"] == "w3" and r["variant"] == 0}
        self.assertEqual(set(previous), {(540, "11"), (540, "00"), (720, "11")})
        for key in previous:
            rows = [r for r in ROWS if (r["height"], r["plan"]) == key and r["display"]]
            self.assertEqual([r["request"] for r in rows], [0, 100])
            self.assertEqual({(r["display"], r["initial"]) for r in rows}, {previous[key]})

    def test_interrupted_and_saved_cache(self):
        for i, save in ((18, 0), (21, 1)):
            seed, resume, warm = ROWS[i:i + 3]
            self.assertEqual([r["step"] for r in (seed, resume, warm)], ["seed", "partial", "warm"])
            self.assertEqual(seed["save"], save)
            self.assertEqual(seed["before"], 0)
            self.assertEqual(seed["after"], resume["before"])
            self.assertEqual(resume["after"], warm["before"])
            self.assertEqual((resume["mode"], warm["mode"]), (0, 0))
            self.assertIn(table(i, "Save" if save else "Skip", seed["handoff"] or "—",
                                f"{seed['join_ns'] / 1e6:.3f}", seed["after"],
                                f"{resume['cell_ns'] / 1e6:.3f}", f"{resume['first_us'] / 1000:.3f}",
                                f"{warm['cell_ns'] / 1e6:.3f}", f"{warm['first_us'] / 1000:.3f}"), PAGE)

    def test_matched_motion_and_per_input_cost(self):
        pairs = DATA["paired"]
        self.assertEqual(len(pairs), 8)
        self.assertEqual({p["indices"][1] for p in pairs}, {1, 3, 4, 10, 11, 12, 15, 16})
        for p in pairs:
            left, right = p["indices"]
            a, b = ROWS[left], ROWS[right]
            self.assertEqual((a["step"], a["height"]), (b["step"], b["height"]))
            self.assertEqual(a["request"], b["request"] % 100)
            self.assertEqual(a["mode"], 0)
            self.assertIn(b["mode"], (1, 2))
            self.assertGreaterEqual(p["matched"], 96)
            ids = sorted(set(range(72, 192)) - set(p["excluded"]))
            self.assertEqual(len(ids), p["matched"])
            self.assertGreater(ids[0], b["handoff"])
            for metric in ("gpu", "busy"):
                row = p[metric]
                self.assertEqual(len(row["diff"]), p["matched"])
                self.assertEqual(median(row["diff"]), row["delta"])
                self.assertEqual(len(row["medians"]), 2)
                self.assertGreater(min(row["medians"]), 0)
            self.assertIn(table(a["height"], f"{left},{right}", b["request"],
                                pair(a, b, "first_us"), pair(a, b, "first_post_us"),
                                f"{b['launch']} / {b['handoff']}", f"{b['busy_switch_us'] / 1000:.3f}",
                                f"{a['over']} / {b['over']}", p["matched"], p["gpu"]["delta"],
                                p["busy"]["delta"]), PAGE)

    def test_per_loop_and_startup_intervals(self):
        def early(window):
            return "—" if window is None else f"{window[0]} / {window[1]}"

        windows = []
        for p in DATA["paired"]:
            i, j = p["indices"]
            left, right = ROWS[i], ROWS[j]
            ids = sorted(set(range(72, 192)) - set(p["excluded"]))
            frames = dict(zip(ids, p["gpu"]["diff"], strict=True))
            loops = [median(x for position, x in frames.items() if lo <= position < lo + 24)
                     for lo in range(72, 192, 24)]
            windows.extend(loops)
            self.assertIn(table(f"{i},{j}", early(p["startup"]), early(p["handoff"]),
                                "/".join(map(str, loops))), PAGE)
            if right["jobs"]:
                self.assertIn(left["first_us"] - right["first_us"], range(122000, 125001))
                self.assertIn(right["first_post_us"] - left["first_post_us"], range(78000, 160501))
                self.assertLessEqual(right["busy_switch_us"] * 60, 1000000)
            else:
                self.assertEqual(right["entry"], right["handoff"])
                self.assertGreater(right["busy_switch_us"], 1000000)
        self.assertEqual((len(windows), min(windows), max(windows)), (40, -7.5, 10.0))

    def test_private_lifetime_and_replay_controls(self):
        cpu = DATA["cpu"]
        self.assertEqual(cpu["cases"], 15)
        self.assertEqual(cpu["native"], [73, 73])
        self.assertRegex(cpu["asan"], SHA)
        age = cpu["age"]
        self.assertTrue(age["software"])
        self.assertFalse(age["measured"])
        self.assertGreaterEqual(age["issue_to_decision_ns"], 500000000)
        self.assertEqual(age["entry"] - age["interruption"], 8)
        self.assertEqual([(r["probe"], r["timeout"]) for r in cpu["expiry"]], [("w3-3-11-206", 26)])
        cases = cpu["rollback"]["cases"]
        self.assertEqual(len(cases), 4)
        for case in cases:
            self.assertRegex(case["retry"], SHA)
            self.assertRegex(case["normal"], SHA)
            self.assertRegex(case["display"], SHA)
            self.assertEqual([row[0] for row in case["frames"]], [0, 1, 2, 7, 10, 11, 20, 23])
            for i, count, launched, adopted, committed, merged in case["frames"]:
                self.assertEqual(i, count)
                live = case["name"].endswith("-100")
                self.assertEqual((launched, adopted, merged), (int(live and i > 0),) * 3)
                self.assertEqual(committed, int(live and i > 1))


if __name__ == "__main__":
    unittest.main()
