"""Offline build and evidence checks. No SDK, captured frames or NPU required."""
import json
from pathlib import Path
from statistics import median
import sys
import tempfile
import unittest
from unittest.mock import patch

SUITE = Path(__file__).resolve().parents[2] / "suite"
sys.path.insert(0, str(SUITE))
import verify_sr as sr


def graph_data(target, name):
    h, w, c = {"zerosr15": (360, 640, 9), "zerosr20": (270, 480, 16)}[name]

    def tensor(tag, role, channels, scale, offset):
        return {"info": {
            "name": tag, "type": "QNN_TENSOR_TYPE_APP_" + role, "rank": 4,
            "dimensions": [1, h, w, channels], "dataFormat": "QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER",
            "dataType": "QNN_DATATYPE_UFIXED_POINT_8", "quantizeParams": {
                "definition": "QNN_DEFINITION_DEFINED",
                "quantizationEncoding": "QNN_QUANTIZATION_ENCODING_SCALE_OFFSET",
                "scaleOffset": {"scale": scale, "offset": offset}}}}

    g = {"graphName": "thor_npu_selftest", "numGraphInputs": 1, "numGraphOutputs": 1,
         "graphInputs": [tensor("in8", "WRITE", 4, 0.003921568859368563, 0)],
         "graphOutputs": [tensor("y6", "READ", c, 0.0036220471374690534, -128)],
         "graphBlobInfo": {"info": {"vtcmSize": 4, "numHvxThreads": 4 if target == "v73" else 0,
                                    "optimizationLevel": 3}}}
    return {"info": {"contextMetadata": {"info": {"dspArch": int(target[1:])}},
                     "socModel": 66 if target == "v73" else 87, "buildId": "test",
                     "numGraphs": 1, "graphs": [{"info": g}]}}


class BuildTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.kit = Path(temp.name)
        self.model = self.kit / "model.cpp"
        self.model.write_text("model")
        for name in ("zerosr15", "zerosr20"):
            sub = self.kit / "npu_sr" / name
            sub.mkdir(parents=True)
            plan = ("conv y1 in8 3 1 16\nconv y2 y1 3 1 16\nconv y3 y2 3 1 16\n"
                    "conv y4 y3 3 1 16\nconv y5 y4 3 1 16\nconv y6 y5 3 1 ")
            (sub / "plan.txt").write_text(plan + ("9" if name == "zerosr15" else "16") + "\nout y6\n")
            (sub / "quant.txt").write_text("weights")

    def test_wrong_plan_or_empty_weights(self):
        root = self.kit / "npu_sr"
        plan = root / "zerosr20/plan.txt"
        plan.write_text(plan.read_text().replace("3 1", "5 1"))
        (root / "zerosr15/quant.txt").write_bytes(b"")
        for name in sr.INPUTS:
            with self.subTest(name=name), self.assertRaises(ValueError):
                sr.plan_inputs(self.kit, name)

    def test_target_options(self):
        self.assertEqual(sr.target_config("v73")["graphs"][0],
                         {"O": 3, "graph_names": ["thor_npu_selftest"], "vtcm_mb": 4, "hvx_threads": 4})
        self.assertEqual(sr.target_config("v81")["graphs"][0],
                         {"O": 3, "graph_names": ["thor_npu_selftest"]})
        for name in sr.INPUTS:
            for target in sr.TARGETS:
                sr.validate(graph_data(target, name), target, name)

    def test_reject_wrong_context(self):
        for field in ("soc", "arch", "count", "graph", "opt", "vtcm", "threads", "role", "size",
                      "layout", "precision", "scale", "offset", "count_out"):
            with self.subTest(field=field), self.assertRaises(ValueError):
                data = graph_data("v73", "zerosr15")
                i = data["info"]
                g = i["graphs"][0]["info"]
                b = g["graphBlobInfo"]["info"]
                t = g["graphOutputs"][0]["info"]
                q = t["quantizeParams"]["scaleOffset"]
                item, key, value = {
                    "soc": (i, "socModel", 87), "arch": (i["contextMetadata"]["info"], "dspArch", 81),
                    "count": (i, "numGraphs", 2), "graph": (g, "graphName", "other"),
                    "opt": (b, "optimizationLevel", 1), "vtcm": (b, "vtcmSize", 8),
                    "threads": (b, "numHvxThreads", 0), "role": (t, "type", "QNN_TENSOR_TYPE_APP_WRITE"),
                    "size": (t, "dimensions", [1, 270, 480, 16]), "layout": (t, "dataFormat", "packed"),
                    "precision": (t, "dataType", "QNN_DATATYPE_UFIXED_POINT_16"),
                    "scale": (q, "scale", 1 / 255), "offset": (q, "offset", 0),
                    "count_out": (g, "graphOutputs", g["graphOutputs"] * 2)
                }[field]
                item[key] = value
                sr.validate(data, "v73", "zerosr15")

    def fake_sdk(self, command, *, cwd, env, check):
        self.assertTrue(check)
        self.assertNotIn("THOR_NPU_ST_BIAS", env)
        self.assertEqual(env["THOR_NPU_ST_BORDER"], self.border)
        name = Path(env["THOR_NPU_ST_PLAN"]).parent.name
        if "--binary_file" in command:
            self.assertEqual((env["THOR_NPU_ST_H"], env["THOR_NPU_ST_W"], env["THOR_NPU_ST_C"]),
                             ("360", "640", "4") if name == "zerosr15" else ("270", "480", "4"))
            (cwd / (name + ".bin")).write_bytes(name.encode())
        else:
            self.assertEqual(command[-3], cwd / (name + ".bin"))
            arch = "v81" if self.bad and name == "zerosr20" else "v73"
            command[-1].write_text(json.dumps(graph_data(arch, name)))

    def build(self, out, border, bad=False):
        self.border, self.bad = border, bad
        out.mkdir(exist_ok=True)
        with patch.dict("os.environ", THOR_NPU_ST_BIAS="tensor", THOR_NPU_ST_BORDER="wrong"), \
                patch.object(sr.subprocess, "run", self.fake_sdk):
            sr.build(self.kit, self.kit, self.model, out, "v73", border)

    def test_second_context_failure_holds_both(self):
        out = self.kit / "partial"
        with self.assertRaises(ValueError):
            self.build(out, "symmetric", bad=True)
        self.assertEqual(list(out.glob("*.ctx")), [])
        self.assertFalse((out / "sr-build.json").exists())

    def test_explicit_control_build_and_stale_output(self):
        for border in ("edge", "symmetric"):
            out = self.kit / border
            self.build(out, border)
            report = json.loads((out / "sr-build.json").read_text())
            self.assertEqual(report["border"], border)
            self.assertNotIn(str(self.kit), str(report))
            for name in sr.INPUTS:
                self.assertEqual(sr.sha(out / (name + "_opt3.ctx")), report["contexts"][name]["context_sha256"])
            with self.assertRaises(ValueError):
                self.build(out, border)


