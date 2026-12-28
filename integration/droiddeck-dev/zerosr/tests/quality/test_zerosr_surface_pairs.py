"""Protect the matched controls for the surface and motion comparisons."""

import copy
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path

BENCH = Path(__file__).resolve().parents[2] / "temporal_bench"
sys.path.insert(0, str(BENCH))
try:
    import surface_pairs as surfaces
finally:
    del sys.path[0]


class SurfacePairs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = surfaces.camera.EVIDENCE
        cls.report, cls.controls, cls.moving = surfaces.load(
            folder / "surfaces-26.json"
        )
        cls.current, _, _ = surfaces.load(folder / "placement-26.json")
        cls.original = json.loads((folder / "camera-26.json").read_bytes())
        cls.registered = json.loads((folder / "recordings-26.json").read_bytes())

    def test_group_rms_weights_each_tile_once(self):
        rows = [
            {"counts": [n], "totals": {"route": [[n * v * v] * 5]}}
            for n, v in ((1, 6), (0, 8), (3, 2))
        ]
        count, cols = surfaces.pool(rows, "route", 0)
        self.assertEqual(count, 4)
        self.assertAlmostEqual(cols[0], 12**0.5)
        with self.assertRaises(ValueError):
            surfaces.pool(rows[1:2], "route", 0)

    def test_location_results_match_full_replay_totals(self):
        folder = surfaces.camera.EVIDENCE
        report = json.loads((folder / "surface-local-27.json").read_bytes())
        self.assertEqual(
            report["placement"],
            hashlib.sha256((folder / "placement-26.json").read_bytes()).hexdigest(),
        )
        self.assertEqual(set(report["sizes"]), set(surfaces.camera.SIZES))
        for size, table in report["sizes"].items():
            rows = [r for r in self.current["camera"] if r["size"] == size]
            for key, group in table.items():
                scope, feature, field = key.split("-")
                col = self.current["metrics"].index(field)
                index = self.current["groups"].index(feature)
                count = group["count"]
                self.assertGreater(count, 0)
                self.assertLessEqual(count, sum(r["counts"][index] for r in rows))
                self.assertEqual(len(group["pairs"]), 8)
                for names, pair in group["pairs"].items():
                    self.assertEqual(
                        sum(pair[k] for k in ("lower", "equal", "higher")), count
                    )
                    self.assertLessEqual(pair["over_0.25"], pair["over_0.1"])
                    self.assertLessEqual(pair["over_0.1"], pair["higher"])
                    self.assertIn(
                        pair["largest_delta"]["clip"], self.original["inputs"]
                    )
                    if scope == "all":
                        run, ref = names.split("/")
                        for value, route in zip(
                            pair["rms"], (ref, "after-" + run), strict=True
                        ):
                            total, scores = surfaces.pool(rows, route, index)
                            self.assertEqual(total, count)
                            self.assertAlmostEqual(scores[col], value, places=5)

    def test_checked_positions_and_quiet_areas(self):
        canopy, sky = (r["scores"] for r in self.report["regions"])
        self.assertAlmostEqual(canopy["jitter-full"][1], 0.50324, places=5)
        self.assertAlmostEqual(canopy["jitter-npu"][1], 1.40229, places=5)
        self.assertAlmostEqual(canopy["jitter-revised-npu"][1], 0.08372, places=5)
        self.assertAlmostEqual(sky["jitter-revised-npu"][0], 0.60985, places=5)
        diag = self.report["regions"][0]["ablation"]
        for key in ("jitter-same_gpu", "jitter-same_npu", "plain", "pick.0"):
            self.assertGreater(diag[key][1], 1.4)
        self.assertLess(diag["old"][1], 0.39)
        self.assertLess(self.report["regions"][1]["ablation"]["trust"][0], 0.81)
        for size, count in zip(surfaces.camera.SIZES, (86066, 87918, 87031)):
            rows = [q for q in self.report["camera"] if q["size"] == size]
            for route in surfaces.ROUTES:
                n, after = surfaces.pool(rows, "after-" + route, 0)
                self.assertEqual(n, count)
                before = surfaces.pool(rows, route, 0)[1]
                self.assertLess(after[0], before[0])
        # The narrower observation does not make the same promise for
        # other phase-sensitive regions. Full still wins at 2x.
        rows = [q for q in self.report["camera"] if q["size"] == "960x540"]
        self.assertGreater(
            surfaces.pool(rows, "after-jitter-npu", 1)[1][1],
            surfaces.pool(rows, "jitter-full", 1)[1][1],
        )

    def test_broken_camera_pairs(self):
        for fault in ("label", "mask", "duplicate", "crop", "impossible"):
            with self.subTest(fault=fault):
                trial = copy.deepcopy(self.report)
                a, b = trial["camera"][:2]
                if fault == "label":
                    a["labels"]["jitter"] = a["labels"]["single"]
                elif fault == "mask":
                    a["surface_mask"] = ""
                elif fault == "duplicate":
                    a.update(b)
                elif fault == "crop":
                    trial["regions"][0]["box"][0] += 1
                else:
                    a["totals"]["after-single-npu"][1][1] = 1e10
                with self.assertRaises(ValueError):
                    surfaces.check_camera(trial, self.original)

    def test_placement_keeps_the_reported_pixels_and_workers(self):
        data = self.current
        panel = json.loads(
            (surfaces.camera.EVIDENCE / "panel-placement-26.json").read_bytes()
        )
        self.assertEqual(data["files"]["chain"], panel["binaries"]["current"])
        self.assertEqual(data["files"]["worker"], panel["binaries"]["kernels"])
        canopy, sky = (r["scores"] for r in data["regions"])
        self.assertAlmostEqual(canopy["jitter-revised-npu"][1], 0.06320, places=5)
        self.assertAlmostEqual(canopy["jitter-revised-npu"][5], 0.07037, places=5)
        self.assertAlmostEqual(sky["jitter-revised-npu"][0], 0.59623, places=5)
        self.assertGreater(sky["jitter-revised-npu"][3], sky["jitter-full"][3])
        for size in surfaces.camera.SIZES:
            rows = [r for r in data["camera"] if r["size"] == size]
            for route in surfaces.ROUTES:
                after = surfaces.pool(rows, "after-" + route, 0)[1]
                before = surfaces.pool(rows, route, 0)[1]
                self.assertLess(after[0], before[0])

    def test_lighting_and_edges_include_known_regressions(self):
        def images(chart, name):
            runs = self.current["motion_charts"][chart][name]["cases"]
            self.assertEqual(len(runs), 4)
            return surfaces.columns(
                [[v[0] for v in row["metrics"]] for row in runs.values()]
            )

        first = images("chart", "npu-first")
        full = images("chart", "full")
        r3 = images("chart", "npu-r3")
        self.assertLess(r3[0], first[0] * 0.1)
        self.assertLess(r3[1], first[1] * 0.1)
        self.assertAlmostEqual(r3[9], 2.312, places=3)
        self.assertGreater(r3[2], first[2])  # faint texture
        self.assertGreater(r3[7], full[7])  # actual four-draw light
        self.assertGreater(r3[8], full[8])  # looping foreground
        for name in ("gpu", "npu"):
            for index in (3, 5):  # 3.9 and 4.1 draws per lighting cycle
                self.assertGreater(
                    images("lights", name + "-r3")[index],
                    images("lights", name + "-r2")[index] + 2,
                )

    def test_rejects_different_placement_inputs(self):
        for field in ("reference", "source", "packet", "labels"):
            trial = copy.deepcopy(self.current)
            block = trial["motion_charts"]["chart"]["npu-r3"]
            block["cases"]["384x216"][field] = "1" * 64
            with self.subTest(field=field), self.assertRaises(ValueError):
                surfaces.check_motion_charts(trial, self.report)
        for field in ("geometry", "model", "phase", "metrics"):
            trial = copy.deepcopy(self.current)
            block = trial["motion_charts"]["lights"]["npu-r2"]
            if field == "geometry":
                block["cases"].pop("632x357")
            elif field == "model":
                block["chain"] = trial["files"]["chain"]
            elif field == "phase":
                for chart in trial["motion_charts"].values():
                    for route in chart.values():
                        for case in route["cases"].values():
                            case["labels"] = "2" * 64
            else:
                block["cases"]["512x288"]["metrics"][1][0] = float("nan")
            with self.subTest(field=field), self.assertRaises(ValueError):
                surfaces.check_motion_charts(trial, self.report)

    def test_rejects_unpaired_surface_revisions(self):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder) / "trial.json"
            for fault in ("previous", "shader", "mask", "control"):
                trial = copy.deepcopy(self.current)
                if fault == "previous":
                    trial["previous"] = "1" * 64
                elif fault == "shader":
                    trial["files"].pop("zsr_placement.glsl")
                elif fault == "mask":
                    trial["camera"][0]["surface_mask"] = "2" * 64
                else:
                    trial["charts"][0]["trials"]["full"][1][0][0][0] *= 1.1
                file.write_text(json.dumps(trial))
                with self.subTest(fault=fault), self.assertRaises(ValueError):
                    surfaces.load(file)

    def test_chart_and_motion_controls(self):
        trial = copy.deepcopy(self.report)
        trial["charts"][0]["trials"]["after-gpu"][1].pop()
        with self.assertRaises(ValueError):
            surfaces.check_charts(trial)
        self.assertEqual(len(self.report["charts"]), 12)
        self.assertEqual(len(self.report["clean"]), 72)
        values = surfaces.render_deltas(self.report, self.moving, "moving")
        self.assertEqual(len(values), 96)
        self.assertAlmostEqual(surfaces.columns(values)[0], 0.11162, places=5)
        self.assertAlmostEqual(max(r[0] for r in values), 3.42855, places=5)

    def test_recorded_reference_and_history_are_separate_controls(self):
        rows = self.report["recorded"]

        def against(arm, name):
            return list(surfaces.replay_deltas(rows, self.controls, "rgss", arm, name))

        for arm, wins, history in (("gpu", 49, 41), ("npu", 52, 42)):
            lab = against(arm, "full")
            self.assertEqual(len(lab), 96)
            self.assertEqual(sum(p[0] < 0 for p in lab), 95)
            self.assertEqual(sum(p[2] < 0 for p in lab), wins)
            self.assertEqual(sum(p[0] < 0 for p in against(arm, "single")), history)
        for field in ("knots", "input", "labels"):
            bad = copy.deepcopy(self.report)
            row = bad["recorded"][0]
            row["rgss"][field] = row["raw"][field]
            with self.assertRaises(ValueError):
                surfaces.check_recordings(bad, self.registered)

    def test_placement_versus_full_and_switching_on_history(self):
        rows = self.current["recorded"]
        for route, motion_wins in (("gpu", 51), ("npu", 54)):
            full = list(
                surfaces.replay_deltas(rows, self.controls, "rgss", route, "full")
            )
            single = list(
                surfaces.replay_deltas(rows, self.controls, "rgss", route, "single")
            )
            self.assertEqual(len(full), 96)
            self.assertEqual(sum(p[0] < 0 for p in full), 96)
            self.assertEqual(sum(p[2] < 0 for p in full), motion_wins)
            self.assertEqual(sum(p[0] < 0 for p in single), 42)
            self.assertEqual(sum(p[2] < 0 for p in single), 29)

        moving = surfaces.render_deltas(self.current, self.moving, "moving")
        self.assertEqual(len(moving), 96)
        self.assertAlmostEqual(surfaces.columns(moving)[0], -0.43737, places=5)
        self.assertAlmostEqual(max(p[1] for p in moving), 0.67126, places=5)
