"""Recheck the offscreen scheduling, rollback and one-bit loop experiments."""
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import unittest


ROOT = Path(__file__).resolve().parents[2]
FILES = ROOT / "measurements/evidence/turnip"
DATA = json.loads((FILES / "post-budget.json").read_bytes())
PAGE = (ROOT / "measurements/POST_BUDGET.md").read_text()
SHA = r"^[0-9a-f]{64}$"


def rows(name):
    trial = DATA["trials"][name]
    columns = DATA["columns"][trial["columns"]]
    return [dict(zip(columns, row, strict=True)) for row in trial["rows"]]


def table(*values):
    return "| " + " | ".join(map(str, values)) + " |"


def ms(value):
    return "—" if value is None else f"{value / 1000:.3f}"


class BudgetEvidence(unittest.TestCase):
    def test_pins_and_counts(self):
        base = (FILES / "post-start.json").read_bytes()
        self.assertEqual(DATA["baseline"], sha256(base).hexdigest())
        prior = json.loads(base)
        for k in ("driver", "clock_hz", "inputs", "source", "modules", "strip"):
            self.assertEqual(DATA[k], prior[k])
        self.assertIn("POST_BUDGET.md", (ROOT / "measurements/POST_START.md").read_text())
        for columns in DATA["columns"].values():
            self.assertEqual(len(columns), len(set(columns)))
        seen = set()
        for name, totals in {"QJ": (28, 3996, 144), "QR": (9, 1056, 96),
                             "QT": (9, 1080, 120), "QI": (26, 3276, 192)}.items():
            trial = DATA["trials"][name]
            records = rows(name)
            self.assertEqual(totals, (len(records), trial["frames"], trial["readback"]))
            self.assertEqual(trial["frames"], sum(r["n"] for r in records))
            self.assertEqual(trial["readback"], sum(r["n"] for r in records if r["display"]))
            for k in ("audit", "records", "host", "contract", "manifest", "runner"):
                self.assertRegex(trial[k], SHA)
            for program in trial["programs"].values():
                for value in program.values():
                    self.assertRegex(value, SHA)
            for r in records:
                self.assertIn(r["program"], trial["programs"])
                self.assertRegex(r["hash"], SHA)
                self.assertNotIn(r["hash"], seen)
                seen.add(r["hash"])
                self.assertGreaterEqual(r["locks"], r["posts"])
                self.assertGreaterEqual(r["cache_out"], 56)
                self.assertEqual(bool(r["cache_in"]), r["step"] in ("partial", "warm"))
                if r["rate"]:
                    self.assertIn(r["rate"], (40, 60))
                    self.assertIsNone(r["display"])
                    self.assertGreater(r["first_us"], 0)
                    if r["entry"] is not None:
                        self.assertGreater(r["entry_us"], r["first_us"])
                    if r["first_post_us"] and r["plan"] != "10":
                        self.assertGreater(r["first_post_us"], r["entry_us"])
                    if trial["columns"] == "start":
                        self.assertEqual(r["over"] > 0, r["slowest_us"] * r["rate"] > 1000000)
                        self.assertLessEqual(r["motion_1s"], min(r["frames_1s"], r["posts"]))
                        self.assertLessEqual(r["frames_1s"], r["n"])
                        self.assertEqual(r["motion_1s"] > 0, bool(r["first_post_us"] and r["first_post_us"] <= 1000000))
                else:
                    self.assertRegex(r["display"], SHA)
                    for k in ("busy_us", "entry_us", "first_us", "first_post_us", "over"):
                        self.assertIsNone(r[k])

    def test_build_jobs_and_cache_continuity(self):
        for trial in ("QJ", "QI"):
            arm = rows(trial)
            for i, r in enumerate(arm):
                if r["entry"] is None:
                    self.assertEqual((r["step"], r["n"], r["locks"]), ("seed", 6, 0))
                else:
                    self.assertEqual(r["locks"], r["n"] - r["entry"])
                    if r["plan"] == "11":
                        cap = r["locks"] - 3
                        self.assertLessEqual(r["posts"], cap)
                        self.assertGreaterEqual(r["posts"], cap - (5 if r["rate"] else 0))
                    else:
                        self.assertEqual(r["posts"], 0)
                if r["cache_in"]:
                    prev = arm[i-1]
                    self.assertEqual(prev["step"], "seed" if r["step"] == "partial" else "partial")
                    for key in ("program", "plan", "height"):
                        self.assertEqual(prev[key], r[key])
                    self.assertEqual(prev["cache_out"], r["cache_in"])
                jobs = {2: 3, 6: 4, 7: 4, 8: 3, 9: 3, 12: 4}.get(r["variant"], 0)
                self.assertEqual(r["jobs"], jobs)
                self.assertEqual(r["joined"], 0 if r["variant"] == 12 else jobs)
                self.assertEqual(r["late"], 0)
                if r["variant"] in (11, 12):
                    self.assertEqual(r["entry"], 11)
                if r["entry"] and r["rate"]:
                    self.assertLess(r["entry"], r["rate"] * 1.2)

    def test_start_table_and_same_entry_images(self):
        names = {0: "Control", 1: "Lazy", 2: "After 3", 7: "After 4", 6: "Lead 4",
                 10: "Control", 9: "After 3", 8: "Lead 3"}
        pictures = []
        readings = []
        for r in rows("QJ"):
            if r["display"]:
                pictures.append(r["display"])
                self.assertRegex(r["first_frame"], SHA)
                self.assertEqual(r["first_frame"], DATA["trials"]["QT"]["first"])
            if r["step"] in ("pace", "high", "partial", "warm"):
                route = r["step"].title() if r["step"] in ("partial", "warm") else names[r["variant"]]
                self.assertEqual(r["over"], int(not r["jobs"]))
                readings.append(table(r["height"], r["rate"], "Ordinary" if r["plan"] == "00" else "Motion",
                                      route, ms(r["first_us"]), r["entry"], ms(r["entry_us"]),
                                      ms(r["first_post_us"]), r["motion_1s"], r["posts"], r["over"]))
        self.assertEqual(len(readings), 20)
        self.assertIn("\n".join(readings), PAGE)
        base = json.loads((FILES / "post-start.json").read_bytes())
        prior = [dict(zip(base["columns"], r, strict=True)) for r in base["trials"]["QF"]["rows"]]
        for r in rows("QJ"):
            if r["display"]:
                self.assertEqual({r["display"]}, {x["display"] for x in prior if x["display"]
                                                 and x["plan"] == r["plan"] and x["entry"] == r["entry"]})
        self.assertEqual(len(pictures), 6)
        self.assertEqual(len(set(pictures)), 3)
        self.assertEqual(pictures[::2], pictures[1::2])

    def test_switch_history_and_cancellation(self):
        old = json.loads((FILES / "post-cache.json").read_bytes())["switch"]["display_sha256"]
        for trial in ("QR", "QT"):
            table_rows = []
            for r in rows(trial):
                if r["cancel"]:
                    self.assertFalse(r["merge"])
                if r["merge"]:
                    self.assertGreaterEqual(r["merge"], 8)
                    self.assertLessEqual(r["merge"], r["entry"])
                if trial == "QR":
                    if r["display"]:
                        self.assertEqual(r["display"], old[r["plan"]])
                    continue
                self.assertEqual(r["cycle_count"], max(0, r["bridged"] - 3))
                self.assertLessEqual(r["bridged"], r["held"])
                if r["bridged"]:
                    self.assertEqual(r["bridged"], r["held"])
                if r["rate"]:
                    self.assertEqual(r["first_post_us"] - r["entry_us"],
                                     r["new_post_us"] - r["request_to_entry_us"])
                    if r["bridged"]:
                        self.assertLess(r["cycle_us"], r["request_to_entry_us"])
                    else:
                        self.assertEqual(r["cycle_us"], r["new_post_us"])
                    label = {0: "Foreground", 1: "Spatial", 3: "Ordinary", 4: "Re-request"}[r["variant"]]
                    table_rows.append(table(r["switch"], label, r["entry"], r["held"], r["cycle_count"],
                                            ms(r["held_peak_us"]), ms(r["busy_us"]), ms(r["cycle_us"]),
                                            ms(r["new_post_us"]), r["posts"], r["over"]))
            if trial == "QT":
                self.assertEqual(len(table_rows), 5)
                self.assertIn("\n".join(table_rows), PAGE)
        foreground, spatial, bridge, _, _, bounce, lead, _, pending = rows("QT")
        self.assertEqual((foreground["cancel"], bounce["cancel"], bounce["entry"]), (12, 30, 40))
        self.assertEqual(bridge["entry"], bridge["merge"])
        self.assertEqual(bridge["locks"], foreground["locks"])
        self.assertEqual(spatial["locks"] + spatial["held"], foreground["locks"])
        self.assertGreater(bridge["new_post_us"], foreground["new_post_us"])
        self.assertLess(lead["merge"], lead["switch"])
        self.assertEqual(pending["bridged"], 5)
        for k in ("entry", "merge", "cancel"):
            self.assertIsNone(pending[k])

    def test_history_retry_controls(self):
        trial = DATA["trials"]["QT"]
        pair = rows("QT")
        self.assertEqual(pair[3]["display"], pair[4]["display"])
        self.assertEqual(pair[7]["display"], pair[8]["display"])
        self.assertEqual(trial["prefix24"], pair[7]["display"])
        self.assertEqual(len(trial["rollback"]), 2)
        self.assertEqual(len({k["display"] for k in trial["rollback"].values()}), 1)
        for record in trial["rollback"].values():
            self.assertRegex(record["display"], SHA)
            self.assertRegex(record["digest"], SHA)
            self.assertEqual([r[0] for r in record["restored"]], [19, 20, 23, 26, 27, 31, 35])
            for frame, submissions, valid, depth, tick, posts in record["restored"]:
                count = frame - (19 if frame < 26 else 26)
                self.assertEqual(submissions, frame)
                self.assertEqual(valid, int(count > 0))
                self.assertEqual(depth, min(4, count))
                self.assertEqual(tick, count + (5 if frame < 26 else 0))
                self.assertEqual(posts, max(0, frame - 29))

    def test_only_one_spirv_loop_word_changed(self):
        trial = DATA["trials"]["QI"]
        header = (ROOT / "compositor/zsr_cells_frag.h").read_text()
        words = [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{8})u", header)]
        binary = struct.pack(f"<{len(words)}I", *words)
        self.assertEqual(sha256(binary).hexdigest(), trial["shaders"]["ctl"])
        self.assertEqual(words[0], 0x07230203)
        i = 5
        offsets = []
        while i < len(words):
            length = words[i] >> 16
            self.assertGreater(length, 0)
            if words[i] & 65535 == 246:  # OpLoopMerge
                self.assertEqual(length, 4)
                offsets.append(i + 3)
            i += length
        self.assertEqual(i, len(words))
        delta = trial["loop"]
        self.assertEqual((delta["previous"], delta["current"]), (0, 2))
        self.assertEqual(offsets, [1906])
        self.assertEqual(offsets[0] * 4, delta["module_byte"])
        self.assertEqual(words[offsets[0]], 0)
        words[offsets[0]] = 2  # DontUnroll
        changed = struct.pack(f"<{len(words)}I", *words)
        self.assertEqual(sha256(changed).hexdigest(), trial["shaders"]["n1"])
        control, hint = (trial["programs"][k] for k in ("w3", "n3"))
        self.assertEqual(control, DATA["trials"]["QJ"]["programs"]["w3"])
        self.assertEqual(control["hook"], hint["hook"])
        self.assertEqual(control["replay"], hint["replay"])
        self.assertNotEqual(control["binary"], hint["binary"])

    def test_matched_motion_intervals_and_images(self):
        trial = DATA["trials"]["QI"]
        self.assertTrue(trial["exact"])
        self.assertIsNone(trial["fault"])
        records = rows("QI")
        paired = set()
        table_rows = []
        for p in trial["pairs"]:
            left, right = p["indices"]
            a, b = records[left], records[right]
            self.assertEqual((a["program"], b["program"]), ("w3", "n3"))
            for k in ("height", "plan", "variant", "rate", "step"):
                self.assertEqual(a[k], b[k])
            self.assertEqual(a["plan"], "11")
            self.assertEqual(a["rate"], 60)
            self.assertEqual(p["matched"], 120)
            self.assertEqual(len(p["loops"]), 5)
            self.assertTrue(all(d > 0 for d in p["loops"]))
            self.assertGreater(p["delta_gpu"], 0)
            self.assertGreater(p["delta_busy"], 0)
            self.assertEqual(a["over"], b["over"])
            self.assertEqual(b["over"], int(not b["jobs"]))
            if not a["cache_in"]:
                self.assertLess(b["cell_ns"] * 3, a["cell_ns"])
                self.assertLess(b["first_us"] + 110000, a["first_us"])
            role = "Control" if not a["variant"] else "Lead" if a["step"] in ("pace", "high") else a["step"].title()
            table_rows.append(table(a["height"], role, f"{left},{right}",
                                    f"{ms(a['first_us'])} / {ms(b['first_us'])}",
                                    f"{ms(a['first_post_us'])} / {ms(b['first_post_us'])}",
                                    p["matched"], p["delta_gpu"], p["delta_busy"]))
            paired.update((left, right))
        self.assertEqual(len(table_rows), 8)
        self.assertIn("\n".join(table_rows), PAGE)
        self.assertEqual(paired, {i for i, r in enumerate(records) if r["n"] == 192})
        pictures = {}
        for r in records:
            if r["display"]:
                key = (r["height"], r["plan"], r["variant"])
                pictures.setdefault(key, []).append((r["first_frame"], r["display"]))
        self.assertEqual(set(pictures), {(540, "00", 0), (540, "11", 0), (540, "11", 12), (720, "11", 0)})
        for values in pictures.values():
            self.assertEqual(len(values), 2)
            self.assertEqual(values[0], values[1])
        old = {r["display"] for r in rows("QJ") if r["display"]}
        self.assertEqual({r["display"] for r in records if r["height"] == 540 and r["display"]}, old)
