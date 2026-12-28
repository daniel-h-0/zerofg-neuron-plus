"""Guard the denominator and detail matching used in the spatial reports."""
from copy import deepcopy
import importlib.util
from pathlib import Path
import unittest


SOURCE = Path(__file__).resolve().parents[2] / "spatial/comparison.py"
spec = importlib.util.spec_from_file_location("comparison", SOURCE)
comparison = importlib.util.module_from_spec(spec)
spec.loader.exec_module(comparison)


def sample():
    score = dict(err=4., flick2=2., detail=.62, share=1920*1080*10)
    arms = {name: {"all": dict(score)}
            for name in ("plain", "base", "lite", "gsr", "fsr20", "fsr75", "gpu", "npu")}
    return dict(frames=24, sha256={"reference": "ref"}, seeds={"town": 7}, gpu=10, npu=0,
                scores={"town": {"960x540-raw": arms, "960x540-aa": deepcopy(arms)}})


class Comparison(unittest.TestCase):
    def test_motion_set_keeps_its_camera_rates_and_one_complete_size_per_scene(self):
        run = sample()
        run["seeds"]["walk"] = 8
        run["scores"]["walk"] = {k.replace("960x540", "961x540"): deepcopy(v)
                                  for k, v in run["scores"]["town"].items()}
        with self.assertRaisesRegex(ValueError, "sizes differ"):
            comparison.compact(run)
        run["fps"] = {"walk": 45, "town": 120}
        data = comparison.compact(run)
        self.assertEqual(data["fps"], run["fps"])
        self.assertIn("961x540-aa", data["values"]["walk"])
        for rates in ({"walk": 30}, {"walk": 0, "town": 60}, 60):
            with self.assertRaises(ValueError):
                comparison.compact({**run, "fps": rates})
        run["scores"]["walk"].pop("961x540-aa")
        with self.assertRaises(ValueError):
            comparison.compact(run)
        run["scores"]["walk"].update(run["scores"]["town"])
        with self.assertRaises(ValueError):
            comparison.compact(run)

    def test_accumulator_cannot_mix_unlocked_inputs_or_display_filters(self):
        run = sample()
        for name in ("gpu", "npu"):
            run.pop(name)
        run["post"] = 20
        arms = run["scores"]["town"]["960x540-raw"]
        methods = ("plain", "base", "lite", "gpu", "npu")
        rgss = {name: arms[name] for name in methods}
        run["scores"]["town"] = {"960x540-rgss": rgss}
        self.assertEqual(comparison.compact(run)["post"], 20)
        rgss["full"] = deepcopy(rgss["lite"])
        self.assertIn("full", comparison.compact(run)["values"]["town"]["960x540-rgss"])
        covered = {**run, "coverage": 2, "scores": {"town": {"960x540-rgss_aa": rgss}}}
        self.assertEqual(comparison.compact(covered)["coverage"], 2)
        for invalid in ({**covered, "coverage": 4}, {**run, "coverage": 2},
                        {**sample(), "coverage": 2}, {**run, "scores": covered["scores"]}):
            with self.assertRaises(ValueError):
                comparison.compact(invalid)
        for bad in ({"post": 0}, {"gpu": 10}, {"npu": 0},
                    {"scores": {"town": {"960x540-raw": rgss}}},
                    {"scores": {"town": {"960x540-rgss": arms}}}):
            with self.assertRaises(ValueError):
                comparison.compact({**run, **bad})

    def test_matrix_and_masks(self):
        run = sample()
        data = comparison.compact(run)
        self.assertEqual(data["values"]["town"]["960x540-raw"]["npu"], [4., 2., .62])
        one = deepcopy(run)
        first = one["scores"]["town"]["960x540-raw"]
        first["full"] = deepcopy(first["lite"])
        with self.assertRaisesRegex(ValueError, "techniques differ"):
            comparison.compact(one)
        self.assertEqual(comparison.compact(run, "wire")["values"]["town"], {})
        for key in ("npu", "lite", "gpu", "base", "gsr"):
            bad = sample()
            bad["scores"]["town"]["960x540-raw"].pop(key)
            with self.assertRaises(ValueError):
                comparison.compact(bad)
        for field, value in (("share", 1), ("err", 0), ("detail", float("nan"))):
            bad = sample()
            bad["scores"]["town"]["960x540-raw"]["gpu"]["all"][field] = value
            with self.assertRaises(ValueError):
                comparison.compact(bad)
        run["scores"]["town"].pop("960x540-raw")
        with self.assertRaises(ValueError):
            comparison.compact(run)

    def test_sharpness_curve_requires_every_level_and_the_correct_preset(self):
        run = sample()
        run["sha256"]["previous"] = "old"
        for case in run["scores"]["town"].values():
            case["previous"] = deepcopy(case["gpu"])
            for method in ("gpu", "npu", "previous"):
                for level in comparison.CURVES[method]:
                    case[method+str(level)] = deepcopy(case[method])
        comparison.compact(run)
        for method in ("gpu", "npu", "previous"):
            bad = deepcopy(run)
            for case in bad["scores"]["town"].values():
                case.pop(method+"100")
            with self.assertRaisesRegex(ValueError, "partial sharpness"):
                comparison.compact(bad)
            bad = deepcopy(run)
            level = 20 if method == "previous" else run[method]
            bad["scores"]["town"]["960x540-aa"][method+str(level)]["all"]["err"] += 1.
            with self.assertRaisesRegex(ValueError, "preset"):
                comparison.compact(bad)
        bad = deepcopy(run)
        bad["sha256"].pop("previous")
        with self.assertRaisesRegex(ValueError, "missing previous chain"):
            comparison.compact(bad)
        for bad in (sample(), run):
            bad["sha256"].pop("reference")
            with self.assertRaisesRegex(ValueError, "missing NPU reference"):
                comparison.compact(bad)

    def test_match_uses_measured_five_percent_only_when_present(self):
        arms = {"gpu"+str(x): [x+1., x+2., x/100.] for x in comparison.CURVES["gpu"]}
        arms["gpu5"] = [3., 4., .05]
        self.assertEqual(comparison.matched(arms, "gpu", .025), [2., 3., .025])
        del arms["gpu5"]
        self.assertEqual(comparison.matched(arms, "gpu", .025), [3.5, 4.5, .025])
        del arms["gpu10"]
        self.assertIsNone(comparison.matched(arms, "gpu", .025))

    def test_no_extrapolation_or_ambiguous_crossings(self):
        arms = {"fsr"+str(x): [x+1., x+2., x/100.] for x in comparison.CURVES["fsr"]}
        self.assertEqual(comparison.matched(arms, "fsr", 0.), arms["fsr0"])
        self.assertIsNone(comparison.matched(arms, "fsr", .005))
        self.assertEqual(comparison.matched(arms, "fsr", .6), arms["fsr60"])
        self.assertEqual(comparison.matched(arms, "fsr", .5), [51., 52., .5])
        self.assertIsNone(comparison.matched(arms, "fsr", 1.1))
        arms["fsr60"][-1] = .1
        self.assertIsNone(comparison.matched(arms, "fsr", .3))
        self.assertIsNone(comparison.matched(arms, "fsr", .4))
        arms.pop("fsr20")
        self.assertIsNone(comparison.matched(arms, "fsr", .5))

    def test_each_scene_and_size_has_the_same_weight(self):
        rows = [{"gpu": [4., 1., .7], "plain": [5., 2., .5]},
                {"gpu": [11., 3., .4], "plain": [10., 2., .5]}]
        stats = comparison.compare(rows, "gpu", "plain")
        self.assertEqual(stats["delta"], [-5., 0., 5.])
        self.assertEqual(stats["lower_error"], 1)
        self.assertEqual(stats["lower_motion"], 1)


if __name__ == "__main__":
    unittest.main()
