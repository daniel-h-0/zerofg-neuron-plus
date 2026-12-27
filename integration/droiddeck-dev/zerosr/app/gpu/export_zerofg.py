"""Export DroidDeck's RC7-compatible ZeroFG with the reviewed GPU fixes."""
import argparse
import hashlib
import json
import re
import struct
from pathlib import Path
import subprocess
import tarfile
import tempfile


HERE = Path(__file__).resolve().parent
PATCH = HERE / "zerofg-1e4b887c-clean-sync.patch"
DISPATCH_PIN = HERE / "dispatch.json"
DISPATCH_PATCH = HERE / "zerofg-dispatch.patch"
DISPATCH_SHA256 = "2d8fedea8f9d7afd028eb52c3048f0e6141e345eb4b9f6c560a079883d92f66c"
REPAIR_PIN = HERE / "layer-repair.json"
REPAIR_PATCH = HERE / "zerofg-layer-repair.patch"
REPAIR_SHA256 = "9d206bd1f612eaad78c9dded4a3ca0477d9c092ec71dfcf04e47cfb20421df4c"
SOURCE = "src/df/df_context.cc"
RC7 = "src/rc7/rc7_context.cc"
CUT = "shaders/prebuilt/rc3/df_cut.h"


def check(path, expected):
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise ValueError(f"Unexpected ZeroFG input {path}")


def tree_digest(root: Path) -> str:
    """Fingerprint a clean export, including the names of all added and untracked files."""
    tree = hashlib.sha256()
    for path in sorted(root.rglob("*"), key=lambda p: p.relative_to(root).as_posix()):
        if path.is_symlink():
            raise ValueError(f"Unexpected ZeroFG symlink {path}")
        if path.is_file():
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            tree.update(f"{digest}  {path.relative_to(root).as_posix()}\n".encode())
    return tree.hexdigest()


def layer_recipe() -> dict:
    """The optional overlay belongs to one exact fast export. Never rebase it silently."""
    check(REPAIR_PIN, REPAIR_SHA256)
    recipe = json.loads(REPAIR_PIN.read_text(encoding="utf-8"))
    check(HERE / "zerofg.json", recipe["base"])
    check(REPAIR_PATCH, recipe["patch"])
    return recipe


def dispatch_recipe() -> dict:
    """Pin the two-context export separately from the historical ordinary and layer trees."""
    check(DISPATCH_PIN, DISPATCH_SHA256)
    recipe = json.loads(DISPATCH_PIN.read_bytes())
    check(HERE / "zerofg.json", recipe["base"])
    check(DISPATCH_PATCH, recipe["patch"])
    return recipe


def verify_dispatch_abi(binary, nm):
    """Reject private data or helper names in the dynamic table, including C++ names."""
    output = subprocess.check_output([nm, "-D", "--defined-only", binary], text=True)
    symbols = [line.split()[-1] for line in output.splitlines() if line.strip()]
    private = ("joined_df_", "CreateJoinedDfContext", "CreateJoinedDenseFlowSource",
               "SelectDfContext", "UseJoinedDispatch", "MeasuredDispatchDriver")
    if not symbols or any(key in symbol for symbol in symbols for key in private):
        raise ValueError(f"Unexpected ZeroFG dispatch exports in {binary}")


def verify_dispatch(root: Path, receipt: dict, linked=(), nm=None):
    """Verify the selected tree and require both copies of each changed stage after linking."""
    if receipt.get("gpuDispatch") != DISPATCH_SHA256:
        raise ValueError("Unexpected ZeroFG dispatch receipt")
    pin = json.loads((HERE / "zerofg.json").read_bytes())
    verify_tree(root, pin, patched=True, gpu_dispatch=True)
    candidate = root / "src/df/dispatch"
    modules = set()
    for header in candidate.glob("df_*.h"):
        for path in (header, root / "shaders/prebuilt/rc3" / header.name):
            words = re.findall(rb"\b0x([0-9a-fA-F]{8})u\b", path.read_bytes())
            if len(words) < 5 or int(words[0], 16) != 0x07230203:
                raise ValueError(f"Missing SPIR-V module in {path}")
            modules.add(struct.pack(f"<{len(words)}I", *(int(v, 16) for v in words)))
    if len(modules) != 12:
        raise ValueError("Expected six ordinary and six optimized modules")
    for binary in linked:
        data = binary.read_bytes()
        if nm and not data.startswith(b"!<arch>\\n"):
            verify_dispatch_abi(binary, nm)
        if any(data.count(module) != 1 for module in modules):
            raise ValueError(f"Missing or duplicated ZeroFG dispatch module in {binary}")


