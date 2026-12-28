"""Recompute the laptop resize comparisons in RESIZING.md."""

import hashlib
import itertools
import json
import unittest
from pathlib import Path
from statistics import mean

DATA = (
    Path(__file__).resolve().parents[2]
    / "measurements/evidence/temporal"
)


def read(name):
    return json.loads((DATA / f"{name}.json").read_text())


def change(row, section):
    before, after = (row[k][section] for k in ("always", "adaptive"))
    return [100 * (after[i] / before[i] - 1) for i in range(2)] + [
        100 * (after[2] - before[2])
    ]


class ResizeEvidence(unittest.TestCase):
    def test_one_pixel_steps(self):
        single, jitter = (read(f"neighbor-{mode}") for mode in ("single", "jitter"))
        self.assertEqual(single["sha256"], jitter["sha256"])
        self.assertEqual(single["seeds"], jitter["seeds"])
        for data, expected in (
            (single, [(3.24, 15.06), (-1.68, -0.48), (-1.65, -0.39)]),
            (jitter, [(1.16, 7.21), (-0.45, 0.38), (-0.44, 0.47)]),
        ):
            self.assertEqual(data["offsets"], [-2, -1, 0, 1, 2])
            self.assertEqual(data["units"], ["rms", "p99"])
            self.assertEqual((data["gpu"], data["npu"]), (0, 0))
            self.assertEqual(data["frames"] - data["first"], 4)
            self.assertEqual(data["first"], 14 if data is jitter else 0)
            self.assertEqual(data["post"], 20 if data is jitter else None)
            self.assertEqual(data["accumulator"], data is jitter)
            self.assertEqual(
                set(data["changes"]), {"forest_walk", "town_turn", "mix_strafe"}
            )
            for arm, pair in zip(("full", "gpu", "npu"), expected, strict=True):
                diffs = []
                for camera in data["changes"].values():
                    for height, mode, axis in itertools.product(
                        (540, 720), ("raw", "aa"), "xy"
                    ):
                        steps = camera[f"{height}-{mode}-{axis}"][arm]
                        a, b, c, d = (rms for rms, _ in steps)
                        diffs.append(100 * ((b + c) / (a + d) - 1))
                self.assertEqual((round(mean(diffs), 2), round(max(diffs), 2)), pair)

    def test_lab13_worker_seams(self):
        anchors = read("workers-26")
        for phase, expected in (
            ("single", [(8.14, 38.21), (-0.88, 0.03), (-0.94, -0.15), (11.11, 42.48)]),
            ("jitter", [(5.09, 20.54), (-0.39, 0.23), (-0.45, 0.27), (5.46, 17.11)]),
        ):
            doc = read(f"neighbor-workers-{phase}")
            ref = read(f"neighbor-{phase}")
            self.assertEqual(
                doc["prior"],
                hashlib.sha256(
                    (DATA / f"neighbor-{phase}.json").read_bytes()
                ).hexdigest(),
            )
            for key in (
                "seeds",
                "units",
                "first",
                "frames",
                "accumulator",
                "offsets",
                "post",
                "gpu",
                "npu",
            ):
                self.assertEqual(doc[key], ref[key])
            programs = dict(doc["sha256"])
            lab = programs.pop("lab13")
            self.assertEqual(programs, ref["sha256"])
            for key, old in (
                ("worker", "original"),
                ("common", "common"),
                ("features", "features"),
            ):
                self.assertEqual(lab[key], anchors["binaries"][old])
            for root, size in (("zerosr20", "960x540"), ("zerosr15", "1280x720")):
                self.assertEqual(
                    [lab[root + "/" + part] for part in ("plan.txt", "quant.txt")],
                    anchors["models"][size],
                )
            self.assertEqual(set(doc["changes"]), set(ref["changes"]))
            controls = ("npu13", "general_npu", "general_gpu", "same_npu")
            effects = {k: [] for k in controls}
            for camera, cases in doc["changes"].items():
                self.assertEqual(set(cases), set(ref["changes"][camera]))
                self.assertEqual(len(set(doc["first_pass"][camera].values())), 4)
                for key, samples in cases.items():
                    for k in ("gpu", "npu"):
                        self.assertEqual(samples[k], ref["changes"][camera][key][k])
                    for name, base in (
                        ("general_gpu", "full"),
                        ("general_npu", "npu13"),
                    ):
                        self.assertEqual(samples[name][::3], samples[base][::3])
                    for name in controls:
                        a, b, c, d = (v[0] for v in samples[name])
                        effects[name].append(100 * ((b + c) / (a + d) - 1))
            self.assertEqual(
                [
                    (round(mean(effects[k]), 2), round(max(effects[k]), 2))
                    for k in controls
                ],
                expected,
            )

    def test_projection_window_and_settled_pictures(self):
        arms = {
            "gpu": [
                (-20.26, -37.52, 12.16),
                (-16.43, -32.80, 9.89),
                (-5.18, -11.51, 3.05),
                (-9.49, -17.63, 5.46),
                (-2.16, -2.72, 1.25),
            ],
            "base": [
                (-16.87, -34.72, 9.42),
                (-13.74, -30.76, 7.59),
                (-4.35, -10.85, 2.40),
                (-7.89, -16.63, 4.27),
                (-1.76, -2.54, 0.97),
            ],
        }
        cameras = ("town_turn", "forest_pan", "mix_stopgo", "scrub_walk")
        for name, expected in arms.items():
            data = read(f"resize-{name}")
            self.assertEqual(data["base"], name == "base")
            self.assertEqual(data["metrics"], ["err", "flick2", "detail"])
            self.assertEqual(data["binaries"], read("resize-gpu")["binaries"])
            rows = data["rows"]
            self.assertCountEqual(
                [(r["scene"], r["sequence"], r["hold"]) for r in rows],
                itertools.product(cameras, ("near", "far"), range(8)),
            )
            for r in rows:
                self.assertGreater(r["locked"], 0)
                self.assertEqual(r["settled_first"], 56 if r["hold"] > 4 else 52)
                left, right = r["settled_sha256"]
                self.assertRegex(left, "^[0-9a-f]{64}$")
                self.assertEqual(left, right)
                self.assertEqual(r["always"]["settled"], r["adaptive"]["settled"])
                if not r["hold"]:
                    self.assertEqual(r["always"]["burst"], r["adaptive"]["burst"])
            windows = [
                ("burst", 1, 4),
                ("burst", 5, 7),
                ("recovery", 1, 4),
                ("recovery", 5, 7),
                ("recovery", 0, 0),
            ]
            for (section, lo, hi), wanted in zip(windows, expected, strict=True):
                values = [change(r, section) for r in rows if lo <= r["hold"] <= hi]
                self.assertTrue(all(a < 0 and b < 0 for a, b, _ in values))
                self.assertEqual(
                    tuple(round(mean(col), 2) for col in zip(*values, strict=True)),
                    wanted,
                )

    def test_replacement_worker_launches(self):
        data = read("resize-start")
        old, new = "checkedlive", "guard7live"
        self.assertNotEqual(data["executables"][old], data["executables"][new])
        self.assertNotEqual(data["worker"], data["cancel_worker"])
        cases = [(rate, h) for rate in (30, 60, 120) for h in (0, 5, 6, 7)] + [(24, 0)]
        self.assertCountEqual(
            [(t["arm"], t["sequence"], (t["fps"], t["hold"])) for t in data["rows"]],
            itertools.product((old, new), ("near", "far"), cases),
        )
        for arm, expected, delay in ((old, (30, 14), 151), (new, (0, 0), 248)):
            rows = [t for t in data["rows"] if t["arm"] == arm]
            extras = []
            for r in rows:
                start, *transient, final = r["opening"]
                self.assertLess(start[-1], r["changes_start_us"])
                self.assertEqual(r["delay_us"], final[-1] - r["settled_us"])
                self.assertGreaterEqual(r["delay_us"], 100_000)
                for event in transient:
                    self.assertLessEqual(r["changes_start_us"], event[-1])
                    self.assertLess(event[-1], r["settled_us"])
                if r["hold"]:
                    extras.append(len(transient))
                else:
                    self.assertFalse(transient)
            self.assertEqual((sum(extras), sum(map(bool, extras))), expected)
            single = [r["delay_us"] for r in rows if not r["hold"] and r["fps"] == 30]
            self.assertEqual(round(mean(single) / 1000), delay)

    def test_history_and_correction_coverage(self):
        traces = read("resize-start")["traces"]
        cases = list(itertools.product((30, 60, 120), range(1, 8))) + [(24, 5), (24, 7)]
        self.assertCountEqual(
            [(t["arm"], t["size"], (t["rate"], t["hold"])) for t in traces],
            itertools.product(("gpu", "npu"), ("near", "far"), cases),
        )
        self.assertEqual(sum(t["labels"] * 38 // 5 for t in traces), 46512)
        for r in traces:
            hz, gpu = r["labels"], r["arm"] == "gpu"
            self.assertEqual(hz, max(30, r["rate"]))
            self.assertEqual(r["starts"], 0 if gpu else 3)
            self.assertEqual(r["history"][1::2], [0, 0])
            self.assertEqual(r["corrections"][1::2], [hz * 4 // 5 if gpu else 0] * 2)
            for idx in (0, 2, 4):
                self.assertTrue(0 < r["history"][idx] <= 2 * hz)
                self.assertTrue(0 < r["corrections"][idx] <= 2 * hz)
                if gpu:
                    self.assertEqual(r["corrections"][idx], 2 * hz)
            for key in ("log", "out"):
                self.assertRegex(r[key], "^[0-9a-f]{64}$")


if __name__ == "__main__":
    unittest.main()
