"""Export DroidDeck's RC7-compatible ZeroFG with the reviewed GPU fixes."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tarfile
import tempfile


HERE = Path(__file__).resolve().parent
PATCH = HERE / "zerofg-1e4b887c-clean-sync.patch"
SOURCE = "src/df/df_context.cc"
RC7 = "src/rc7/rc7_context.cc"
CUT = "shaders/prebuilt/rc3/df_cut.h"


def check(path, expected):
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError(f"Unexpected ZeroFG input {path}")


def verify_tree(root: Path, pin: dict, *, patched: bool):
    """Check both shader sets and the exact sources at either side of the patch."""
    expected = {**pin["inputs"], **pin["baseSources"], **pin["baseShaders"]}
    expected[SOURCE] = pin["denseFlow" if patched else "unpatched"]
    expected[RC7] = pin["rc7" if patched else "rc7Unpatched"]
    if patched:
        expected["CMakeLists.txt"] = pin["cmake"]
        expected[CUT] = pin["sceneCut"]
        # Every local override must also have a separately pinned original.
        originals = pin["inputs"] | pin["baseSources"] | pin["baseShaders"]
        if not pin["patchedFiles"].keys() <= originals.keys() - {CUT, "CMakeLists.txt"}:
            raise ValueError("Unexpected ZeroFG patch input")
        expected.update(pin["patchedFiles"])
    for name, digest in expected.items():
        check(root / name, digest)


def export(repo: Path, target: Path) -> dict:
    """Write a fresh source directory and return its native build receipt fields."""
    if target.exists() or target.is_symlink():
        raise FileExistsError(f"Use a fresh ZeroFG directory: {target}")
    pin = json.loads((HERE / "zerofg.json").read_text(encoding="utf-8"))
    check(PATCH, pin["zeroFgPatch"])
    # Do not consult the working tree or fetch missing objects from a partial clone.
    git = ["git", "--no-lazy-fetch", "--no-replace-objects", "-c", "core.autocrlf=false", "-C", repo]
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as folder:
        root = Path(folder) / "zfg"
        archive = Path(folder) / "inputs.tar"
        # Keep the RC7 ABI and engine. Import the reviewed DenseFlow, HUD,
        # Vulkan helpers, shaders and build recipes from the newer tree.
        for revision, paths in ((pin["revision"], ["."]),
                                (pin["directRgba8"], [*pin["inputs"], SOURCE])):
            try:
                subprocess.run([*git, "archive", "--format=tar", "-o", archive, revision, "--", *paths],
                               check=True)
            except subprocess.CalledProcessError as exc:
                raise ValueError(f"Cannot export local ZeroFG commit {revision}. "
                                 "Supply both commits in zerofg.json. The build does not fetch them.") from exc
            with tarfile.open(archive) as tar:
                tar.extractall(root, filter="data")
        verify_tree(root, pin, patched=False)
        # Prevent an enclosing workspace checkout from rebasing the patch paths.
        subprocess.run(["git", "-c", "core.autocrlf=false", "-c", "core.eol=lf", "-C", root,
                        "--git-dir=.git", "--work-tree=.", "apply", "--no-index", PATCH], check=True)
        verify_tree(root, pin, patched=True)
        root.rename(target)
    return {"zerofg": pin["revision"], "directRgba8": pin["directRgba8"],
            "denseFlow": pin["denseFlow"], "zeroFgPatch": pin["zeroFgPatch"]}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("target", type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(export(args.repo, args.target)))
    except (OSError, ValueError, subprocess.CalledProcessError, tarfile.TarError) as error:
        parser.error(str(error))