def verify_tree(root: Path, pin: dict, *, patched: bool, layer_repair: bool = False, gpu_dispatch: bool = False):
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
    if gpu_dispatch:
        recipe = dispatch_recipe()
        if not patched or layer_repair or tree_digest(root) != recipe["after"]:
            raise ValueError("Unexpected ZeroFG dispatch tree")
        expected.update(recipe["files"])
    if layer_repair:
        recipe = layer_recipe()
        if not patched or tree_digest(root) != recipe["after"]:
            raise ValueError("Unexpected ZeroFG layer repair tree")
        expected.update(recipe["files"])
    for name, digest in expected.items():
        check(root / name, digest)


def export(repo: Path, target: Path, *, layer_repair: bool = False, gpu_dispatch: bool = False) -> dict:
    """Write a fresh source directory and return its native build receipt fields."""
    if layer_repair and gpu_dispatch:
        raise ValueError("Select a single ZeroFG overlay")
    if target.exists() or target.is_symlink():
        raise FileExistsError(f"Use a fresh ZeroFG directory: {target}")
    pin = json.loads((HERE / "zerofg.json").read_text(encoding="utf-8"))
    check(PATCH, pin["zeroFgPatch"])
    receipt = {"zerofg": pin["revision"], "directRgba8": pin["directRgba8"],
               "denseFlow": pin["denseFlow"], "zeroFgPatch": pin["zeroFgPatch"]}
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
        apply = ["git", "-c", "core.autocrlf=false", "-c", "core.eol=lf", "-C", root,
                 "--git-dir=.git", "--work-tree=.", "apply", "--no-index"]
        subprocess.run([*apply, PATCH], check=True)
        verify_tree(root, pin, patched=True)
        if gpu_dispatch:
            recipe = dispatch_recipe()
            if tree_digest(root) != recipe["before"]:
                raise ValueError("Unexpected ZeroFG base for dispatch")
            subprocess.run([*apply, DISPATCH_PATCH], check=True)
            receipt["gpuDispatch"] = DISPATCH_SHA256
            verify_dispatch(root, receipt)
        if layer_repair:
            recipe = layer_recipe()
            if tree_digest(root) != recipe["before"]:
                raise ValueError("Unexpected ZeroFG base for layer repair")
            subprocess.run([*apply, REPAIR_PATCH], check=True)
            verify_tree(root, pin, patched=True, layer_repair=True)
            receipt.update(denseFlow=recipe["files"][SOURCE], layerRepair=recipe["patch"],
                           zeroFgTree=recipe["after"])
        root.rename(target)
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--gpu-dispatch", action="store_true",
                        help="build both ordinary and qualified ReallyZero Auto engines")
    choice.add_argument("--verify-dispatch", action="store_true",
                        help="verify an existing build receipt and exported source tree")
    parser.add_argument("--nm", type=Path, help="also check dynamic exports with the target llvm-nm")
    parser.add_argument("--linked", action="append", type=Path, default=[],
                        help="require all twelve dispatch modules in this binary")
    choice.add_argument("--layer-repair", action="store_true",
                        help="opt in to experimental two-motion visibility repair with extra GPU cost")
    parser.add_argument("repo", type=Path)
    parser.add_argument("target", type=Path)
    args = parser.parse_args()
    try:
        if args.nm and not args.linked:
            parser.error("--nm requires --linked")
        if args.verify_dispatch:
            verify_dispatch(args.target, json.loads(args.repo.read_text(encoding="utf-8-sig")), args.linked, args.nm)
        elif args.linked:
            parser.error("--linked requires --verify-dispatch")
        else:
            print(json.dumps(export(args.repo, args.target, layer_repair=args.layer_repair,
                                    gpu_dispatch=args.gpu_dispatch)))
    except (OSError, ValueError, subprocess.CalledProcessError, tarfile.TarError) as error:
        parser.error(str(error))
