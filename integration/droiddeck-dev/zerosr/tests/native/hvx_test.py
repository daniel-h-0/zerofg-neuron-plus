"""Check the archived Neuron+ worker comparisons without a device or footage."""
import json
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[2]
DATA = json.loads((ROOT / "measurements/evidence/turnip/hvx.json").read_text(encoding="utf8"))


class WorkerReplay(unittest.TestCase):
    def test_matrix(self):
        self.assertEqual(DATA["schema"], 1)
        self.assertEqual(DATA["timing_unit"], "us")
        self.assertEqual(DATA["tick_rate_hz"], 19_200_000)
        self.assertEqual(DATA["warmup_sources"], 32)
        self.assertEqual(DATA["timing_columns"], [
            "samples", "search_saved_median", "plan_saved_median", "owner_saved_median",
            "search_faster", "plan_faster", "owner_faster",
        ])
        self.assertEqual(set(DATA["worker_sha256"]), {"control", "plan", "turn", "both"})
        self.assertEqual(len(set(DATA["worker_sha256"].values())), 4)
        self.assertEqual(set(DATA["trace_other_inputs_sha256"]), {"32", "128"})
        self.assertNotEqual(DATA["trace_sha256"], DATA["timeline"]["replay_sha256"])
        cases = DATA["trace"]
        self.assertCountEqual([(c["frames"], c["profile"]) for c in cases],
                              [(n, k) for n in (32, 128) for k in ("npu60", "npu60j")])
        logs = set()
        for case in cases + [DATA["timeline"]]:
            self.assertEqual(set(case["saved_sha256"]), {"real", "mid"})
            for digest in case["saved_sha256"].values():
                self.assertRegex(digest, r"^[0-9a-f]{64}$")
            for run in case["runs"]:
                self.assertEqual(run["misses"], sorted(set(run["misses"])))
                self.assertTrue(all(0 <= i < case["pairs"] for i in run["misses"]))
                self.assertRegex(run["log_sha256"], r"^[0-9a-f]{64}$")
                logs.add(run["log_sha256"])
        self.assertEqual(len(logs), 28)

    def test_timing_ranges(self):
        cells, applied = {}, {}
        for case in DATA["trace"]:
            loop = case["frames"] == 32
            order = ["control", "plan", "plan", "control"]
            if loop:
                order = ["control", "turn", "plan", "plan", "turn", "control", "both", "both"]
            self.assertEqual([r["worker"] for r in case["runs"]], order)
            self.assertEqual(case["pairs"], 96 if loop else 92)
            for i, run in enumerate(case["runs"]):
                label = run["worker"]
                self.assertEqual(run["repeat"], order[:i + 1].count(label))
                key = case["frames"], label
                applied[key] = applied.get(key, 0) + case["pairs"] - len(run["misses"])
                self.assertEqual("ordinary" in run, label != "control")
                self.assertEqual("wrap" in run, label != "control" and loop)
                for region in ("ordinary", "wrap"):
                    if region not in run:
                        continue
                    row = run[region]
                    self.assertEqual(len(row), 7)
                    self.assertEqual(row[0], 3 if region == "wrap" else (93 if loop else 92))
                    self.assertTrue(all(0 <= k <= row[0] for k in row[4:]))
                    cells.setdefault((*key, region), []).append(row)
        self.assertEqual(applied, {(128, "control"): 367, (128, "plan"): 367,
                                   (32, "control"): 372, (32, "turn"): 370,
                                   (32, "plan"): 372, (32, "both"): 373})

        def stats(group, column):
            values = [r[column] for r in group]
            return (len(group), round(min(values)), round(max(values)),
                    sum(r[column + 3] for r in group), sum(r[0] for r in group))

        self.assertEqual(stats(cells[128, "plan", "ordinary"], 2), (4, 283, 290, 368, 368))
        self.assertEqual(stats(cells[32, "plan", "ordinary"], 2), (4, 279, 284, 372, 372))
        self.assertEqual(stats(cells[32, "turn", "wrap"], 1), (4, 452, 475, 12, 12))
        self.assertEqual(stats(cells[32, "both", "ordinary"], 3), (4, 304, 314, 367, 372))
        self.assertEqual(stats(cells[32, "both", "wrap"], 3), (4, 680, 759, 12, 12))

    def test_timeline_comparison(self):
        case = DATA["timeline"]
        self.assertEqual((case["first"], case["length"], case["pairs"]), (12, 12, 96))
        runs = case["runs"]
        self.assertEqual([r["worker"] for r in runs], ["control", "both", "both", "control"])
        for row in runs:
            self.assertEqual(row["timeline_submissions"], 128)
            self.assertEqual(row["timeline_applied"], 123)
            self.assertEqual(row["rpc_calls"], 127)
            self.assertEqual(row["misses"], [1, 33, 65])
            self.assertLess(abs(row["total_median_ms"] - 21.9), .1)

        def mean_ms(worker):
            group = [r for r in runs if r["worker"] == worker]
            return sum(r["owner_ns"] for r in group) / sum(r["rpc_calls"] for r in group) / 1e6

        self.assertAlmostEqual(mean_ms("control"), 8.644, places=3)
        self.assertAlmostEqual(mean_ms("both"), 8.364, places=3)


