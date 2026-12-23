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


def prepare(output, *, motion=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"choose a new directory: {output}")
    manifest = json.loads((HERE / "EXPORT.json").read_text())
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
    # different workers. Start from the export's exact historical base. In that
    # commit integration/droiddeck-zero-02 is still called integration/droiddeck.
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        stage = Path(temp)
        archive = stage / "base.tar"
        subprocess.run(["git", "archive", "-o", str(archive.resolve()), base,
                        "bench", "rpc", "third_party", "check.sh", "integration/droiddeck"],
                       cwd=HERE.parents[1], check=True)
        subprocess.run(["tar", "-xf", archive.name], cwd=stage, check=True)
        archive.unlink()
        # git apply can silently skip all paths inside a checkout, even with
        # --no-index. Keep its path resolution rooted in the staged archive.
        env = dict(os.environ, GIT_CEILING_DIRECTORIES=str(stage.resolve().parent))
        for patch in (stage / "integration/droiddeck/neuron.patch", HERE / "engine-since-zero-02.patch"):
            subprocess.run(["git", "apply", "--no-index", str(patch.resolve())],
                           cwd=stage, env=env, check=True)
        if motion:
            shutil.copy(stage / "bench/resident/worker.cpp", stage / "worker-baseline.cpp")
            subprocess.run(["git", "apply", "--no-index", str(HERE / "motion.patch")],
                           cwd=stage, env=env, check=True)
        for name in overlays:
            target = stage / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(HERE / "zerofg" / name, target)
        tool = stage / "integration/droiddeck-dev/build_workers.sh"
        tool.parent.mkdir()
        shutil.copy(HERE / tool.name, tool)
        subprocess.run(["bash", str(tool.resolve()), "--check"], cwd=stage, check=True)
        stage.rename(output)
    print(f"Prepared {output} from {base}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    prepare(parser.parse_args().output)
