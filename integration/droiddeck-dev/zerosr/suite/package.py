"""Make two private review archives from a checked Android build. No installation or publishing."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import runpy
import subprocess
import zipfile

HERE = Path(__file__).resolve().parent
TRIAL = HERE.parent
THOR = TRIAL.parent
RESIDENT = THOR / "zerofg/bench/resident"
BASE = "6bd843f84368ce005aa4e87919f87e51720e16e1"
# The Android workers, stub generator, owners, inline client and their checks.
# Do not sweep unrelated experiments or generated FastRPC sources into the patch.
RESIDENT_INPUTS = (
    "resident.idl", "engine.h", "worker.cpp", "build.sh", "hexagon.sh",
    "adaptive/bands.h", "adaptive/bank.h", "adaptive/compass.h", "adaptive/consensus.h",
    "adaptive/foreground.h", "adaptive/meridian.h", "adaptive/overlap.h", "adaptive/pipeline.h",
    "adaptive/project.h", "adaptive/pyramid.h", "adaptive/remaining.h", "adaptive/schedule.h",
    "adaptive/settled.h", "adaptive/turn.h", "adaptive/view.h", "adaptive/check.cpp", "adaptive/check_bank.cpp",
    "adaptive/check_foreground.cpp", "adaptive/check_mesh.cpp", "adaptive/check_view.cpp",
    "adaptive/test.cpp", "adaptive/check_profile.sh", "adaptive/profile.sh",
    "adaptive/stack/publication.h", "adaptive/stack/publish.h", "adaptive/stack/publish_test.cpp",
    "adaptive/stack/publish_size_test.cpp", "adaptive/stack/publish_stream.py", "adaptive/stack/publish_test.sh",
    "present/link/inline.h", "present/link/inline.cpp", "present/link/owner.cpp",
    "present/link/client.hpp", "present/link/published.hpp", "present/link/timing.h",
    "present/link/timing.hpp", "present/link/build_inline.sh", "present/link/build_inline_checks.sh",
    "present/link/check_inline.cpp", "present/link/test.cpp",
)
CPP = "app/src/main/cpp/waylandcomp/src"
PATCH = "droiddeck-c83d4bc-jitter-sr.patch"
FG_PATCH = "zerofg-1e4b887c-clean-sync.patch"
NATIVE = ("neuron_fg/libzfn.a", "neuron_fg/neuron_npud", "neuron_fg/owner1080",
          "neuron_fg/owner720", "neuron_fg/720/libresident_skel.so",
          "neuron_fg/1080/libresident_skel.so", "npu_sr/zsr_npud", "pair_probe")
PROFILES = {
    "neuron": ("lite", "neuron", "candidate"),
    "neuron-light": ("off", "neuron", "candidate"),
    "gpu": ("lite", "gpu", "candidate"),
    "sr-only": ("npu", "off", "candidate"),
    "paired": ("npu", "neuron", "lab"),
    "paired-adaptive": ("npu", "neuron", "lab"),
    "paired-40": ("npu", "neuron", "lab"),
    "paired-60": ("npu", "neuron", "lab"),
    "htp-gpu": ("npu", "gpu", "lab"),
    "stock": ("off", "ui", "restore"),
}
PACE = {"paired-40": 40, "paired-60": 60}


def configs(name):
    grid, fg, status = PROFILES[name]
    active = status != "restore"
    layer = dict(mode="spirv" if active else "off", arm=int(active), pattern="rgss4",
                 w_guard=1, flip_y="auto", require_depth=1, require_depth_state=1,
                 auto_skip_upscale=1, auto_skip_scaled=1)
    if name in ("paired-adaptive", "paired-60"):
        layer["queue_us"] = 25000
    if name in PACE:
        layer["pace_fps"] = PACE[name]
    # The layer can wait for the previous receipt and apply the cap on entry to the next
    # present. That was measured on Grid Lite with generation at 60 only, and the layer
    # cannot identify a paired route. No profile above qualifies.
    if active and layer.get("pace_fps") == 60 and grid == "lite" and fg in ("neuron", "gpu"):
        layer["queue_us"] = 25000
        layer["queue_next"] = 2
    compositor = dict(enable=int(active), mode=int(active), grid=grid, npu_sync=0,
                      auto_skip_taa=1, phase_lag=0, sign=1, dump_frames=0, fg=fg,
                      fg_force_mult=2 if fg in ("neuron", "gpu") else 0,
                      neuron_mode=70, neuron_workers=4, neuron_corner=1)

    def encode(cfg):
        return "".join(f"{k}={v}\n" for k, v in cfg.items()).encode("ascii")
    return {"jitter-trial.conf": encode(layer), "compositor.conf": encode(compositor)}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def file_data(path):
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"invalid input: {path.name}")
    data = path.read_bytes()
    if not data:
        raise ValueError(f"invalid input: {path.name}")
    return data


def checked(data, sha, name):
    if digest(data) != sha:
        raise ValueError(f"stale input: {name}")
    return data


def addition(name, data):
    lines = data.replace(b"\r\n", b"\n").split(b"\n")
    newline = lines[-1] == b""
    if newline:
        lines.pop()
    prefix = (f"diff --git a/{name} b/{name}\nnew file mode 100644\n"
              f"--- /dev/null\n+++ b/{name}\n@@ -0,0 +1,{len(lines)} @@\n").encode()
    return prefix + b"".join(b"+" + line + b"\n" for line in lines) + (
        b"" if newline else b"\\ No newline at end of file\n")


def archive(path, payload):
    for name in payload:
        if (not name or PurePosixPath(name).is_absolute() or "\\" in name or
                ":" in name or ".." in name.split("/") or name == "SHA256SUMS"):
            raise ValueError(name)
    hashes = "".join(f"{digest(payload[name])}  {name}\n" for name in sorted(payload))
    with zipfile.ZipFile(path, "x") as z:
        for name, data in sorted({**payload, "SHA256SUMS": hashes.encode()}.items()):
            info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
            info.create_system = 3
            executable = name in NATIVE and not name.endswith((".a", ".so"))
            info.external_attr = (0o100755 if executable else 0o100644) << 16
            z.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(path) as z:
        if z.testzip() is not None or sorted(z.namelist()) != sorted([*payload, "SHA256SUMS"]):
            raise ValueError("bad archive")
        for name in payload:
            checked(z.read(name), digest(payload[name]), name)
    print(digest(path.read_bytes()), path.name)


def engine_manifest(receipt):
    data = file_data(TRIAL / "app/gpu/zerofg.json")
    pins = json.loads(data)
    for field in ("zerofg", "directRgba8", "denseFlow", "zeroFgPatch"):
        if receipt.get(field) != pins["revision" if field == "zerofg" else field]:
            raise ValueError("unexpected ZeroFG build input " + field)
    return data


def git(root, *args):
    return subprocess.check_output([
        "git", "--no-lazy-fetch", "--no-replace-objects", "-c", "core.autocrlf=false",
        "-c", "core.eol=lf", "-C", str(root), *args,
    ])


def neuron_patches():
    # The 720p publisher includes the ZeroSR adapter outside resident/.
    # Keep the old patch root intact and supply a separate workspace patch.
    diff = ("diff", "--relative", "--no-ext-diff", "--no-textconv", "--no-renames",
            "--src-prefix=a/", "--dst-prefix=b/", "--full-index", BASE, "HEAD", "--")
    resident = git(RESIDENT, *diff, *RESIDENT_INPUTS)
    motion = git(THOR.parents[1], *diff, "tools/thor-npu/ideas/neural_upscale/neuron_pair.h",
                 "tools/thor-npu/ideas/neural_upscale/neuron_motion.cpp")
    if not motion or not all(key in resident for key in (
            b"ZFN_CACHE_PAIR", b"merge_layer(", b"turn_intervals(", b"struct WideSeed",
            b"struct WideSearch", b"coarse_windows(", b"adaptive/stack/publish.h", b"resident.idl")):
        raise ValueError("missing Neuron changes")
    return {"neuron-resident.patch": resident, "neuron-motion.patch": motion}


def measurements(folder):
    """Read committed reports by object ID, never through a staging file or symlink."""
    tree = {}
    for row in git(folder, "ls-tree", "-rz", "HEAD", "--", "evidence", "SKYRIM.md").split(b"\0"):
        if row:
            entry, name = row.split(b"\t", 1)
            mode, _, oid = entry.split()
            tree[name.decode("utf-8")] = (mode, oid.decode("ascii"))

    def read(name):
        if name not in tree or tree[name][0] not in (b"100644", b"100755"):
            raise ValueError(f"missing or invalid committed report: {name}")
        return git(folder, "cat-file", "blob", tree[name][1])

    reports = {}
    results = None
    for name in tree:
        if name.startswith("evidence/") and name.endswith(".json"):
            if not re.fullmatch(r"evidence/(?:[A-Za-z0-9_-]+/)*[A-Za-z0-9_-][A-Za-z0-9_.-]*[.]json", name):
                raise ValueError(f"invalid report name: {name}")
            reports[name] = read(name)
            parsed = json.loads(reports[name])
            if name == "evidence/turnip/results.json":
                results = parsed
    if not isinstance(results, dict):
        raise ValueError("missing or invalid Turnip results")
    if "SKYRIM.md" in tree:
        reports["SKYRIM.md"] = read("SKYRIM.md")
    # The two post studies link small pieces of diagnostic source. Do not
    # include unrelated programs, captures or local files from the directory.
    for name in ("evidence/turnip/strip1.frag", "evidence/turnip/post-start-probe.c"):
        if name in tree:
            reports[name] = read(name)
    for name in ("f1/1-1-70.txt", "f1/3-2-70.txt", "f1/binaries.sha256", "turnip/baseline.txt"):
        reports["evidence/" + name] = read("evidence/" + name)
    for case in results["runs"]:
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9.-]*", case):
            raise ValueError("invalid replay name")
        name = f"evidence/turnip/{case}.txt"
        reports[name] = read(name)
    return reports, results["binaries"]


def assemble(root, dest):
    meta = file_data(root / "native/build.json")
    receipt = json.loads(meta)
    if receipt.get("zeroLab") or receipt.get("droidDeckLab") or receipt.get("pairCheck"):
        raise ValueError("expected standalone compositor build")
    if "srDriverCache" in receipt or "srLazyFallback" in receipt:
        raise ValueError("private app SR startup options do not belong in the c83d4bc archive")
    if "gpuFastDrop" in receipt or "gpuPacedGroups" in receipt:
        raise ValueError("the c83d4bc archive requires its original GPU planner")
    engine = engine_manifest(receipt)
    runtime = {name: file_data(root / name) for name in NATIVE}
    lib = "libdroiddeckwayland.so"
    runtime[lib] = checked(file_data(root / "native" / lib), receipt["compositor"], lib)
    c = TRIAL / "compositor"
    patch_input = file_data(c / PATCH)
    patch = patch_input.replace(b"\r\n", b"\n")
    sources = [c / "framegen_neuron.cpp", TRIAL / "layer/jitter_shm.h",
               TRIAL / "npu_sr/zsr_npu_proto.h", RESIDENT / "present/link/inline.h"]
    # build_overlay copies every top-level header. Match its receipt, but
    # never pick up untracked headers in the source archive.
    headers = git(c, "ls-files", "-z", "--", ":(glob)*.h")
    sources.extend(c / name.decode("utf-8") for name in headers.split(b"\0") if name)
    expected = receipt["overlay"]
    if set(expected) != {p.name for p in sources} | {PATCH, "libzfn.a"}:
        raise ValueError("unexpected compositor inputs")
    review = {"source/compositor/" + PATCH: checked(patch_input, expected[PATCH], PATCH)}
    checked(runtime["neuron_fg/libzfn.a"], expected["libzfn.a"], "libzfn.a")
    for src in sorted(sources, key=lambda p: p.name):
        data = checked(file_data(src), expected[src.name], src.name)
        patch += addition(f"{CPP}/{src.name}", data)
        if src.is_relative_to(TRIAL):
            review["source/" + src.relative_to(TRIAL).as_posix()] = data
    review["droiddeck.patch"] = patch
    # Preserve both the documented exporter path and build_overlay's relative imports.
    gpu = TRIAL / "app/gpu"
    layer = runpy.run_path(str(gpu / "export_zerofg.py"))
    dispatch = layer["dispatch_recipe"]()
    camera = layer["camera_recipe"]()
    continued = layer["camera_recipe"](continued=True)
    cameras = (layer["CAMERA_SHA256"], layer["CONTINUED_SHA256"])
    selected = receipt.get("gpuDispatch")
    if layer["camera_selection"](runtime[lib]) != (selected if selected in cameras else None):
        raise ValueError("compositor and camera dispatch receipt disagree")
    if "gpuDispatch" in receipt and selected not in (layer["DISPATCH_SHA256"], *cameras):
        raise ValueError("unexpected GPU dispatch receipt")
    recipe = layer["layer_recipe"]()
    manifest = checked(file_data(gpu / "layer-repair.json"), layer["REPAIR_SHA256"], "layer-repair.json")
    overlay = "zerofg-layer-repair.patch"
    export = {"export_zerofg.py": file_data(gpu / "export_zerofg.py"),
              "layer-repair.json": manifest, overlay: checked(file_data(gpu / overlay), recipe["patch"], overlay),
              "ndk_host.ps1": file_data(gpu / "ndk_host.ps1"), "zerofg.json": engine,
              FG_PATCH: checked(file_data(gpu / FG_PATCH), receipt["zeroFgPatch"], FG_PATCH)}
    for verifier in ("check_dispatch.py", "check_gpu_shaders.py", "fast_drop.py"):
        export[verifier] = file_data(gpu / verifier)
    export["dispatch.json"] = checked(file_data(gpu / "dispatch.json"), layer["DISPATCH_SHA256"], "dispatch.json")
    export["zerofg-dispatch.patch"] = checked(file_data(gpu / "zerofg-dispatch.patch"),
                                              dispatch["patch"], "zerofg-dispatch.patch")
    for name, expected in (("camera-turn.json", layer["CAMERA_SHA256"]),
                           ("zerofg-camera-turn.patch", camera["patch"]),
                           ("continued-turns.json", layer["CONTINUED_SHA256"]),
                           ("zerofg-continued-turns.patch", continued["patch"])):
        export[name] = checked(file_data(gpu / name), expected, name)
    for prefix in ("app/gpu/", "source/app/gpu/"):
        review.update({prefix + name: data for name, data in export.items()})
    for name in ("layer/build.ps1", *("tests/layer/harness/" + n for n in (
                     "jitter_harness.c", "geom.vert", "geom.frag", "deferred.vert", "deferred.frag",
                     "hud.vert", "hud.frag", "hud_ldr.frag")),
                 "neuron_fg/build_neuron_fg.ps1", "neuron_fg/neuron_fg_bench.cpp",
                 "npu_sr/build_npu_sr.ps1", "compositor/gen_grid_weights.py",
                 "layer/jitter_trial_layer.c", "layer/jitter_dci_sizes.h", "layer/gen_dci_sizes.py",
                 "layer/spirv_jitter.h", "layer/stub_libc.c", "tests/layer/test_spirv_patch.c", "npu_sr/zsr_npud.cpp", "npu_sr/grid_graph.h", "npu_sr/grid_q8.h",
                 "neuron_fg/neuron_npud.cpp", "neuron_fg/owner_stack_init.cpp"):
        review["source/" + name] = file_data(TRIAL / name)
    for name in ("jitter_sr.frag", "jitter_cam.frag", "jitter_motion.frag", "jitter_rolling.frag", "luma_fold.comp",
                 "grid_first.frag", "grid_hidden.frag", "grid_head15.comp", "grid_head20.comp", "grid_continuous.comp",
                 *sorted(p.name for p in c.glob("jsr_acc*.frag"))):
        review["source/compositor/" + name] = file_data(c / name)
    review.update(neuron_patches())
    for name in ("metrics.py", "midpoints.py", "fixture.py", "video_input.py", "turnip_metrics.py", "pair_delivery.py",
                 "check_cells.py", "pair_input.py", "pair_telemetry.py", "test_pair_telemetry.py", "presentation.py", "presentation.sh",
                 "gameplay.py", "order_linear.py", "order_integrated.py", "order_integrated.patch",
                 "test_order_linear.py", "test_order_integrated.py", "test_pair_delivery.py"):
        review["suite/" + name] = file_data(HERE / name)
    for name in ("pair_probe.cpp", "pair_check.hpp", "sequence_test.cpp", "verify_test.cpp",
                 "verify_bounds_test.cpp", "protocol_test.cpp", "private_child.hpp",
                 "turnip_replay.cpp", "turnip_replay.c", "turnip_trace.h", "host_chain.c", "host_chain.py",
                 "host_cells.h", "host_motion.h", "host_packet.h", "build_overlay.ps1", "build_probe.ps1",
                 "build_turnip.ps1", "turnip_hooks.ps1", "run_isolated.ps1", "compile_sr.sh", "verify_sr.py"):
        review["source/suite/" + name] = file_data(HERE / name)
    review["source/app/phone/compile.sh"] = file_data(TRIAL / "app/phone/compile.sh")
    reports, tested = measurements(TRIAL / "measurements")
    # Rebuilds may have different build IDs. Never claim that historical
    # timing receipts were taken on a different set of binaries.
    comparison = {name: digest(data) == tested[name] for name, data in runtime.items() if name in tested}
    comparison[lib] = digest(runtime[lib]) == tested["native/" + lib]
    if (root / "turnip_replay").is_file():
        comparison["turnip_replay"] = digest(file_data(root / "turnip_replay")) == tested["turnip_replay"]
    for abi in ("android-bionic-aarch64", "linux-aarch64"):
        for name in ("libVkLayer_thor_jitter_trial.so", "VkLayer_thor_jitter_trial.json"):
            runtime[f"layer/{abi}/{name}"] = file_data(root / "layer/out" / f"jitter-trial-{abi}" / name)
    # Either archive keeps the folders of the source tree, so the guides, the
    # measurements and their evidence still find each other.
    shared = {**{"measurements/" + name: data for name, data in reports.items()},
              "build.json": meta, "app/gpu/zerofg.json": engine,
              "app/gpu/layer-repair.json": manifest,
              "app/gpu/dispatch.json": export["dispatch.json"],
              "app/gpu/camera-turn.json": export["camera-turn.json"],
              "app/gpu/continued-turns.json": export["continued-turns.json"],
              "profiles.json": (json.dumps(PROFILES, indent=2) + "\n").encode(),
              "turnip-build-match.json": (json.dumps(comparison, indent=2, sort_keys=True) + "\n").encode()}
    for name in ("suite/presentation.patch", *git(TRIAL, "ls-files", "-z", "--", "*.md").decode("utf-8").split("\0")):
        if name:
            shared[name] = file_data(TRIAL / name)
    for profile, (_, _, level) in PROFILES.items():
        for name, data in configs(profile).items():
            shared[f"profiles/{level}/{profile}/{name}"] = data
    dest.mkdir(parents=True, exist_ok=False)
    archive(dest / "Zero-review.zip", {**shared, **review})
    archive(dest / "Zero-private-arm64.zip", {**shared, **runtime})


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("root", type=Path)
    ap.add_argument("destination", type=Path)
    args = ap.parse_args()
    assemble(args.root, args.destination)