SEARCH = json.loads((ROOT / "measurements/evidence/turnip/hvx-search.json").read_text(encoding="utf8"))


class MotionSearch(unittest.TestCase):
    def test_controls(self):
        self.assertEqual(SEARCH["worker_sha256"]["vote_turn"], DATA["worker_sha256"]["both"])
        self.assertEqual(set(SEARCH["worker_sha256"]), {"vote_turn", "sweep", "coarse"})
        self.assertEqual(len(set(SEARCH["worker_sha256"].values())), 3)
        for key in ("target", "turnip", "driver_sha256", "input", "output", "mode", "workers",
                    "depth", "warmup_sources", "owner_sha256", "htp_worker_sha256",
                    "htp_graph_sha256", "trace_sha256", "trace_saved_source", "trace_budget_us"):
            self.assertEqual(SEARCH[key], DATA[key])
        self.assertEqual(SEARCH["trace_other_inputs_sha256"], DATA["trace_other_inputs_sha256"]["128"])
        self.assertEqual((SEARCH["trace_frames"], SEARCH["trace_pairs"]), (128, 92))
        roles = {c["profile"]: c["saved_sha256"] for c in DATA["trace"] if c["frames"] == 128}
        self.assertCountEqual([c["profile"] for c in SEARCH["trace"]], ["npu60", "npu60j"])
        for case in SEARCH["trace"]:
            self.assertEqual(case["saved_sha256"], roles[case["profile"]])
        for key in ("first", "length", "saved_sha256", "replay_sha256", "other_inputs_sha256"):
            self.assertEqual(SEARCH["timeline"][key], DATA["timeline"][key])
        logs = {run["log_sha256"] for case in SEARCH["trace"] + [SEARCH["timeline"]]
                for run in case["runs"]}
        self.assertEqual(len(logs), 22)
        for digest in logs:
            self.assertRegex(digest, r"^[0-9a-f]{64}$")

    def test_continuous(self):
        expected = [(0, 1), (3, 2), (4, 5), (7, 6), (0, 5), (3, 6)]
        missed = []
        for case in SEARCH["trace"]:
            self.assertEqual([row["worker"] for row in case["runs"]], [
                "vote_turn", "sweep", "sweep", "vote_turn", "sweep", "coarse", "coarse", "sweep",
            ])
            self.assertEqual([(row["control"], row["candidate"]) for row in case["comparisons"]],
                             expected)
            for run in case["runs"]:
                for miss in run["misses"]:
                    self.assertEqual(run["worker"], "sweep")
                    self.assertEqual(miss["status"], 4)
                    self.assertGreater(miss["published_us"], SEARCH["trace_budget_us"])
                    missed.append((case["profile"], miss["index"]))
        self.assertCountEqual(missed, [("npu60", 65)] + [("npu60j", i) for i in (37, 49, 57, 67, 78)])

        def summary(start):
            pairs = [(case["runs"], row) for case in SEARCH["trace"]
                     for row in case["comparisons"][start:start + 2]]
            result = []
            for key in ("search", "owner"):
                times = [row[key + "_median_saved_us"] for _, row in pairs]
                result.extend((round(min(times)), round(max(times)),
                               sum(row[key + "_faster"] for _, row in pairs)))
            for arm in ("control", "candidate"):
                result.append(sum(SEARCH["trace_pairs"] - len(runs[row[arm]]["misses"])
                                  for runs, row in pairs))
            return tuple(result)

        self.assertEqual(summary(0), (58, 72, 360, 37, 56, 318, 368, 368))
        self.assertEqual(summary(2), (136, 143, 368, 123, 171, 360, 362, 368))
        self.assertEqual(summary(4), (199, 205, 368, 159, 187, 364, 368, 368))

    def test_reversed_timeline(self):
        case = SEARCH["timeline"]
        runs = case["runs"]
        self.assertEqual([r["worker"] for r in runs],
                         ["vote_turn", "sweep", "coarse", "vote_turn", "coarse", "vote_turn"])
        self.assertEqual([case["pairs"] - len(r["misses"]) for r in runs], [93, 93, 95, 93, 93, 93])
        for r in runs:
            self.assertEqual((r["rpc_calls"], r["timeline_submissions"]), (127, 128))
            self.assertEqual(r["timeline_applied"], 126 - len(r["misses"]))
        for name, expected in (("vote_turn", 8.243), ("sweep", 8.197), ("coarse", 8.070)):
            group = [r for r in runs if r["worker"] == name]
            mean = sum(r["owner_ns"] for r in group) / sum(r["rpc_calls"] for r in group)
            self.assertAlmostEqual(mean / 1e6, expected, places=3)
        self.assertLess(runs[2]["owner_ns"], runs[3]["owner_ns"])
        self.assertLess(runs[4]["owner_ns"], runs[5]["owner_ns"])


if __name__ == "__main__":
    unittest.main()