class EvidenceTests(unittest.TestCase):
    def test_one_cell_padding_and_limit(self):
        for length in (1, 2, 16, 270, 360, 480, 640):
            axis = list(range(length))
            edge = [axis[0], *axis, axis[-1]]
            symmetric = [*axis[:1][::-1], *axis, *axis[-1:][::-1]]
            self.assertEqual(symmetric, edge)
        self.assertNotEqual(axis[:2][::-1], [axis[0]] * 2)

    def test_hardware_summary(self):
        folder = SUITE.parent / "measurements/evidence/turnip"
        ref = json.loads((folder / "f1-window.json").read_text())
        data = json.loads((folder / "symmetric.json").read_text())
        self.assertEqual(data["driver_sha256"], ref["binaries"]["libvulkan_freedreno.so"])
        self.assertEqual(set(data["runs"]), {"1280x720", "960x540"})
        shots = 0
        for size, row in data["runs"].items():
            name = "zerosr15" if size == "1280x720" else "zerosr20"
            self.assertEqual(row["inputs_32_sha256"], ref["runs"][size]["inputs_sha256"])
            self.assertEqual(row["edge_context_sha256"], ref["binaries"][f"npu_sr/ctx/{name}_opt3.ctx"])
            self.assertNotEqual(row["edge_context_sha256"], row["host_edge_context_sha256"])
            self.assertEqual(row["symmetric_context_sha256"], data["builds"]["v73"]["contexts"][name]["context_sha256"])
            self.assertEqual(row["challenge"]["edge"]["raw_fingerprints"], row["challenge"]["symmetric"]["raw_fingerprints"])
            for tag in ("edge", "symmetric"):
                proof = row["challenge"][tag]
                self.assertEqual((proof["executions"], len(proof["htp_accel_us"])), (16, 8))
                self.assertGreater(proof["min_sentinel_overwritten"], 1920 * 1080 * .98)
                self.assertEqual(proof["repeat_diff_bytes"], 0)
                self.assertGreater(proof["wall_profiled_us"], median(proof["htp_accel_us"]))
                self.assertEqual(proof["non_neutral"][1:3], [0, 0])
                for key in ("npu60", "npu60j"):
                    entry = row["timings"][tag][key]
                    self.assertEqual((entry["pairs"], entry["corrected"], entry["executions"]), (96, 96, 96))
                    self.assertLess(entry["sr_ms"][0], entry["service_ms"][0])
            window = row["window"]
            self.assertEqual((window["first"], window["frames"]), (ref["first"], ref["length"]))
            for output in window["output"].values():
                self.assertEqual(output["new_sha256"], output["prev_sha256"])
                self.assertEqual((output["unchanged"], output["diff_bytes"], output["peak"]), (12, 0, 0))
                shots += output["unchanged"]
        self.assertEqual(shots, 72)


if __name__ == "__main__":
    unittest.main()
