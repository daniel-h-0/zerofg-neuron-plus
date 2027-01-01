"""Recheck the native trial against an independent build and the scored replay."""

import argparse
import json
import shutil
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


def changes(before, after, *, use_kestrel=False):
    match(set(before), set(after), "overlay inventory")
    changed = sorted(k for k in before if before[k] != after[k])
    headers = [
        name.replace(".", "_") + ".h" for name in native.stages(use_kestrel).values()
    ]
    match(changed, sorted(["jsr_acc.h", *headers]), "unexpected header changes")
    return changed


MODULES = {"native/libdroiddeckwayland.so", "gpu/libzerogpucheck.so"}
COMPONENTS = {"npu_sr/zsr_npud"} | {
    f"layer/out/jitter-trial-{target}-aarch64/{name}"
    for target in ("android-bionic", "linux")
    for name in ("libVkLayer_thor_jitter_trial.so", "VkLayer_thor_jitter_trial.json")
}


def source_path(name):
    path = Path(name)
    if name in MODULES | COMPONENTS | {"native/libzerocheck.so"}:
        return Path("staging") / path
    if name in ("owner720", "owner1080"):
        return Path("workers") / path
    if path.parts[0] in ("v73", "v81"):
        if path.parts[1:] in (("zerosr15_opt3.ctx",), ("zerosr20_opt3.ctx",)):
            return path
        if path.parts[1:] in (
            ("720", "libresident_skel.so"),
            ("1080", "libresident_skel.so"),
        ):
            return Path("workers") / path
    raise ValueError(f"unknown native artifact {name}")


def matched_files(before, after):
    """Change only the compositor and its paired diagnostic. Pin one DSP build."""
    match(set(before), set(after), "pair inventory")
    if not MODULES <= before.keys():
        raise ValueError("missing native pair")
    result = {}
    for name in before:
        path = source_path(name)
        if name in MODULES:
            if before[name] == after[name]:
                raise ValueError(f"unchanged trial module {name}")
            result[str(Path("reference") / path)] = before[name]
            result[str(Path("coast") / path)] = after[name]
        else:
            if not name.endswith("/libresident_skel.so"):
                match(after[name], before[name], name)
            result[str(Path("shared") / path)] = before[name]
    return result


def verify_pair(root, files):
    if root.is_symlink() or not root.is_dir():
        raise ValueError("missing comparison directory")
    found = {}
    for path in root.rglob("*"):
        if path.is_symlink():
            raise ValueError("symlink inside comparison directory")
        if not path.is_dir():
            found[str(path.relative_to(root))] = digest(path)
    match(found, files, "comparison payloads")


def write_pair(root, stock, trial, files):
    root.mkdir(mode=0o700)
    for name, expected in files.items():
        group, relative = name.split("/", 1)
        source = (trial if group == "coast" else stock) / relative
        target = root / name
        match(digest(source), expected, name)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(source, target)
    verify_pair(root, files)


def inventory(out):
    """Pin exact worker bytes even when a new Hexagon compile is not identical."""
    result = {}
    stage = out / "staging"
    build = read(stage / "native/build.json")
    probe = read(stage / "gpu/probe.json")
    match(probe["compositor"], build["compositor"], "GPU probe pairing")
    components = read(stage / "zero-components.json")
    match(set(components["outputs"]), COMPONENTS, "layer and worker outputs")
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
    recorded = read(trial / "coast-native.json")
    receipt = native.verify(
        trial,
        recovery_only=recorded["trial"] == "coast-recovery",
        use_tide=recorded["trial"] == "tide",
        use_swell=recorded["trial"] == "swell",
        use_surf=recorded["trial"] == "surf",
        use_wake=recorded["trial"] == "wake",
        use_brake=recorded["trial"] == "brake",
        use_reef=recorded["trial"] == "reef",
        use_cove=recorded["trial"] == "cove",
        use_finch=recorded["trial"] == "finch",
        use_kestrel=recorded["trial"] == "kestrel",
        use_merlin=recorded["trial"] == "merlin",
        use_lark=recorded["trial"] == "lark",
        use_smooth=recorded["trial"] == "smooth",
        use_wren=recorded["trial"] == "wren",
        use_direction=recorded["trial"] == "direction",
    )
    match(recorded, receipt, "native receipt")
    builds = [read(d / "staging/native/build.json") for d in (stock, trial)]
    diff = changes(
        *(b.pop("overlay") for b in builds),
        use_kestrel=receipt["trial"] in ("kestrel", "merlin"),
    )
    for b in builds:
        b.pop("compositor")
    match(*builds, "native settings")
    before, after = map(inventory, (stock, trial))
    pair = matched_files(before, after)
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
        "comparison": pair,
    }


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("stock", "trial", "output"):
        p.add_argument(name, type=Path)
    mode = p.add_mutually_exclusive_group()
    mode.add_argument(
        "--pair", type=Path, help="prepare a new matched comparison directory"
    )
    mode.add_argument(
        "--verify-pair",
        type=Path,
        help="verify existing files and receipt without writing",
    )
    args = p.parse_args()
    stock, trial = args.stock.resolve(), args.trial.resolve()
    summary = compare(stock, trial)
    if args.verify_pair:
        match(read(args.output), summary, "preflight receipt")
        verify_pair(args.verify_pair, summary["comparison"])
    else:
        if args.pair:
            if args.output.exists() or args.output.is_symlink():
                raise FileExistsError(args.output)
            root = args.pair.resolve()
            if any(
                root.is_relative_to(b) for b in (stock, trial)
            ) or args.output.resolve().is_relative_to(root):
                raise ValueError("keep comparison, receipt and builds separate")
            write_pair(args.pair, stock, trial, summary["comparison"])
        with args.output.open("x") as f:
            json.dump(summary, f, indent=2, sort_keys=True)
            f.write("\n")
    print("Verified the embedded replay, native overlay and both DSP payloads.")
    print("Byte differences from the reference", summary["differentArtifacts"])
    if args.pair or args.verify_pair:
        print("Verified matched files", len(summary["comparison"]))
