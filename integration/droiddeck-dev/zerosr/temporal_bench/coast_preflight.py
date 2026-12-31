"""Recheck the native trial against an independent build and the scored replay."""

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

import coast_native as native


def read(path):
    return json.loads(path.read_bytes())


def digest(path):
    if path.is_symlink() or not path.is_file() or not path.stat().st_size:
        raise ValueError(f"missing build output {path.name}")
    return native.sha(path.read_bytes())


def match(actual, expected, label):
    if actual != expected:
        raise ValueError(f"Coast comparison mismatch for {label}")


def changes(before, after):
    match(set(before), set(after), "overlay inventory")
    changed = sorted(k for k in before if before[k] != after[k])
    headers = [name.replace(".", "_") + ".h" for name in native.STAGES.values()]
    match(changed, sorted(["jsr_acc.h", *headers]), "unexpected header changes")
    return changed


def inventory(out):
    """Pin exact worker bytes even when a new Hexagon compile is not identical."""
    result = {}
    stage = out / "staging"
    build = read(stage / "native/build.json")
    probe = read(stage / "gpu/probe.json")
    match(probe["compositor"], build["compositor"], "GPU probe pairing")
    components = read(stage / "zero-components.json")
    match(components["ndk"], build["ndk"], "NDK")
    for name, expected in {
        "native/libdroiddeckwayland.so": build["compositor"],
        "native/libzerocheck.so": build["pairCheck"],
        "gpu/libzerogpucheck.so": probe["probe"],
        **components["outputs"],
    }.items():
        if Path(name).is_absolute() or ".." in Path(name).parts:
            raise ValueError("non-local component")
        match(digest(stage / name), expected, name)
        result[name] = expected

    for height in ("720", "1080"):
        name = f"owner{height}"
        result[name] = digest(out / "workers" / name)
        match(digest(out / "kit/neuron_fg" / name), result[name], name)
    for arch in ("v73", "v81"):
        sr = read(out / arch / "sr-build.json")
        match(sr["target"], arch, "DSP target")
        match(sr["border"], "symmetric", "padding")
        for model in ("zerosr15", "zerosr20"):
            name = f"{arch}/{model}_opt3.ctx"
            result[name] = digest(out / name)
            match(result[name], sr["contexts"][model]["context_sha256"], name)
            if arch == "v73":
                match(digest(out / "payload/ctx" / Path(name).name), result[name], name)
        for height in ("720", "1080"):
            name = f"{arch}/{height}/libresident_skel.so"
            result[name] = digest(out / "workers" / name)
            dest = out / ("kit/neuron_fg" if arch == "v73" else arch)
            match(digest(dest / height / "libresident_skel.so"), result[name], name)
    return result


def compare(stock, trial):
    if stock.resolve() == trial.resolve() or (stock / "coast").exists():
        raise ValueError("use an independent reference build")
    receipt = native.verify(trial)
    match(read(trial / "coast-native.json"), receipt, "native receipt")
    builds = [read(d / "staging/native/build.json") for d in (stock, trial)]
    diff = changes(*(b.pop("overlay") for b in builds))
    for b in builds:
        b.pop("compositor")
    match(*builds, "native settings")
    before, after = map(inventory, (stock, trial))
    match(set(before), set(after), "components")
    for name, expected in before.items():
        if not name.endswith(
            ("libresident_skel.so", "libdroiddeckwayland.so", "libzerogpucheck.so")
        ):
            match(after[name], expected, name)
    # Rebuild from the patched Android source, not a previous host export.
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "replay"
        script = trial / "coast/replay/temporal_bench/build_chain.sh"
        cpp = trial / "staging/native/dd/app/src/main/cpp"
        subprocess.run(["sh", script, cpp, exe], check=True)
        match(digest(exe), receipt["replay"], "scored host replay")
    return {
        "native": receipt,
        "changedHeaders": diff,
        "differentArtifacts": sorted(k for k in after if before[k] != after[k]),
        "artifacts": after,
    }


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("stock", "trial", "output"):
        p.add_argument(name, type=Path)
    args = p.parse_args()
    summary = compare(args.stock.resolve(), args.trial.resolve())
    with args.output.open("x") as f:
        json.dump(summary, f, indent=2, sort_keys=True)
        f.write("\n")
    print("Verified the embedded replay, native overlay and both DSP payloads.")
    print("Byte differences from the reference", summary["differentArtifacts"])
