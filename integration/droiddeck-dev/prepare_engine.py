"""Stage a standalone development engine without patching the checkout."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FOREGROUND_WORKER = "bench/resident/worker.cpp"
FOREGROUND_COMPASS = "bench/resident/adaptive/compass.h"


def verify_effective(root, manifest, variant, *, foreground=False):
    """Check effective sources. Motion has its own worker and shares the prepared headers."""
    if variant not in {"standalone", "prepared", "motion"}:
        raise ValueError("invalid worker variant")
    expected = dict(manifest["effective_engine_files"])
    if foreground:
        changes = manifest["foreground_trial"]
        affected = {"project.h", "pipeline.h", "foreground.h", "sheets.h", "check_foreground.cpp",
                    "check_lattice.cpp", "check_lattice.h", "check_evidence.cpp",
                    "stagger.h", "check_mesh.cpp", "check_packed.cpp", "bands.h",
                    "check_stencil.cpp", "bank.h", "view.h", "midpoint.h", "check_bands.cpp"}
        expected_paths = {FOREGROUND_WORKER, FOREGROUND_COMPASS}
        expected_paths.update("bench/resident/adaptive/" + name for name in affected)
        if set(changes) != expected_paths:
            raise ValueError("incomplete foreground trial inventory")
        worker = changes[FOREGROUND_WORKER]
        if not isinstance(worker, dict) or set(worker) != {"standalone", "prepared", "motion"}:
            raise ValueError("incomplete foreground worker pins")
        expected.update(changes)
    required = {"project.h", "foreground.h", "pipeline.h", "schedule.h", "remaining.h", "modes.h"}
    if not {"bench/resident/adaptive/" + name for name in required} <= expected.keys():
        raise ValueError("incomplete effective worker inventory")
    for name, variants in expected.items():
        path = Path(name)
        worker = foreground and name == FOREGROUND_WORKER
        if not worker and (not path.is_relative_to("bench/resident/adaptive") or ".." in path.parts):
            raise ValueError(f"invalid effective source: {name}")
        key = "prepared" if variant == "motion" and not worker else variant
        actual = root / path
        if (actual.is_symlink() or not actual.is_file() or
                hashlib.sha256(actual.read_bytes()).hexdigest() != variants[key]):
            raise ValueError(f"{variant} effective worker mismatch: {name}")


def prepare(output, *, motion=False, foreground=False, standalone=False):
    if motion and standalone:
        raise ValueError("motion replay requires the prepared engine")
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"choose a new directory: {output}")
    manifest = json.loads((HERE / "EXPORT.json").read_text())
    if foreground and "foreground-trial.patch" not in manifest["files"]:
        raise ValueError("missing foreground trial patch digest")
    base = manifest["private_repo_main"]
    overlays = list(manifest["engine_new_files"])
    if motion:
        overlays.extend(manifest["motion_new_files"])
    for name in overlays:
        path = Path(name)
        if not path.is_relative_to("bench") or ".." in path.parts or f"zerofg/{name}" not in manifest["files"]:
            raise ValueError(f"unverified overlay: {name}")
    for name, digest in manifest["files"].items():
        if hashlib.sha256((HERE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(f"export mismatch: {name}")

    # The patches also apply to the standalone engine, but that produces
    # different workers. Start from the export's exact historical base. Its
    # integration/droiddeck has the first patch and the owners' stack fix.
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        stage = Path(temp)
        archive = stage / "base.tar"
        files = ["bench", "rpc", "third_party", "check.sh"]
        if not standalone:
            files.append("integration/droiddeck")
        base_rev = manifest.get("standalone_trial_base", "HEAD") if standalone else base
        subprocess.run(["git", "archive", "-o", str(archive.resolve()), base_rev, *files],
                       cwd=HERE.parents[1], check=True)
        subprocess.run(["tar", "-xf", archive.name], cwd=stage, check=True)
        archive.unlink()
        # git apply can silently skip all paths inside a checkout, even with
        # --no-index. Keep its path resolution rooted in the staged archive.
        env = dict(os.environ, GIT_CEILING_DIRECTORIES=str(stage.resolve().parent))
        patches = () if standalone else (stage / "integration/droiddeck/neuron.patch", HERE / "engine-since-zero-02.patch")
        for patch in patches:
            subprocess.run(["git", "apply", "--no-index", str(patch.resolve())],
                           cwd=stage, env=env, check=True)
        if motion:
            shutil.copy(stage / "bench/resident/worker.cpp", stage / "worker-baseline.cpp")
            subprocess.run(["git", "apply", "--no-index", str(HERE / "motion.patch")],
                           cwd=stage, env=env, check=True)
        for name in ([] if standalone else overlays):
            target = stage / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(HERE / "zerofg" / name, target)
        variant = "standalone" if standalone else ("motion" if motion else "prepared")
        verify_effective(stage, manifest, variant)
        if foreground:
            subprocess.run(["git", "apply", "--no-index", str(HERE / "foreground-trial.patch")],
                           cwd=stage, env=env, check=True)
            verify_effective(stage, manifest, variant, foreground=True)
            check = stage / "check.sh"
            marker = '    run "$height" adaptive/check_lattice'
            text = check.read_text()
            if text.count(marker) != 1:
                raise ValueError("missing trial check anchor")
            tests = "".join(f'\n    run "$height" adaptive/check_{name}' for name in ("evidence", "stencil"))
            check.write_text(text.replace(marker, marker + tests))
        if not standalone:
            tool = stage / "integration/droiddeck-dev/build_workers.sh"
            tool.parent.mkdir()
            shutil.copy(HERE / tool.name, tool)
            # The owners bind FastRPC themselves, as the standalone ones do.
            shutil.copy(HERE.parents[1] / "bench/resident/present/link/cdsprpc_dl.c", tool.parent)
            subprocess.run(["bash", str(tool.resolve()), "--check"], cwd=stage, check=True)
        stage.rename(output)
    print(f"Prepared {output} from {'HEAD' if standalone else base}, foreground trial {foreground}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--foreground-trial", action="store_true",
                        help="use the opt-in donor, camera and foreground tests and worker")
    parser.add_argument("--standalone", action="store_true",
                        help="stage the checkout's standalone dispatch instead of the Android engine")
    args = parser.parse_args()
    prepare(args.output, foreground=args.foreground_trial, standalone=args.standalone)
