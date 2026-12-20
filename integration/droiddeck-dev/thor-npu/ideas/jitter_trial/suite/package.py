"""Make two private review archives from a checked Android build. No installation or publishing."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import subprocess
import zipfile

HERE = Path(__file__).resolve().parent
TRIAL = HERE.parent
THOR = TRIAL.parents[1]
RESIDENT = THOR / "zerofg/bench/resident"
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
    data = path.read_bytes()
    if not data or path.is_symlink():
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
    data = file_data(HERE / "droiddeck/gpu/zerofg.json")
    pins = json.loads(data)
    for field in ("zerofg", "directRgba8", "denseFlow", "zeroFgPatch"):
        if receipt.get(field) != pins["revision" if field == "zerofg" else field]:
            raise ValueError("unexpected ZeroFG build input " + field)
    return data


def assemble(root, dest):
    meta = file_data(root / "native/build.json")
    receipt = json.loads(meta)
    engine = engine_manifest(receipt)
    runtime = {name: file_data(root / name) for name in NATIVE}
    lib = "libdroiddeckwayland.so"
    runtime[lib] = checked(file_data(root / "native" / lib), receipt["compositor"], lib)
    c = TRIAL / "compositor"
    patch = file_data(c / PATCH).replace(b"\r\n", b"\n")
    sources = [c / "framegen_neuron.cpp", TRIAL / "jitter_shm.h",
               TRIAL / "npu_sr/zsr_npu_proto.h", RESIDENT / "present/link/inline.h"]
    sources.extend(c / (name + ".h") for name in (
        "framegen_neuron", "grid_first_frag", "grid_head15_comp", "grid_head20_comp", "grid_continuous", "grid_continuous_comp",
        "grid_hidden_frag", "grid_weights", "jitter_cam_frag", "jitter_motion_frag", "jitter_detail_frag",
        "jitter_rolling_frag", "jsr_motion", "zero_fold", "zero_timeline",
        "jitter_cell_frag", "jitter_cell_spatial_frag", "jitter_cell_detail_frag", "jsr_r8",
        "jitter_npu_grid", "jitter_sequence", "jitter_verify", "jitter_scene_frag", "jitter_sr_frag", "jitter_spatial_frag", "jitter_sr_hook", "luma_fold_comp", "zsr_unfold", "zero_transport"))
    expected = receipt["overlay"]
    if set(expected) != {p.name for p in sources} | {PATCH, "libzfn.a"}:
        raise ValueError("unexpected compositor inputs")
    checked(file_data(c / PATCH), expected[PATCH], PATCH)
    checked(runtime["neuron_fg/libzfn.a"], expected["libzfn.a"], "libzfn.a")
    for src in sorted(sources, key=lambda p: p.name):
        data = checked(file_data(src), expected[src.name], src.name)
        patch += addition(f"{CPP}/{src.name}", data)
    review = {
        "droiddeck.patch": patch,
        FG_PATCH: checked(file_data(HERE / "droiddeck/gpu" / FG_PATCH), receipt["zeroFgPatch"], FG_PATCH),
    }
    for name in ("jitter_trial_layer.c", "jitter_dci_sizes.h", "gen_dci_sizes.py", "jitter_shm.h", "spirv_jitter.h", "test_spirv_patch.c",
                 "stub_libc.c", "npu_sr/zsr_npud.cpp", "npu_sr/zsr_npu_proto.h", "npu_sr/grid_graph.h", "npu_sr/grid_q8.h",
                 "neuron_fg/neuron_npud.cpp", "neuron_fg/owner_stack_init.cpp",
                 "compositor/jitter_sequence.h", "compositor/jitter_verify.h", "compositor/zsr_unfold.h"):
        review["source/" + name] = file_data(TRIAL / name)
    for name in ("jitter_sr.frag", "jitter_cam.frag", "jitter_motion.frag", "jitter_rolling.frag", "luma_fold.comp",
                 "grid_first.frag", "grid_hidden.frag", "grid_head15.comp", "grid_head20.comp", "grid_continuous.comp"):
        review["source/compositor/" + name] = file_data(c / name)
    # The core already exists in the workspace. Carry the exact incremental changes.
    paths = ("adaptive/schedule.h", "adaptive/bank.h", "adaptive/turn.h",
             "adaptive/consensus.h", "adaptive/overlap.h", "adaptive/check.cpp",
             "adaptive/test.cpp", "adaptive/view.h", "adaptive/check_view.cpp",
             "adaptive/pyramid.h", "worker.cpp", "present/link/inline.h",
             "present/link/inline.cpp", "present/link/owner.cpp")
    review["neuron-resident.patch"] = subprocess.check_output(
        ["git", "-C", str(RESIDENT), "diff", "--no-ext-diff", "--relative",
         "6bd843f8", "HEAD", "--", *paths])
    if not all(key in review["neuron-resident.patch"]
               for key in (b"ZFN_CACHE_PAIR", b"merge_layer(", b"turn_intervals(",
                           b"struct WideSeed", b"struct WideSearch", b"coarse_windows(")):
        raise ValueError("missing Neuron changes")
    for name in ("metrics.py", "midpoints.py", "fixture.py", "video_input.py", "turnip_metrics.py",
                 "check_cells.py", "evidence/turnip/direct-cells.json",
                 "evidence/turnip/symmetric.json", "evidence/turnip/scheduling.json", "evidence/turnip/polling.json",
                 "evidence/turnip/current.json", "evidence/turnip/parallel.json",
                 "evidence/turnip/hvx.json", "evidence/turnip/hvx-search.json",
                 "presentation.py", "presentation.sh", "presentation.patch", "evidence/presentation.json",
                 "gameplay.py", "evidence/lab-gameplay.json",
                 "evidence/queue.json", "evidence/pathogenic.json", "evidence/turnip/f1-window.json",
                 "pair_probe.cpp", "pair_check.hpp", "sequence_test.cpp", "verify_test.cpp",
                 "protocol_test.cpp", "private_child.hpp", "turnip_replay.cpp", "turnip_replay.c",
                 "evidence/f1/1-1-70.txt", "evidence/f1/3-2-70.txt",
                 "evidence/f1/binaries.sha256", "evidence/turnip/baseline.txt"):
        prefix = "source/suite/" if name.endswith((".cpp", ".c", ".hpp")) else ""
        review[prefix + name] = file_data(HERE / name)
    for name in ("build_turnip.ps1", "run_isolated.ps1", "compile_sr.sh", "verify_sr.py",
                 "droiddeck/phone/compile.sh"):
        review["source/suite/" + name] = file_data(HERE / name)
    receipts = "evidence/turnip/"
    results = file_data(HERE / receipts / "results.json")
    review[receipts + "results.json"] = results
    evidence = json.loads(results)
    # Rebuilds may have different build IDs. Never claim that historical
    # timing receipts were taken on a different set of binaries.
    tested = evidence["binaries"]
    comparison = {name: digest(data) == tested[name] for name, data in runtime.items() if name in tested}
    comparison[lib] = digest(runtime[lib]) == tested["native/" + lib]
    if (root / "turnip_replay").is_file():
        comparison["turnip_replay"] = digest(file_data(root / "turnip_replay")) == tested["turnip_replay"]
    for case in evidence["runs"]:
        if not case.isascii() or not all(ch.isalnum() or ch in ".-" for ch in case):
            raise ValueError("invalid replay name")
        name = receipts + case + ".txt"
        review[name] = file_data(HERE / name)
    for abi in ("android-bionic-aarch64", "linux-aarch64"):
        for name in ("libVkLayer_thor_jitter_trial.so", "VkLayer_thor_jitter_trial.json"):
            runtime[f"layer/{abi}/{name}"] = file_data(root / "layer/out" / f"jitter-trial-{abi}" / name)
    shared = {"README.md": file_data(HERE / "README.md"), "PAIR.md": file_data(HERE / "PAIR.md"),
              "TURNIP.md": file_data(HERE / "TURNIP.md"),
              "HTP.md": file_data(HERE / "HTP.md"),
              "SCHEDULING.md": file_data(HERE / "SCHEDULING.md"),
              "POLLING.md": file_data(HERE / "POLLING.md"),
              "HVX.md": file_data(HERE / "HVX.md"),
              "DETAIL.md": file_data(HERE / "DETAIL.md"),
              "PRESENTATION.md": file_data(HERE / "PRESENTATION.md"),
              "presentation.patch": review.pop("presentation.patch"),
              "QUEUE.md": file_data(HERE / "QUEUE.md"),
              "PATHOGENIC.md": file_data(HERE / "PATHOGENIC.md"),
              "turnip-build-match.json": (json.dumps(comparison, indent=2, sort_keys=True) + "\n").encode(),
              "build.json": meta, "profiles.json": (json.dumps(PROFILES, indent=2) + "\n").encode()}
    # The same measurement notes ship in both archives. Keep their local
    # evidence links usable even when the arm64 archive is opened alone.
    shared.update({name: data for name, data in review.items() if name.startswith("evidence/")})
    shared["droiddeck/gpu/zerofg.json"] = engine
    for name in ("README.md", "TESTING.md", "phone/README.md", "lab/README.md", "gpu/README.md", "gpu/DIRECT.md"):
        shared["droiddeck/" + name] = file_data(HERE / "droiddeck" / name)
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
