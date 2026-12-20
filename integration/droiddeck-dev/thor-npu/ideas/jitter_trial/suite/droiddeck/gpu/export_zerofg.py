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


def check(path, expected):
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError(f"Unexpected ZeroFG input {path}")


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
        # Only the six direct-output files come from PR 6. Later upstream
        # trees no longer provide the RC7 symbols required by DroidDeck.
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
        for name, expected in {**pin["inputs"], **pin["baseShaders"]}.items():
            check(root / name, expected)
        check(root / SOURCE, pin["unpatched"])
        check(root / RC7, pin["rc7Unpatched"])
        # Prevent an enclosing workspace checkout from rebasing the patch paths.
        subprocess.run(["git", "-c", "core.autocrlf=false", "-c", "core.eol=lf", "-C", root,
                        "--git-dir=.git", "--work-tree=.", "apply", "--no-index", PATCH], check=True)
        check(root / SOURCE, pin["denseFlow"])
        check(root / RC7, pin["rc7"])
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
