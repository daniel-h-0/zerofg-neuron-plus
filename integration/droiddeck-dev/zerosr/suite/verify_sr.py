"""Build and check ZeroSR HTP contexts offline. Invoked by compile_sr.sh."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess

INPUTS = {"zerosr15": (360, 640, 9), "zerosr20": (270, 480, 16)}
TARGETS = {"v73": 66, "v81": 87}
BORDERS = ("symmetric", "edge")
GRAPH = "thor_npu_selftest"


def check(ok, what):
    if not ok:
        raise ValueError(what)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_json(path, data):
    with path.open("x", encoding="utf-8") as f:
        json.dump(data, f, indent=2)
        f.write("\n")


def plan_inputs(kit, name):
    # The one-cell padding equivalence applies to these stride-1 3x3 layers.
    folder = kit / "npu_sr" / name
    plan, quant = folder / "plan.txt", folder / "quant.txt"
    expected = []
    previous = "in8"
    for i in range(1, 7):
        channels = 16 if i < 6 else INPUTS[name][2]
        expected.append(f"conv y{i} {previous} 3 1 {channels}".split())
        previous = f"y{i}"
    expected.append(["out", "y6"])
    actual = [line.split() for line in plan.read_text().splitlines() if line.strip()]
    check(actual == expected, f"unexpected {name} plan")
    check(quant.stat().st_size > 0, f"empty {name} quantization")
    return plan, quant


def target_config(target):
    graph = {"graph_names": [GRAPH], "O": 3}
    if target == "v73":
        graph.update(vtcm_mb=4, hvx_threads=4)
    device = {"device_id": 0, "soc_model": TARGETS[target], "dsp_arch": target, "pd_session": "unsigned"}
    return {"graphs": [graph], "devices": [device]}


def validate(data, target, name):
    info = data["info"]
    check(info["contextMetadata"]["info"]["dspArch"] == int(target[1:]) and
          info["socModel"] == TARGETS[target], "wrong HTP target")
    [graph] = info["graphs"]
    g = graph["info"]
    check(info["numGraphs"] == 1 and g["graphName"] == GRAPH and
          g["numGraphInputs"] == g["numGraphOutputs"] == 1, "unexpected graph interface")
    h, w, channels = INPUTS[name]
    for key, tag, role, c, scale, offset in (
            ("graphInputs", "in8", "WRITE", 4, 1 / 255, 0),
            ("graphOutputs", "y6", "READ", channels, .46 / 127, -128)):
        [tensor] = g[key]
        t = tensor["info"]
        check(t["name"] == tag and t["type"] == "QNN_TENSOR_TYPE_APP_" + role and
              t["rank"] == 4 and t["dimensions"] == [1, h, w, c] and
              t["dataFormat"] == "QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER" and
              t["dataType"] == "QNN_DATATYPE_UFIXED_POINT_8", f"{name} {key} layout")
        q = t["quantizeParams"]
        check(q["definition"] == "QNN_DEFINITION_DEFINED" and
              q["quantizationEncoding"] == "QNN_QUANTIZATION_ENCODING_SCALE_OFFSET" and
              q["scaleOffset"]["offset"] == offset and
              math.isclose(q["scaleOffset"]["scale"], scale, rel_tol=1e-6), f"{name} {key} encoding")
    blob = g["graphBlobInfo"]["info"]
    check(blob["optimizationLevel"] == 3, "HTP optimization level")
    if target == "v73":
        check(blob["vtcmSize"] == 4 and blob["numHvxThreads"] == 4, "v73 memory or thread count")
    return {"qnn": info["buildId"], "vtcm_mb": blob["vtcmSize"], "hvx_threads": blob["numHvxThreads"]}


def build(sdk, kit, model, out, target, border):
    lib = sdk / "lib/x86_64-linux-clang"
    bin_dir = sdk / "bin/x86_64-linux-clang"
    env = {k: v for k, v in os.environ.items() if not k.startswith("THOR_NPU_ST")}
    libs = [str(lib), env.get("QNN_HOST_LIBS"), env.get("LD_LIBRARY_PATH")]
    env.update(LD_LIBRARY_PATH=":".join(filter(None, libs)), THOR_NPU_ST="plan",
               THOR_NPU_ST_C="4", THOR_NPU_ST_BORDER=border)
    inputs = {name: plan_inputs(kit, name) for name in INPUTS}
    files = ["target.json", "config.json", "sr-build.json"]
    files.extend(name + suffix for name in INPUTS for suffix in (".bin", ".json", "_opt3.ctx"))
    check(not any(os.path.lexists(out / f) for f in files), "use a fresh OUT for each build")
    write_json(out / "target.json", target_config(target))
    write_json(out / "config.json", {"backend_extensions": {
        "shared_library_path": "libQnnHtpNetRunExtensions.so", "config_file_path": "target.json"}})
    receipt = {"target": target, "soc": TARGETS[target], "border": border,
               "model_source_sha256": sha(model), "contexts": {}}
    for name, (plan, quant) in inputs.items():
        h, w, _ = INPUTS[name]
        env.update(THOR_NPU_ST_H=str(h), THOR_NPU_ST_W=str(w),
                   THOR_NPU_ST_PLAN=str(plan), THOR_NPU_ST_QUANT=str(quant))
        subprocess.run([bin_dir / "qnn-context-binary-generator", "--backend", lib / "libQnnHtp.so",
                        "--model", "./plan.so", "--binary_file", name, "--config_file", "config.json",
                        "--output_dir", "."], cwd=out, env=env, check=True)
        binary = out / (name + ".bin")
        metadata = out / (name + ".json")
        check(binary.stat().st_size > 0, f"empty {name} context")
        subprocess.run([bin_dir / "qnn-context-binary-utility", "--context_binary", binary,
                        "--json_file", metadata], cwd=out, env=env, check=True)
        item = validate(json.loads(metadata.read_text()), target, name)
        item.update(plan_sha256=sha(plan), quant_sha256=sha(quant), context_sha256=sha(binary))
        receipt["contexts"][name] = item
    # No deployable filename until both utilities have checked both graphs.
    for name, item in receipt["contexts"].items():
        data = (out / (name + ".bin")).read_bytes()
        check(hashlib.sha256(data).hexdigest() == item["context_sha256"], "output changed during build")
        with (out / (name + "_opt3.ctx")).open("xb") as f:
            f.write(data)
        print(name, item["context_sha256"])
    write_json(out / "sr-build.json", receipt)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=TARGETS)
    parser.add_argument("border", choices=BORDERS)
    args = parser.parse_args()
    build(*(Path(os.environ[k]).resolve() for k in ("SDK", "KIT", "MODEL", "OUT")),
          args.target, args.border)
