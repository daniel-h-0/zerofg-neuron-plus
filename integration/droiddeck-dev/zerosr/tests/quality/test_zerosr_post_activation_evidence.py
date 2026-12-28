"""Reproduce the Cell shader inputs and paired Android replay measurements."""
import hashlib
import json
from pathlib import Path
import re
import runpy
from statistics import mean, median
import struct
import unittest


BASE = Path(__file__).resolve().parents[2]
ROOT = BASE / "measurements/evidence"
RAW = (ROOT / "post-activation.json").read_bytes()
DATA = json.loads(RAW)
HEX = r"^[0-9a-f]{64}$"


def fingerprint(record):
    return hashlib.sha256(json.dumps(record, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


class ActivationEvidence(unittest.TestCase):
    def test_model_and_recipe(self):
        self.assertEqual(hashlib.sha256(RAW).hexdigest(), "b9b44aea7c7a9fab845aa11543d46f79524160c76313c92ba1fbb5def279f77a")
        recipe = ROOT / "cell_variants.py"
        pins = DATA["pins"]
        self.assertEqual(hashlib.sha256(recipe.read_bytes()).hexdigest(), pins["recipe"])
        make = runpy.run_path(str(recipe))["generate"]
        previous = (ROOT / "post-drivers.json").read_bytes()
        self.assertEqual(hashlib.sha256(previous).hexdigest(), pins["baseline"])
        control = json.loads(previous)
        self.assertEqual(DATA["implementation"], control["revision"])
        for name, key in (("540", "input"), ("labels", "labels")):
            self.assertEqual(pins[name], control["pins"][key])
        self.assertEqual(DATA["variants"]["ctl"]["exe"], control["pins"]["arm0"])
        self.assertEqual(len(set(pins.values())), len(pins))
        for digest in pins.values():
            self.assertRegex(digest, HEX)
        groups = [0]
        for i in range(11):
            groups.extend(range(276 + 19 * i, 276 + 19 * (i + 1)))
            groups.append(89 + i)
            groups.extend(range(100 + 16 * i, 100 + 16 * (i + 1)))
        groups.extend(range(1, 89))
        self.assertEqual(sorted(groups), list(range(485)))
        variants = DATA["variants"]
        self.assertEqual(set(variants), {"ctl", "fctl", "afp2", "fafp2", "fafp3"})
        for field in ("exe", "cell", "source"):
            self.assertEqual(len({v[field] for v in variants.values()}), len(variants))
        for key, variant in variants.items():
            material = make(BASE / "compositor", key, DATA)
            shader = material["zsr_cells.frag"]
            self.assertEqual("max(v, v * slope)" in shader, key.startswith("f"))
            self.assertEqual(variant["host"], variants["ctl"]["host"])
            self.assertEqual(len(variant["host"]), 2)
            if "order" in variant:
                self.assertEqual(variant["order"], fingerprint(groups))
                self.assertEqual(variant["spatial"], variants["afp2"]["spatial"])
                width = int(key[-1])
                self.assertIn(f"j={36 * (11 % width)}; j<396; j+={36 * width}", shader)
                self.assertIn("memcpy(packed + 4 * 397, d + 4, 88 * 16)", material["zsr_spatial.h"])
            else:
                self.assertIn(key, ("ctl", "fctl"))
                self.assertEqual(variant["spatial"], variants["ctl"]["spatial"])
        with self.assertRaises(ValueError):
            make(BASE / "compositor", "unguarded", DATA)
        with self.assertRaises(ValueError):
            make(BASE / "compositor", "fctl", {**DATA, "weights": "changed"})

    def test_fixed_activation(self):
        raw = (BASE / "compositor/zsr_weights.h").read_bytes()
        self.assertEqual(hashlib.sha256(raw).hexdigest(), DATA["weights"])
        values = [float(x) for x in re.findall(rb"(-?\d\.\d+e[+-]\d+)f", raw)]
        self.assertEqual(len(values), 6 * 485 * 4)
        indices = list(range(17 * 4, 21 * 4)) + list(range(85 * 4, 100 * 4))
        slopes = [struct.unpack("f", struct.pack("f", values[i]))[0] for i in indices]
        for table in range(1, 6):
            self.assertFalse(any(values[table * 485 * 4 + i] for i in indices))
        info = DATA["activation"]
        self.assertEqual(len(slopes), 76)
        self.assertEqual(info["range"], [min(slopes), max(slopes)])
        self.assertTrue(all(-1 <= x <= 1 for x in slopes))
        self.assertEqual(info["negative"], sum(x < 0 for x in slopes))
        self.assertEqual(info["elements"], 2 * 31 * 1024 * len(slopes))
        self.assertEqual((info["numeric"], info["sign"]), (0, 228))

    def test_readback_failures_have_no_scores(self):
        self.assertEqual(set(DATA["driver"]), {"turnip", "system"})
        attempts = DATA["rejected"]
        self.assertEqual([(a["driver"], a["rows"][-1]["arm"]) for a in attempts],
                         [("turnip", "fafp3"), ("system", "fctl"), ("system", "fafp2")])
        controls = {}
        for run in attempts:
            rows = run["rows"]
            self.assertNotIn("pairs", run)
            self.assertEqual(run["frames"], 24 * len(rows))
            self.assertEqual(run["locks"], 17 * len(rows))
            self.assertEqual(run["motion"], 14 * len(rows))
            self.assertRegex(run["report"], HEX)
            self.assertEqual(rows[0]["arm"], "ctl")
            for i, row in enumerate(rows):
                self.assertEqual(row["height"], 540)
                for field in ("full", "first"):
                    self.assertEqual(row[field + "_match"], row[field] == rows[0][field])
                    self.assertEqual(row[field + "_match"], i != len(rows) - 1)
                    self.assertEqual(rows[0][field], controls.setdefault((run["driver"], field), rows[0][field]))
        self.assertNotEqual(controls["system", "full"], controls["turnip", "full"])

    def test_aligned_picture_and_counter_coverage(self):
        self.assertEqual((DATA["hz"], DATA["gpu"], DATA["output"], DATA["tail"]), (60, 615000000, [1920, 1080], [72, 192]))
        displays = {}
        self.assertEqual(set(DATA["accepted"]), {"fctl", "fafp2"})
        for key, run in DATA["accepted"].items():
            rows = [dict(zip(DATA["columns"], r, strict=True)) for r in run["rows"]]
            self.assertEqual(len(rows), 12)
            self.assertEqual(len({r["check"] for r in rows}), 12)
            self.assertEqual((run["frames"], run["locks"], run["motion"], run["display_frames"]), (1632, 1548, 1504, 96))
            self.assertEqual(sum(r["locks"] for r in rows), run["locks"])
            self.assertEqual(sum(r["posts"] for r in rows), run["motion"])
            for i, row in enumerate(rows):
                h, b = row["height"], row["order"]
                self.assertIn(row["key"], ("ctl", key))
                self.assertIn(h, (540, 720))
                self.assertEqual(i // 4, b)
                n = 192 if b else 24
                first = 11 if b else 10
                verdict = 55 if b and h == 720 else n
                stamps = [[j, j % 4, int(j >= verdict), max(j - 6, 0), j + 1, int(j >= first), 615000000]
                          for j in range(n)]
                self.assertEqual(row["alignment"], fingerprint(stamps))
                self.assertEqual((row["locks"], row["posts"], row["verdict"]), (n - 7, n - first, verdict))
                if b:
                    self.assertEqual((row["initial"], row["full"]), (None, None))
                    self.assertGreater(row["motion_us"], row["first_us"])
                    self.assertEqual(len(row["busy_us"]), 120)
                    self.assertEqual(len(row["gpu_us"]), 120)
                else:
                    self.assertEqual(row["busy_us"] + row["gpu_us"], [])
                    self.assertEqual((row["first_us"], row["motion_us"]), (None, None))
                    for field in ("initial", "full"):
                        self.assertRegex(row[field], HEX)
                        self.assertEqual(row[field], displays.setdefault((field, h), row[field]))
            self.assertEqual({(r["height"], r["key"], r["order"]) for r in rows},
                             {(h, k, b) for h in (540, 720) for k in ("ctl", key) for b in range(3)})

    def test_paired_motion_windows(self):
        for key, run in DATA["accepted"].items():
            rows = [dict(zip(DATA["columns"], r, strict=True)) for r in run["rows"]]
            self.assertEqual([p["indices"] for p in run["pairs"]], [[4, 5], [7, 6], [8, 9], [11, 10]])
            for pair in run["pairs"]:
                a, b = (rows[i] for i in pair["indices"])
                self.assertEqual((a["key"], b["key"]), ("ctl", key))
                self.assertEqual(a["alignment"], b["alignment"])
                self.assertEqual(pair["cell_ms"], [a["cell_ns"] / 1e6, b["cell_ns"] / 1e6])
                self.assertEqual((a["height"], a["order"]), (b["height"], b["order"]))
                if key == "fafp2":
                    self.assertGreater(a["cell_ns"] - b["cell_ns"], 98_000_000)
                    self.assertGreater(a["first_us"] - b["first_us"], 97_000)
                    self.assertGreater(a["motion_us"] - b["motion_us"], 96_000)
                for field in ("gpu_us", "busy_us"):
                    u, v = a[field], b[field]
                    delta = [right - left for left, right in zip(u, v, strict=True)]
                    stats = pair[field]
                    self.assertEqual([stats["control"], stats["candidate"]], [median(u), median(v)])
                    self.assertEqual(stats["p95"], [sorted(u)[113], sorted(v)[113]])
                    self.assertEqual(stats["count"], len(delta))
                    self.assertEqual(stats["mean"], mean(delta))
                    self.assertEqual(stats["delta"], median(delta))
                    self.assertEqual(stats["faster"], sum(x < 0 for x in delta))
                    self.assertEqual(stats["cycles"], [median(delta[i:i + 24]) for i in range(0, 120, 24)])
                    if field == "gpu_us":
                        self.assertLess(max(stats["cycles"]), 0)


if __name__ == "__main__":
    unittest.main()
