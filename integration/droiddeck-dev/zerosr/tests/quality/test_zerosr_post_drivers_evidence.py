"""Audit the driver cache comparison, preparation times and file transitions."""
from hashlib import sha256
import json
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2] / "measurements"
PAGE = (ROOT / "POST_CACHE.md").read_text()
RAW = (ROOT / "evidence/post-drivers.json").read_bytes()
DATA = json.loads(RAW)
ROWS = [dict(zip(DATA["columns"], row, strict=True)) for row in DATA["rows"]]
HEX = r"^[0-9a-f]{64}$"


class DriverEvidence(unittest.TestCase):
    def test_inputs(self):
        self.assertEqual(sha256(RAW).hexdigest(), "bd6e93cf3654aac221f2bf6deb72fc58a74d5bde6bacbe008d50af4e83f47db6")
        self.assertEqual(DATA["version"], 1)
        self.assertFalse(DATA["synthetic"])
        self.assertRegex(DATA["artifact"], r"^sr-qu-\d{8}T\d{6}Z$")
        self.assertEqual(DATA["revision"], "d1da999256358770f9d321cff2a40bb3e4fc57c8")
        self.assertEqual(len(DATA["pins"]), 15)
        for digest in [*DATA["pins"].values(), *DATA["control"].values()]:
            self.assertRegex(digest, HEX)
        control = DATA["control"]
        for flag in ("default", "odd", "off"):
            self.assertEqual(control[flag], control["snapshot"])
        self.assertEqual(len({control[f] for f in ("on", "all", "default")}), 3)
        self.assertNotEqual(DATA["pins"]["arm0"], DATA["pins"]["arm1"])
        self.assertEqual(DATA["cpu"]["inputs"], [24] * 4)
        self.assertEqual(DATA["cpu"]["loaded"], [0, 32, None, None])
        for field in ("display", "legacy", "crop"):
            self.assertRegex(DATA["cpu"][field], HEX)
        self.assertNotEqual(DATA["cpu"]["crop"], DATA["pins"]["input"])
        for name, key, version in (("turnip", 18, 109457507), ("system", 8, 2150252597)):
            driver, v, vendor, device, abi = DATA["hardware"][name]
            self.assertEqual((driver, v, vendor, abi), (key, version, 0x5143, 8))
            self.assertGreater(device, 0)

    def test_inputs_and_images_repeat_by_driver(self):
        self.assertEqual(len(ROWS), 20)
        self.assertEqual(DATA["frames"], len(ROWS) * 24)
        self.assertEqual(DATA["locks"], sum(row["locks"] for row in ROWS))
        self.assertEqual(DATA["motion"], sum(row["motion"] for row in ROWS))
        self.assertEqual(len({row["check"] for row in ROWS}), 20)
        for driver in ("system", "turnip"):
            runs = [row for row in ROWS if row["driver"] == driver]
            self.assertEqual(len(runs), 10)
            self.assertEqual(len({tuple(row["pixel"]) for row in runs}), 1)
            for row in runs:
                self.assertEqual((row["locks"], row["motion"]), (17, 14))
                self.assertEqual(len(row["pixel"]), 2)
                for digest in row["pixel"] + [row["check"]]:
                    self.assertRegex(digest, HEX)

    def test_file_continuity(self):
        files = DATA["files"]
        self.assertEqual(DATA["slots"], ["legacy", "system", "turnip"])
        self.assertEqual(len({digest for size, digest in files}), len(files))
        for size, digest in files:
            self.assertTrue(56 <= size <= 4194328)
            self.assertRegex(digest, HEX)
        self.assertEqual({f for row in ROWS for f in row["files"] if f is not None},
                         set(range(len(files))))
        for start, other, offset in [("turnip", "system", 0), ("system", "turnip", 10)]:
            runs = ROWS[offset:offset + 10]
            before = [None] * 3
            for k, row in enumerate(runs):
                expected = other if k in (2, 5, 7) else start
                stage = "off cold replace replace migrate cold warm warm warm rollback".split()[k]
                self.assertEqual((row["driver"], row["stage"]), (expected, stage))
                self.assertEqual(row["slot"], int(k == 0 or 4 <= k <= 8))
                self.assertEqual(row["policy"], int(k > 0))
                self.assertEqual(row["close"], int(k in (2, 3, 6, 7, 9)))
                self.assertEqual(row["migrated"], int(k == 4))
                dest = DATA["slots"].index(expected) if row["slot"] else 0
                after = row["files"]
                self.assertEqual(len(after), 3)
                source = 0 if k in (4, 9) else dest
                wanted = files[before[source]][0] - 24 if k in (4, 6, 7, 8, 9) else 0
                self.assertEqual(row["loaded"], wanted)
                if k == 0:
                    self.assertEqual(after, before)
                    self.assertFalse(row["queue"] or row["writes"] or row["open_ns"])
                    continue
                for i in range(3):
                    if i != dest:
                        self.assertEqual(after[i], before[i])
                if k < 6:
                    self.assertNotEqual(after[dest], before[dest])
                self.assertEqual(len(row["open_ns"]), 2)
                self.assertGreater(min(row["open_ns"]), 0)
                self.assertLess(sum(row["open_ns"]), row["spatial_ns"])
                self.assertEqual([item[0] for item in row["queue"]], [0, 7])
                pending = []
                for frame, n, replaced in row["queue"]:
                    self.assertIn(replaced, (0, 1))
                    if replaced:
                        self.assertEqual(frame, 7)
                        pending.pop()
                    pending.append(n)
                writes = row["writes"]
                self.assertEqual(len(writes), len(pending) + row["close"])
                self.assertEqual([v[0] for v in writes[:len(pending)]], pending)
                self.assertEqual(files[after[dest]][0], writes[-1][0] + 24)
                for n, changed, duration in writes:
                    self.assertTrue(32 <= n <= 4194304)
                    self.assertIn(changed, (0, 1))
                    self.assertGreater(duration, 0)
                if not any(w[1] for w in writes):
                    self.assertEqual(after, before)
                before = after

    def test_preparation_table(self):
        for row in ROWS:
            self.assertGreater(row["close_ns"], 0)
            for stage in ["spatial", "entry"]:
                self.assertTrue(0 < row[stage + "_build_ns"] <= row[stage + "_ns"])
            self.assertEqual(row["total_ns"], row["spatial_ns"] + row["entry_ns"])
            self.assertEqual(len(row["builds_ns"]), 25)
            self.assertGreater(min(row["builds_ns"]), 0)
            self.assertEqual(sum(row["builds_ns"][:6]), row["spatial_build_ns"])
            self.assertEqual(sum(row["builds_ns"][6:]), row["entry_build_ns"])
        self.assertEqual(len(set(DATA["programs"])), 25)
        self.assertEqual(DATA["programs"][7], "zero_acc_coarse")
        self.assertEqual(DATA["programs"][-1], "zero_post_motion")
        for offset in (0, 10):
            runs = ROWS[offset:offset + 10]
            for k in (2, 3):
                shared = runs[k]
                separate = runs[7 if k == 2 else 6]
                self.assertEqual(shared["driver"], separate["driver"])
                values = [shared["total_ns"], separate["total_ns"], separate["spatial_ns"],
                          separate["entry_ns"], sum(separate["open_ns"])]
                line = [runs[0]["driver"].title(), shared["driver"].title()]
                line.extend(f"{value / 1e6:.3f}" for value in values)
                self.assertIn("| " + " | ".join(line) + " |", PAGE)
            for k in (4, 8, 9):
                self.assertEqual(runs[k]["driver"], runs[0]["driver"])
                self.assertGreater(runs[k]["loaded"], 0)


    def test_cold_migration_repeat_and_rollback(self):
        def ms(n):
            return f"{n / 1e6:,.3f}"

        for i in (4, 5, 8, 9, 14, 15, 18, 19):
            self.assertIn(ms(ROWS[i]["total_ns"]), PAGE)
        system = [ROWS[i] for i in (7, 16)]
        self.assertEqual([r["driver"] for r in system], ["system", "system"])
        for i in (7, 24):
            pair = sorted(row["builds_ns"][i] for row in system)
            self.assertIn("–".join(map(ms, pair)), PAGE)
        for row in system:
            peaks = sorted(range(6, 25), key=row["builds_ns"].__getitem__, reverse=True)
            self.assertEqual(peaks[:2], [7, 24])
        bounds = sorted(row["entry_build_ns"] for row in system)
        self.assertIn("–".join(map(ms, bounds)), PAGE)
