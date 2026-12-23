"""Validate paired replay source tags and reject unverifiable current-source runs."""
import hashlib
import json
from pathlib import Path
import re
import runpy
import sys
import tempfile
import unittest

METRICS = runpy.run_path(str(Path(__file__).resolve().parents[2] / "suite/turnip_metrics.py"))
ARCHIVE = Path(__file__).resolve().parents[2] / "measurements/evidence/turnip/current.json"
PARALLEL = ARCHIVE.with_name("parallel.json")


def sha(path):
    with path.open("rb") as data:
        return hashlib.file_digest(data, "sha256").hexdigest()


def collect(root):
    """Score the two orders and the repeated 32-input sequence. Omit device paths and captures."""
    rows = []
    for folder in sorted(root.glob("run-*"), key=lambda p: p.stat().st_mtime_ns):
        if not (folder / "after.txt").is_file():
            raise ValueError("missing health check")
        manifest = (folder / "payload/sums").read_text().splitlines()
        common = sorted(line for line in manifest if not line.endswith(".conf"))
        for path in sorted(folder.glob("*.log")):
            result = METRICS["summarize"](path)
            name = result["profile"]
            log = path.read_text(encoding="utf8")
            prefix = re.findall(r"^early_fold requested=1 submitted=(\d+)$", log, re.M)
            if prefix != [str(result["pairs"] + 32)]:
                raise ValueError("incomplete early submission")
            kept = ("pairs", "inputs", "used", "total50", "total95", "interval95", "drains",
                    "first", "sequence", "grid_bits", "timeline_submissions", "timeline_applied",
                    "timeline_missed")
            if result.get("async_source") == 0:
                raise ValueError("requested parallel mode fell back to current frame")
            policy = "current" if result.get("same_source") else "early"
            rows.append({
                "input": result["input_size"], "profile": name,
                "policy": "parallel" if result.get("async_source") else policy,
                "payload_without_config": hashlib.sha256("\n".join(common).encode()).hexdigest(),
                "driver": (folder / "driver.txt").read_text().split()[-1],
                "log": sha(path),
                **{key: result[key] for key in kept if key in result},
                **{part: sha(folder / (name + "-" + part + ".rgba")) for part in ("real", "mid")},
            })
    return rows


