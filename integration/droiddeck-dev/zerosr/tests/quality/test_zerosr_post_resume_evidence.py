"""Recompute the temporary cell program's restart and interruption checks."""
from hashlib import sha256
import json
from pathlib import Path
from statistics import median
import unittest


ROOT = Path(__file__).resolve().parents[2] / "measurements"
FILES = ROOT / "evidence/turnip"
PAGE = (ROOT / "POST_CELL.md").read_text()
PRIOR = (FILES / "post-cell.json").read_bytes()
DATA = json.loads((FILES / "post-resume.json").read_text())
ROWS = [dict(zip(DATA["columns"], row, strict=True)) for row in DATA["rows"]]
SHA = r"^[0-9a-f]{64}$"


class ResumeEvidence(unittest.TestCase):
    def test_packet(self):
        self.assertEqual(DATA["prior"], sha256(PRIOR).hexdigest())
        self.assertEqual(DATA["version"], 1)
        self.assertEqual(len(ROWS), 17)
        self.assertEqual(len(set(DATA["columns"])), len(DATA["columns"]))
        self.assertEqual(len({r["trace"] for r in ROWS}), 17)
        self.assertEqual(sum(r["n"] for r in ROWS), DATA["frames"])
        self.assertEqual(sum(r["n"] for r in ROWS if r["display"]), DATA["readback"])
        self.assertEqual((DATA["frames"], DATA["readback"]), (1626, 48))
        self.assertEqual(len(DATA["pins"]), 12)
        for pin in DATA["pins"].values():
            self.assertRegex(pin, SHA)
        prior = json.loads(PRIOR)
        self.assertEqual(DATA["pins"]["replay"], prior["pins"]["replay"])
        controls = [dict(zip(prior["columns"], row, strict=True)) for row in prior["rows"]]
        reference = {(r["initial"], r["display"]) for r in controls
                     if r["display"] and r["height"] == 540 and r["plan"] == "11"}
        self.assertEqual(len(reference), 1)
        self.assertEqual({(r["initial"], r["display"]) for r in ROWS if r["display"]}, reference)
        self.assertEqual([r["request"] for r in ROWS],
                         [101, 106, 106, 401, 406, 406, 501, 501, 506, 506, 301, 306, 306, 601, 600, 701, 700])

    def test_marker_tracks_bytes_and_worker(self):
        previous = None
        for row in ROWS:
            for field in ("trace", "file"):
                self.assertRegex(row[field], SHA)
            arm, strategy = divmod(row["request"], 100)
            seed = row["step"] == "seed"
            restart = row["step"] in ("repeat", "partial", "pixel")
            self.assertEqual(row["n"], {0: 24, 1: 6, 6: 192}[strategy])
            self.assertEqual(row["before"], 0 if seed else previous["after"])
            self.assertEqual(row["header"], 0 if seed else previous["next"])
            self.assertEqual(row["header"], int(restart and arm != 3))
            self.assertEqual(row["reuse"], int(arm in (3, 4, 5, 7)))
            self.assertEqual(row["save"], int(seed and arm == 3))
            self.assertEqual(row["next"], int(strategy == 1 and not row["save"]))
            self.assertEqual(row["mode"], (2 if arm == 3 else 1)
                             if seed or (row["header"] and row["reuse"]) else 0)
            expected = {0}
            if strategy != 1:
                expected.add(row["entry"])
            if row["switch"] is not None:
                expected.add(row["switch"])
            self.assertEqual([i for i, _ in row["queue"]], sorted(expected))
            for i, pending in row["queue"]:
                self.assertEqual(pending, int(row["mode"] and (row["switch"] is None or i < row["switch"])))
            self.assertEqual([p for p, _ in row["status"]], [p for _, p in row["queue"]] + [0] * row["save"])
            self.assertEqual(row["status"][-1][0], row["next"])
            self.assertEqual(row["locks"], row["n"] - row["entry"])
            self.assertEqual(row["posts"], max(0, row["locks"] - 3))
            if strategy == 6:
                self.assertEqual(row["over"], 0)
                self.assertLess(row["first_us"], row["entry_us"])
                self.assertLess(row["entry_us"], row["motion_us"])
            if row["mode"]:
                self.assertGreater(row["compile_ns"], 0)
                self.assertGreater(row["join_ns"], 0)
                self.assertLess(row["occupied"], 4)
                self.assertLessEqual(row["launch"], row["entry"])
                self.assertEqual(row["merged"], int(strategy != 1 or row["save"]))
                if strategy == 1:
                    self.assertIsNone(row["switch"])
                else:
                    self.assertLess(row["launch"], row["switch"])
                    self.assertLessEqual(row["switch"] - row["launch"], 90)
            else:
                self.assertIsNone(row["switch"])
            previous = row
        for indices in ((0, 3, 6, 7, 13, 15), (1, 4, 8, 11), (2, 5, 9, 12), (14, 16)):
            self.assertEqual(len({ROWS[i]["file"] for i in indices}), 1)
        self.assertNotEqual(ROWS[0]["file"], ROWS[10]["file"])

    def test_tables_and_matched_intervals(self):
        def ms(v):
            return "—" if v is None else f"{v / 1000:.3f}"

        for i, name in ((1, "Control"), (4, "Resume"), (8, "Repeat"), (11, "Saved")):
            a, b = ROWS[i:i + 2]
            self.assertEqual((a["step"], b["step"]), ("partial", "warm"))
            self.assertEqual(b["mode"], 0)
            self.assertEqual(b["entry"], 7)
            self.assertIn(f"| {name} | {a['cell_ns'] / 1e6:.3f} | {ms(a['first_us'])} | {ms(a['motion_us'])} "
                          f"| {a['posts']} | {ms(a['switch_us'])} | {ms(b['first_us'])} | {ms(b['motion_us'])} |", PAGE)
        self.assertEqual(ROWS[4]["entry"], ROWS[1]["entry"] + 1)
        self.assertLess(ROWS[4]["motion_us"], ROWS[1]["motion_us"])
        self.assertEqual([p["indices"] for p in DATA["paired"]],
                         [[1, 4], [2, 5], [1, 8], [2, 9], [1, 11], [2, 12]])
        for pair in DATA["paired"]:
            self.assertEqual((pair["start"], pair["count"]), (72, 120))
            for j in pair["indices"]:
                a = ROWS[j]
                self.assertLess(max(a["entry"] + 3, a["switch"] or 0), pair["start"])
                self.assertEqual(a["n"], pair["start"] + pair["count"])
            for field in ("gpu", "busy"):
                part = pair[field]
                self.assertEqual(len(part["diff"]), pair["count"])
                self.assertEqual(median(part["diff"]), part["delta"])

    def test_software_controls(self):
        cpu = DATA["cpu"]
        self.assertFalse(cpu["measured"])
        self.assertEqual(cpu["cases"], 17)
        self.assertEqual(cpu["scheduler"], [157, 157])
        self.assertEqual(cpu["writes"], [8, 8])
        self.assertRegex(cpu["old_build"], SHA)
        for key in ("stale", "previous", "expired"):
            self.assertRegex(cpu[key]["trace"], SHA)
        self.assertGreater(cpu["expired"]["elapsed_ns"], 1500000000)
        self.assertEqual(cpu["previous"]["source"], 0)
        for key in ("stale", "previous"):
            self.assertGreaterEqual(cpu[key]["age_ns"], 500000000)
        self.assertEqual((cpu["stale"]["source"], cpu["stale"]["resume"]), (93, 101))


if __name__ == "__main__":
    unittest.main()
