"""Check the denominators and conclusions of measurements/SPATIAL.md offline."""
import hashlib
import importlib.util
import json
from pathlib import Path
from statistics import mean
import subprocess
import sys
import unittest


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "spatial/comparison.py"
spec = importlib.util.spec_from_file_location("comparison", SOURCE)
comparison = importlib.util.module_from_spec(spec)
spec.loader.exec_module(comparison)


def read(name):
    return json.loads((ROOT / "measurements/evidence/spatial" / (name + ".json")).read_text())


def cases(data):
    return [arms for sizes in data["values"].values() for arms in sizes.values()]


class SpatialEvidence(unittest.TestCase):
    def test_current_slider_repeats_the_same_release_and_default_scores(self):
        data = read("slider-26")
        host = json.loads((ROOT / "measurements/evidence/temporal/continuous-26.json").read_text())
        self.assertEqual(data["fields"], comparison.FIELDS)
        self.assertEqual(data["archive_fields"], ["image_rms", "change_rms", "detail"])
        for name, binary in (("grid", "full"), ("fsr", "fsr"), ("integer", "kernels"), ("scorer", "scorer")):
            self.assertEqual(data["files"][name], host["binaries"][binary])
        for sample in ("raw", "aa"):
            controls = {f"{r['seed']}/{r['size']}-{sample}": r["tests"][sample]["results"]
                        for r in host["cases"] if r["group"] == "core"}
            self.assertEqual(set(data[sample]), set(controls))
            for key, arms in data[sample].items():
                for method, reference in (("gpu0", "gpu"), ("npu0", "npu_reference"), ("full", "full"),
                                          ("lite", "lite"), ("base", "isolated_base"), ("fsr20", "fsr")):
                    self.assertEqual(arms[method], controls[key][reference][:3], (key, method))
        for group, n in (("raw", 24), ("aa", 24), ("archive", 8)):
            rows = data[group].values()
            self.assertEqual(len(rows), n)
            for route in ("gpu", "npu"):
                self.assertEqual(data["slider"], list(comparison.CURVES[route]))
                scores = [comparison.compare(rows, route+str(level), route+"0")["delta"]
                          for level in data["slider"]]
                for a, b in zip(scores, scores[1:]):
                    self.assertLess(a[1], b[1], (group, route))
                    self.assertLess(a[2], b[2], (group, route))
                self.assertLess(scores[2][1], 1.21)
                self.assertGreater(scores[2][2], 1.3)

    def test_current_gpu_and_integer_model_at_matched_detail(self):
        rows = read("slider-26")["raw"].values()
        for route, c9, fsr in (("gpu", 20, 14), ("npu", 19, 14)):
            for reference, count in (("previous20", c9), ("fsr20", fsr)):
                match = comparison.compare(rows, None, reference, route)
                self.assertEqual(match["cases"], count)
                self.assertEqual(match["lower_error"], count)
                self.assertEqual(match["lower_motion"], count)
                self.assertEqual(match["delta"][2], 0)

    def test_spatial_slider_motion_and_detail(self):
        data = read("slider")
        self.assertEqual(data["fields"], ["err", "flick2", "detail"])
        self.assertEqual(data["percent"], [0, 10, 20, 40])
        for group, expected in (("raw", 24), ("aa", 24), ("archive", 8)):
            cases = data[group]
            self.assertEqual(len(cases), expected)
            self.assertEqual(len({case["id"] for case in cases}), expected)
            for route in ("gpu", "htp_proxy"):
                rows = [case[route] for case in cases]
                self.assertTrue(all(len(row) == 4 for row in rows))
                motion = [mean(row[i][1] / row[0][1] - 1 for row in rows) for i in range(4)]
                self.assertTrue(all(a < b for a, b in zip(motion, motion[1:])))
                self.assertLess(motion[1], 0.011)
                self.assertGreater(mean(row[1][2] - row[0][2] for row in rows), 0.01)
                if group == "aa":
                    self.assertLess(mean(row[1][0] / row[0][0] for row in rows), 1.0)
                    self.assertGreater(mean(row[3][0] / row[0][0] for row in rows), 1.0)
                    self.assertGreater(motion[3], 0.04)

    def test_matched_inputs_and_locks(self):
        curves, sweep, acc = (read(k) for k in ("curves", "sweep", "accumulator"))
        self.assertEqual(curves["sha256"], sweep["sha256"])
        self.assertEqual(len(curves["seeds"]), 3)
        self.assertEqual(acc["post"], 20)
        for d, shapes, modes in ((curves, 8, ("raw", "aa")), (sweep, 52, ("raw", "aa")),
                                 (acc, 8, ("rgss",))):
            self.assertEqual(d["seeds"], curves["seeds"])
            self.assertEqual(d["frames"], 24)
            self.assertEqual(d["fields"], comparison.FIELDS)
            self.assertEqual(d["region"], "all")
            self.assertEqual(d["values"].keys(), curves["seeds"].keys())
            names = {k.split("-")[0] for k in next(iter(d["values"].values()))}
            self.assertEqual(len(names), shapes)
            methods = cases(d)[0].keys()
            for sizes in d["values"].values():
                self.assertEqual(set(sizes), {s + "-" + m for s in names for m in modes})
                self.assertTrue(all(arms.keys() == methods for arms in sizes.values()))
        for scene in curves["seeds"]:
            self.assertTrue(curves["values"][scene].keys().isdisjoint(sweep["values"][scene]))
        for name in ("gpu", "npu"):
            for d in (curves, sweep):
                self.assertEqual((d["gpu"], d["npu"]), (10, 0))
            for d in (curves, acc):
                result = comparison.compare(cases(d), name, "previous")
                self.assertEqual(result["lower_motion"], len(cases(d)))
                self.assertLess(result["delta"][0], 0)
            for row in cases(curves):
                self.assertEqual(row[name], row[name + str(curves[name])])
            self.assertLess(comparison.compare(cases(curves), None, "previous", name)["delta"][0], 0)
        self.assertEqual(comparison.compare(cases(curves), "gpu", "previous")["lower_error"], 46)
        self.assertEqual(comparison.compare(cases(curves), "npu", "previous")["lower_error"], 48)

    def test_reported_sweep_and_replay(self):
        curves, sweep, repeat = (read(k) for k in ("curves", "sweep", "repeat"))
        self.assertEqual(repeat["sha256"], read("accumulator")["sha256"])
        self.assertEqual(repeat["seeds"], curves["seeds"])
        self.assertEqual(len(cases(repeat)), 48)
        for scene, sizes in repeat["values"].items():
            self.assertEqual(sizes.keys(), curves["values"][scene].keys())
            for size, arms in sizes.items():
                self.assertEqual(len(arms), 9)
                for method, scores in arms.items():
                    self.assertEqual(scores, curves["values"][scene][size][method])
        matrix = cases(curves) + cases(sweep)
        self.assertEqual(len(matrix), 360)
        for method, wins, motion in (("gpu", 350, 292), ("npu", 360, 331)):
            for ref, counts in (("previous", (wins, 360)), ("plain", (360, motion)),
                                ("fsr20", (360, 360))):
                result = comparison.compare(matrix, method, ref)
                self.assertEqual((result["lower_error"], result["lower_motion"]), counts)
        losses = [size for data in (curves, sweep) for scene in data["values"].values()
                  for size, arms in scene.items() if arms["gpu"][0] >= arms["previous"][0]]
        self.assertEqual(len(losses), 10)
        for size in losses:
            shape, sampling = size.split("-")
            self.assertEqual(sampling, "aa")
            self.assertLessEqual(int(shape.split("x")[1]), 540)

    def test_figure_is_reproducible(self):
        result = subprocess.check_output([sys.executable, "-X", "utf8", ROOT / "spatial/chart.py"],
                                         encoding="utf-8")
        self.assertEqual(result, (ROOT / "figures/spatial.svg").read_text(encoding="utf-8"))

    def test_grid_full_at_exact_and_neighboring_sizes(self):
        full = read("full")
        exact = {"960x540", "1280x720"}
        near = {"959x540", "961x540", "1279x720", "1281x720"}
        self.assertEqual((full["sharp"], full["fields"]), (20, comparison.FIELDS))
        matrix = {}
        for group, count in (("curves", 48), ("sweep", 24), ("accumulator", 24)):
            data, source = read(group), full["source"][group]
            for field in ("seeds", "frames", "region"):
                self.assertEqual(full[field], data[field])
            self.assertEqual(source["sha256"], {k: data["sha256"][k] for k in ("chain", "render", "score")})
            common, rows = {}, []
            for scene, sizes in data["values"].items():
                common[scene] = {}
                for name, arms in sizes.items():
                    shape = name.split("-")[0]
                    if group == "sweep" and shape not in near:
                        continue
                    common[scene][name] = {k: arms[k] for k in source["repeated"]}
                    row = {**arms, "full": full["values"][scene][name]}
                    rows.append(row)
                    if group != "accumulator" and shape in near | exact:
                        matrix.setdefault(shape, []).append(row)
            self.assertEqual(len(rows), count)
            digest = hashlib.sha256(json.dumps(common, sort_keys=True, separators=(",", ":")).encode())
            self.assertEqual(digest.hexdigest(), source["repeat_sha256"])
            for method, expected in (("gpu", {"curves": (47, 30), "sweep": (24, 16), "accumulator": (20, 19)}),
                                     ("npu", {"curves": (48, 42), "sweep": (24, 20), "accumulator": (24, 24)})):
                result = comparison.compare(rows, method, "full")
                self.assertEqual((result["lower_error"], result["lower_motion"]), expected[group])
        self.assertEqual(set(matrix), near | exact)
        self.assertTrue(all(len(rows) == 6 for rows in matrix.values()))
        fixed = [case for key in exact for case in matrix[key]]
        for method, expected in (("gpu", (11, 4)), ("gpu0", (11, 7)), ("npu", (12, 9))):
            result = comparison.compare(fixed, method, "full")
            self.assertEqual((result["lower_error"], result["lower_motion"]), expected)
        for w, h, gaps in ((960, 540, [.139, .045, .015, .008]), (1280, 720, [.149, .009, .007, .003])):
            for method, gap in zip(("full", "previous", "gpu", "npu"), gaps):
                left, middle, right = [mean(row[method][0] for row in matrix[f"{i}x{h}"])
                                       for i in range(w-1, w+2)]
                self.assertAlmostEqual((left+right)/2 - middle, gap, places=3)

    def test_boundary_and_overshoot(self):
        neighbors, chart, thor = read("neighbors"), read("edges"), read("thor-edges")
        self.assertEqual(neighbors["offsets"], [-2, -1, 0, 1, 2])
        self.assertEqual(chart["levels"], [45, 210])
        self.assertEqual(len(chart["scores"]), 22)
        for method, keys in (("gpu", ("gpu10", "gpu100")), ("npu", ("npu0", "npu100"))):
            steps = [arms[method] for scene in neighbors["changes"].values() for arms in scene.values()]
            self.assertEqual(len(steps), 24)
            self.assertLess(max((b[0]+c[0])/(a[0]+d[0]) for a, b, c, d in steps), 1.01)
            for key in keys:
                phase = thor["values"][key]["phase"]
                self.assertEqual([len(phase[axis]) for axis in ("x", "y")], [8, 8])
                self.assertLessEqual(max(max(v) for v in phase.values()), 2)
            for arms in chart["scores"].values():
                self.assertEqual(len(arms[method]), 4)
                self.assertLessEqual(max(r[1] for r in arms[method].values()), 5)
        self.assertEqual(max(map(max, thor["values"]["previous20"]["phase"].values())), 47)
        self.assertEqual(thor["jobs"], 74)
        self.assertEqual(thor["repeat"]["identical"], 74)
        self.assertEqual(len(thor["outputs"]), 74)
        for sha in thor["outputs"].values():
            self.assertRegex(sha, r"^[0-9a-f]{64}$")
        for method in ("gpu10", "npu0"):
            ink = thor["values"][method]["ink"]
            self.assertEqual(len(ink), 22)
            self.assertEqual(max(r[1] for test in ink.values() for r in test.values()), 5)

    def test_single_axis_and_odd_output_readbacks(self):
        geom = read("thor-geometry")
        checks = geom["checks"]
        self.assertEqual(len(checks), 32)
        q = read("thor-quality")["sha256"]
        for record in (geom, read("thor-edges")):
            for key in ("chain_ready", "zsr_npud_ready", "turnip"):
                self.assertEqual(record["sha256"][key], q[key])
        host = read("repeat")["sha256"]
        self.assertEqual(geom["sha256"]["chain_host"], host["chain"])
        self.assertEqual(geom["sha256"]["reference"], host["reference"])
        shapes = set()
        for i in range(16):
            gpu, npu = (checks[f"probe{i}_{mode}"] for mode in ("gpu", "npu"))
            for key in ("input", "output", "source"):
                self.assertEqual(gpu[key], npu[key])
            shapes.add((*gpu["input"], *gpu["output"]))
            for row, bound in ((gpu, 1), (npu, 2)):
                self.assertEqual(row["flat_max"], 0)
                self.assertLessEqual(row["p99"], bound)
                self.assertLess(row["rgb_rms"], row["base_rms"])
                for key in ("pixels", "source", "host"):
                    self.assertRegex(row[key], r"^[a-f0-9]{64}$")
        self.assertEqual(len(shapes), 16)
        self.assertIn((1919, 1080, 1920, 1080), shapes)
        self.assertIn((1920, 1079, 1920, 1080), shapes)
        self.assertIn((64, 64, 255, 257), shapes)
        self.assertIn((721, 1281, 1080, 1920), shapes)

    def test_physical_replay(self):
        quality, gpu, npu, resize = (read("thor-"+k) for k in ("quality", "gpu", "npu", "resize"))
        q = quality["sha256"]
        for data in (gpu, npu, resize):
            sha = data["sha256"]
            self.assertEqual(sha["turnip"], q["turnip"])
            self.assertEqual(sha.get("chain_ready", sha.get("chain_current")), q["chain_ready"])
        self.assertEqual(q["zsr_npud_ready"], npu["sha256"]["zsr_npud_ready"])
        self.assertEqual(q["zsr_npud_ready"], resize["sha256"]["zsr_npud_ready"])
        self.assertEqual((quality["first"], quality["frames"]), (14, 10))
        self.assertEqual(quality["seeds"], read("curves")["seeds"])
        self.assertEqual(len([k for k in q if k.startswith("out_")]), 36)
        repeat = quality["repeat"]
        self.assertFalse(repeat["different"])
        self.assertEqual(set(repeat["identical"]), {f"{m}{h}_{k}" for m in ("raw", "aa")
                         for h in (540, 720, 767) for k in ("gpu", "npu")})
        for key in repeat["identical"]:
            self.assertIn("out_"+key, q)
        for method, reference in (("gpu", "c9"), ("npu", "c9"), ("npu", "legacy"), ("npu", "gpu")):
            result = comparison.compare(cases(quality), method, reference)
            self.assertEqual([result[k] for k in ("cases", "lower_error", "lower_motion")], [6]*3)
        self.assertEqual(gpu["runs"], 162)
        table = {}
        for w, h, route, mhz, n, median, p95, peak in gpu["measurements"]:
            self.assertEqual((mhz, n), (615, 36))
            self.assertLessEqual(median, p95)
            self.assertLessEqual(p95, peak)
            table.setdefault((w, h), {})[route] = median
        self.assertEqual(len(table), 9)
        for routes in table.values():
            self.assertEqual(set(routes), {"menu", "profile", "previous", "fsr0", "fsr75", "gsr"})
            self.assertLessEqual(abs(routes["menu"]-routes["profile"]), 1)

    def test_real_game_inputs_and_timing(self):
        game, timing, pace = (read("thor-"+k) for k in ("game", "timing", "pace"))
        q = read("thor-quality")["sha256"]
        for data in (game, timing, pace):
            for k in ("chain_ready", "turnip", "zsr_npud_ready"):
                self.assertEqual(data["sha256"][k], q[k])
        self.assertEqual(timing["sha256"]["test_htp_ready"], read("thor-execute")["sha256"]["test_htp_ready"])
        shapes = {"60": [1152, 648], "75": [1440, 810], "775": [1488, 836], "85": [1632, 918]}
        self.assertEqual(set(game["inputs"]), set(shapes))
        self.assertEqual(len(game["checks"]), 36)
        for pct, shape in shapes.items():
            for method in ("gpu", "npu", "c9", "fsr20", "fsr75", "gpu40", "npu40", "legacy", "plain"):
                check = game["checks"]["fish"+pct+"_"+method]
                self.assertEqual(check["input"], shape)
                self.assertEqual(check["output"], [1920, 1079 if pct == "775" else 1080])
                self.assertRegex(check["sha256"], r"^[a-f0-9]{64}$")
        sizes = {(r["width"], r["height"]) for r in pace["runs"] if r["fps"] == 60}
        self.assertEqual(len(sizes), 9)
        self.assertEqual({(r["w"], r["h"]) for r in timing["execute"]}, sizes)
        for sample in timing["execute"]:
            self.assertEqual((sample["side"], sample["changed"], sample["power"]), (7, 0, 1))
            self.assertLessEqual(sample["exec_us"], sample["p95"])
        self.assertEqual({tuple(r[:3]) for r in timing["measurements"]},
                         {(w, h, m) for w, h in sizes for m in ("menu", "fsr20")})
        for row in timing["measurements"]:
            self.assertEqual(row[3:5], [615, 36])
            self.assertLessEqual(row[5], row[6])
        warm = {}
        cold = []
        for r in pace["runs"]:
            self.assertEqual((r["sharp"], r["imported"]), (0, True))
            self.assertEqual(r["clock_hz"]["median"], 615000000)
            self.assertEqual(r["cached"], r["fps"] == 120)
            if r["fps"] == 120:
                self.assertEqual(r["frames"], 480)
                warm[r["height"]] = (r["hits"], r["warm_frames"])
            else:
                self.assertEqual((r["fps"], r["frames"]), (60, 160))
                cold.append(r)
        self.assertEqual(warm, {720: (458, 458), 810: (456, 457), 972: (450, 458), 1078: (425, 457)})
        self.assertEqual(len(cold), 9)
        self.assertEqual([sum(r[k] for r in cold) for k in ("hits", "warm_frames", "frames")], [1192, 1192, 1440])

    def test_coverage_excludes_only_the_lead_in(self):
        runs = read("thor-npu")["runs"]
        self.assertEqual(sum(j["cached"] for j in runs), 13)
        for fps, total in ((30, (306, 306)), (60, (1701, 1701)), (120, (551, 552))):
            subset = [r for r in runs if r["fps"] == fps]
            self.assertEqual(tuple(sum(r[k] for r in subset) for k in ("hits", "warm_frames")), total)
        for job in runs + read("thor-import")["runs"] + read("thor-pace")["runs"]:
            self.assertEqual(job["warm_frames"], job["frames"]-job["start_frame"])
            self.assertEqual(len(job["missing"]), job["warm_frames"]-job["hits"])
            self.assertEqual(job["missing"], sorted(set(job["missing"])))
            self.assertTrue(all(job["start_frame"] < i < job["frames"] for i in job["missing"]))
        resize = read("thor-resize")
        current = [j for j in resize["runs"] if j["arm"] == "current"]
        self.assertEqual(len(current), 8)
        for job in current:
            sequence = resize["sizes"][job["sequence"]]
            expected = [sequence[i] for i in (0, 1, 0)] if job["npu"] else []
            self.assertEqual([v[:2] for v in job["launches"]], expected)
            self.assertEqual(len(job["phases"]), 5)
            for i, phase in enumerate(job["phases"]):
                self.assertEqual(phase["hits"] > 0, job["npu"] and i % 2 == 0)
                if i % 2:
                    self.assertLess(phase["record_us"]["median"], 200)

    def test_transfer_and_sharpening_tradeoff(self):
        area, point = read("area"), read("point")
        self.assertEqual(area["sha256"], point["sha256"])
        for d in (area, point):
            self.assertEqual(d["frames"], 21)
            for arms in d["scores"].values():
                self.assertLess(arms["npu40"][0], arms["npu"][0])
        for arms in area["scores"].values():
            self.assertLess(arms["previous"][0], arms["gpu"][0])
        aa = [arms for scene in read("calibration")["values"].values()
              for name, arms in scene.items() if name.endswith("-aa")]
        self.assertEqual(len(aa), 12)
        self.assertGreater(mean(r["npu40"][1]/r["npu0"][1] for r in aa), 1)

    def test_ordered_clips_and_tracked_pans(self):
        data, stills = read("changes"), read("area")
        self.assertEqual((data["out"], data["gpu"], data["npu"]), ([1280, 720], 10, 0))
        self.assertEqual(data["metrics"], ["luma_rms", "change_rms", "pan_luma_rms", "pan_change_rms"])
        for key in ("chain", "reference", "previous"):
            self.assertEqual(data["sha256"][key], stills["sha256"][key])
        counts = data["counts"]
        self.assertEqual((len(counts), sum(counts), data["pan"], data["margin"]), (8, 86, 7, 24))
        self.assertEqual(data["frames"], sum(counts) + len(counts)*data["pan"])
        self.assertEqual(len({clip["source"] for clip in data["inputs"]}), len(counts))
        gaps = []
        for n, clip in zip(counts, data["inputs"], strict=True):
            indices = clip["indices"]
            self.assertEqual(len(indices), n)
            gaps.extend(y-x for x, y in zip(indices, indices[1:]))
        self.assertEqual((len(gaps), gaps.count(1), min(gaps), max(gaps)), (78, 46, 1, 4))
        self.assertEqual(set(data["scores"]), {
            "640x360-area", "853x480-area", "1024x576-area", "1152x648-area",
            "769x433-point", "853x480-point"})
        samples = []
        for arms in data["scores"].values():
            for rows in arms.values():
                self.assertEqual(len(rows), len(counts))
                self.assertTrue(all(len(row) == 4 and min(row) > 0 for row in rows))
            samples.extend({name: values[i] for name, values in arms.items()} for i in range(len(counts)))
        self.assertEqual(len(samples), 48)
        for method, base, expected in (
                ("gpu", "previous", [2.93, 5.23, -16.72]), ("npu", "previous", [1.79, 4.71, -17.72]),
                ("gpu", "fsr20", [-1.20, -.77, -11.08]), ("npu", "fsr20", [-2.31, -1.42, -12.12]),
                ("gpu40", "gpu", [-1.76, -3.51, 7.15]), ("npu40", "npu", [-2.85, -6.10, 9.39]),
                ("npu40", "previous", [-1.15, -2.21, -10.00])):
            delta = [round(100*mean(s[method][i]/s[base][i]-1 for s in samples), 2) for i in (0, 1, 3)]
            self.assertEqual(delta, expected)
        for row in samples:
            self.assertLess(row["npu40"][0], min(row["npu"][0], row["previous"][0]))
            self.assertLess(row["npu"][3], row["npu40"][3])
            self.assertLess(max(row["npu40"][3], row["gpu"][3]), row["previous"][3])


if __name__ == "__main__":
    unittest.main()
