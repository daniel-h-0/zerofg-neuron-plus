"""Check the archived RPC profiling numbers without hardware or game footage."""
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
ARCHIVE = ROOT / "measurements/evidence/turnip/polling.json"
DATA = json.loads(ARCHIVE.read_text(encoding="utf8"))
A = "poll_9999_us"
B = "driver"


def aggregate(replay, setting, key="graph", size="1280x720", profile=None):
    rows = [row for run in DATA["sessions"] if run["replay"] == replay
            and run["setting"] == setting and run["input_size"] == size
            for name, row in run["profiles"].items() if profile is None or name == profile]
    total = sum(row["calls"] for row in rows)
    cpu = [0, 0, 0]
    for row in rows:
        # The first probe printed integer means. The second one printed totals.
        amounts = row.get(f"sum_{key}_ns")
        if amounts is None:
            amounts = [x * row["calls"] for x in row[f"mean_{key}_ns"]]
        for i, ns in enumerate(amounts):
            cpu[i] += ns
    return total, sum(row["applied"] for row in rows), *(round(ns / total / 1e6, 3) for ns in cpu)


class Polling(unittest.TestCase):
    def test_profiles(self):
        self.assertEqual(DATA["order"], ["wall", "caller_cpu", "process_cpu"])
        self.assertEqual(DATA["warmup_calls"], 24)
        cases, workers, lanes = {}, {}, {}
        for run in DATA["sessions"]:
            key = run["replay"], run["input_size"]
            setting = run["setting"]
            self.assertIn(setting, (A, B))
            for name in ("worker_sha256", "other_inputs_sha256"):
                self.assertRegex(run[name], r"^[a-f0-9]{64}$")
            worker = workers.setdefault((key[0], setting), run["worker_sha256"])
            self.assertEqual(worker, run["worker_sha256"])
            inputs = cases.setdefault(key, run["other_inputs_sha256"])
            self.assertEqual(inputs, run["other_inputs_sha256"])
            self.assertIn("npu60", run["profiles"])
            for name, row in run["profiles"].items():
                self.assertRegex(row["log_sha256"], r"^[a-f0-9]{64}$")
                self.assertLessEqual(0, row["applied"])
                self.assertLessEqual(row["applied"], 92)
                self.assertGreater(row["calls"], 0)
                self.assertEqual(len(row["output_sha256"]), 1 if name.startswith("sr") else 2)
                output = lanes.setdefault((key, name), row["output_sha256"])
                self.assertEqual(output, row["output_sha256"])
                for digest in output:
                    self.assertRegex(digest, r"^[a-f0-9]{64}$")
                for label, times in row.items():
                    if label.endswith("_ns"):
                        self.assertEqual(len(times), 3)
                        self.assertTrue(all(type(t) is int and t > 0 for t in times))
                if "sum_service_ns" in row:
                    for inside, whole in zip(row["sum_graph_ns"], row["sum_service_ns"]):
                        self.assertGreaterEqual(whole, inside)
        for replay in DATA["replays"]:
            self.assertNotEqual(workers[replay, A], workers[replay, B])

    def test_same_source(self):
        self.assertEqual([run["setting"] for run in DATA["sessions"]
                          if run["replay"] == "same_source"], [A, B, B, A])
        # Samples, matched corrections, elapsed time, caller CPU, process CPU.
        self.assertEqual(aggregate("same_source", A), (390, 366, 1.277, 1.150, 1.169))
        self.assertEqual(aggregate("same_source", B), (392, 367, 1.308, 0.206, 0.213))

    def test_service(self):
        for size in ("1280x720", "960x540"):
            self.assertEqual([run["setting"] for run in DATA["sessions"]
                              if run["replay"] == "standard" and run["input_size"] == size],
                             [A, B, B, A])
        for size, mode, lane, n, elapsed, cpu, whole in (
            ("1280x720", A, "npu60", 197, 1.374, 1.281, 1.426),
            ("1280x720", B, "npu60", 196, 1.497, 0.368, 0.473),
            ("1280x720", A, "srnpu60", 192, 1.068, 0.983, 1.109),
            ("1280x720", B, "srnpu60", 192, 1.123, 0.231, 0.313),
            ("960x540", A, "npu60", 197, 1.037, 0.923, 1.057),
            ("960x540", B, "npu60", 197, 1.084, 0.265, 0.352),
            ("960x540", A, "srnpu60", 188, 0.767, 0.687, 0.821),
            ("960x540", B, "srnpu60", 187, 0.793, 0.223, 0.308),
        ):
            graph = aggregate("standard", mode, "graph", size, lane)
            service = aggregate("standard", mode, "service", size, lane)
            self.assertEqual((graph[0], graph[1], graph[2], graph[4], service[4]),
                             (n, 184, elapsed, cpu, whole))


if __name__ == "__main__":
    unittest.main()