class SourceTiming(unittest.TestCase):
    def test_parallel_replay(self):
        data = json.loads(PARALLEL.read_text())
        self.assertEqual(len(data), 16)
        self.assertEqual(len({row["log"] for row in data}), len(data))
        self.assertEqual({row["driver"] for row in data},
                         {row["driver"] for row in json.loads(ARCHIVE.read_text())})
        for row in data:
            for key in ("driver", "log", "real", "mid", "payload_without_config"):
                self.assertRegex(row[key], "^[a-f0-9]{64}$")
            self.assertEqual((row["inputs"], row["used"], row["pairs"], row["drains"]), (128, 92, 92, 0))
            self.assertTrue(0 < row["total50"] <= row["total95"])
            self.assertGreater(row["interval95"], 0)
            if row["policy"] == "parallel":
                self.assertTrue(row["pairs"] <= row["timeline_applied"] <= row["timeline_submissions"] <= 124)
                self.assertEqual(row["timeline_applied"] + row["timeline_missed"],
                                 row["timeline_submissions"])
            else:
                self.assertFalse(any(key.startswith("timeline_") for key in row))
        for size in ("1280x720", "960x540"):
            for profile in ("npu60", "npu60j"):
                rows = [r for r in data if r["input"] == size and r["profile"] == profile]
                order = ["parallel", "current"] if size == "1280x720" else ["current", "parallel"]
                self.assertEqual([row["policy"] for row in rows], order + order[::-1])
                for key in ("payload_without_config", "mid", "real"):
                    self.assertEqual(len({row[key] for row in rows}), 1)

    def test_device_comparisons(self):
        data = json.loads(ARCHIVE.read_text())
        self.assertEqual(len(data), 18)
        self.assertEqual(len({row["log"] for row in data}), len(data))
        self.assertEqual(len({row["driver"] for row in data}), 1)
        for row in data:
            for key in ("driver", "log", "real", "mid", "payload_without_config"):
                self.assertRegex(row[key], "^[a-f0-9]{64}$")
            self.assertEqual(row["drains"], 0)
            self.assertTrue(0 < row["total50"] <= row["total95"])
        for size in ("1280x720", "960x540"):
            for profile in ("npu60", "npu60j"):
                rows = [row for row in data if row["input"] == size and
                        row["profile"] == profile and row["inputs"] == 128]
                self.assertEqual(sorted(row["policy"] for row in rows), ["current"]*2 + ["early"]*2)
                for key in ("payload_without_config", "mid", "real"):
                    self.assertEqual(len({row[key] for row in rows}), 1)
                self.assertTrue(all(row["used"] == row["pairs"] == 92 for row in rows))
        loops = [row for row in data if row["inputs"] == 32]
        self.assertEqual({r["policy"]: r["used"] for r in loops}, {"early": 96, "current": 93})
        for key in ("payload_without_config", "mid", "real"):
            self.assertEqual(len({row[key] for row in loops}), 1)
        for row in loops:
            self.assertEqual((row["pairs"], row["first"], row["sequence"], row["grid_bits"]),
                             (96, 12, 12, 4095))

    def test_receipt(self):
        header = ("driver=18 name=turnip Mesa driver info=test gpu=Turnip 740\n"
                  "profile=npu60j frames=32 paced=1 depth=2 phase_fixture=1\n"
                  + METRICS["COLUMNS"] + "\nsample=15 grid=1 locked=1\n")
        delayed = "0,1,18,2,21,0,1,50,49,49,16,21,1\n1,2,30,3,35,0,0,51,0,50,18,35,1\n"
        current = "0,1,18,2,21,0,1,50,50,50,16,21,1\n1,2,30,3,35,0,0,51,0,51,18,35,1\n"
        early = "early_fold requested=1 submitted=34\n"
        signal = "same_source requested=1 submitted=34\n"
        footer = "grid=1 drains=0 skips_including_warmup=1\nPASS pairs=2\n"
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "npu60j.log"

            def read(body):
                path.write_text(header + body + footer, encoding="utf8")
                return METRICS["summarize"](path)

            self.assertEqual(read(delayed), read(delayed + early))
            result = read(current + early + signal)
            self.assertEqual((result["same_source"], result["current_prefixes"]), (1, 34))
            self.assertEqual((result["used"], result["dropped"]), (1, 1))
            full = current + early + signal
            timeline = "async_source requested=1 enabled=1 submitted=31 applied=29 missed=2\n"
            fallback = "async_source requested=1 enabled=0 submitted=0 applied=0 missed=0\n"
            self.assertEqual(read(full + timeline)["timeline_applied"], 29)
            self.assertEqual(read(full + fallback)["async_source"], 0)
            for bad in (delayed + early + timeline, current + timeline,
                        delayed + timeline, full + timeline * 2, full + timeline.replace("=29", "=25"),
                        full + timeline.replace("=31", "=41").replace("missed=2", "missed=12"),
                        full + timeline.replace("enabled=1", "enabled=0"),
                        full + fallback.replace("enabled=0", "enabled=1"),
                        delayed + early + signal, current + early, current + signal,
                        current + early + signal * 2, current + early * 2 + signal,
                        current + early + signal.replace("34", "32"),
                        current + (early + signal).replace("34", "35"),
                        current + (early + signal).replace("34", "0"),
                        current.replace("50,50,50", "50,49,50") + early + signal,
                        current.replace("51,0,51", "51,51,51") + early + signal):
                with self.subTest(body=bad), self.assertRaises(ValueError):
                    read(bad)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] in ("--replay", "--parallel"):
        path = PARALLEL if sys.argv[1] == "--parallel" else ARCHIVE
        if collect(Path(sys.argv[2])) != json.loads(path.read_text()):
            raise SystemExit(f"replay does not match {path.name}")
        del sys.argv[1:]
    unittest.main()
