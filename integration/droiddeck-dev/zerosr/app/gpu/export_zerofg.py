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
CONTINUED_PIN = HERE / "continued-turns.json"
CONTINUED_PATCH = HERE / "zerofg-continued-turns.patch"
CONTINUED_SHA256 = "1c55e58edf100c34895c5e3f35f33e8927d4166c2fbe1e0de02fc6195645b2cc"
CAMERA_PIN = HERE / "camera-turn.json"
CAMERA_PATCH = HERE / "zerofg-camera-turn.patch"
CAMERA_SHA256 = "842b691f26318c0d40941b338f4463ddf05018aadd0b42a0078245f637a8eaca"
# Linked binaries need not retain symbol names. Search the measured
# module lengths at each SPIR-V header, then compare the full SHA-256.
CAMERA_SIZES = (2356, 12140, 15172, 17052, 2680, 11956, 17584, 23320, 55272, 55468)
DISPATCH_SHA256 = "11759a917c2a5dafb13cecc31918a183a83a59b444a55f7807c78718b49cd1b8"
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


def camera_recipe(continued=False) -> dict:
    """Pin each optional camera extension to the exact qualified dispatch tree."""
    path, stamp, patch = ((CONTINUED_PIN, CONTINUED_SHA256, CONTINUED_PATCH) if continued else
                          (CAMERA_PIN, CAMERA_SHA256, CAMERA_PATCH))
    check(path, stamp)
    recipe = json.loads(path.read_bytes())
    check(patch, recipe["patch"])
    if recipe["dispatch"] != DISPATCH_SHA256 or recipe["before"] != dispatch_recipe()["after"]:
        raise ValueError("Unexpected ZeroFG camera base")
    return recipe


def camera_signatures(data):
    magic = struct.pack("<I", 0x07230203)
    offset = data.find(magic)
    while offset >= 0:
        for size in CAMERA_SIZES:
            if offset + size <= len(data):
                yield hashlib.sha256(data[offset:offset + size]).hexdigest()
        offset = data.find(magic, offset + 1)


def has_camera_fit(data):
    """Compatibility check for single-shader tests. Full builds use camera_selection."""
    fits = {camera_recipe(c)["modules"]["df_arc_fit"] for c in (False, True)}
    return any(sig in fits for sig in camera_signatures(data))


def camera_selection(data):
    """Require one complete optional shader set or no extra stages, even after stripping."""
    recipes = {CAMERA_SHA256: set(camera_recipe()["modules"].values()),
               CONTINUED_SHA256: set(camera_recipe(True)["modules"].values())}
    known = recipes[CAMERA_SHA256] | recipes[CONTINUED_SHA256]
    seen = [sig for sig in camera_signatures(data) if sig in known]
    if not seen:
        return None
    for stamp, wanted in recipes.items():
        if set(seen) == wanted and len(seen) == len(wanted):
            return stamp
    raise ValueError("Incomplete, duplicated or mixed ZeroFG camera selection")


def verify_dispatch_abi(binary, nm):
    """Reject private data or helper names in the dynamic table, including C++ names."""
    output = subprocess.check_output([nm, "-D", "--defined-only", binary], text=True)
    symbols = [line.split()[-1] for line in output.splitlines() if line.strip()]
    private = ("joined_df_", "zerofg_df_arc_", "zerofg_df_fold_", "CreateJoinedDfContext", "CreateJoinedDenseFlowSource",
               "SelectDfContext", "UseJoinedDispatch", "MeasuredDispatchDriver")
    if not symbols or any(key in symbol for symbol in symbols for key in private):
        raise ValueError(f"Unexpected ZeroFG dispatch exports in {binary}")


def module_bytes(path):
    words = re.findall(rb"\b0x([0-9a-fA-F]{8})u\b", path.read_bytes())
    if len(words) < 5 or int(words[0], 16) != 0x07230203:
        raise ValueError(f"Missing SPIR-V module in {path}")
    return struct.pack(f"<{len(words)}I", *(int(v, 16) for v in words))


def verify_dispatch(root: Path, receipt: dict, linked=(), nm=None):
    """Verify the selected tree and require both copies of each changed stage after linking."""
    choice = receipt.get("gpuDispatch")
    camera, continued = choice == CAMERA_SHA256, choice == CONTINUED_SHA256
    if not (camera or continued or choice == DISPATCH_SHA256) or "layerRepair" in receipt:
        raise ValueError("Unexpected ZeroFG dispatch receipt")
    pin = json.loads((HERE / "zerofg.json").read_bytes())
    verify_tree(root, pin, patched=True, gpu_dispatch=True, camera_turn=camera, continued_turns=continued)
    candidate = root / "src/df/dispatch"
    modules = set()
    for header in candidate.glob("df_*.h"):
        for path in (header, root / "shaders/prebuilt/rc3" / header.name):
            modules.add(module_bytes(path))
    if len(modules) != 14:
        raise ValueError("Expected 7 ordinary and 7 optimized modules")
    if camera or continued:
        for name, expected in camera_recipe(continued)["modules"].items():
            path = root / "shaders/prebuilt/rc3" / (name + ".h")
            module = module_bytes(path)
            if hashlib.sha256(module).hexdigest() != expected:
                raise ValueError("Unexpected ZeroFG camera module " + name)
            modules.add(module)
        if len(modules) != (21 if continued else 19):
            raise ValueError("Unexpected number of camera modules")
    for binary in linked:
        data = binary.read_bytes()
        if nm and not data.startswith(b"!<arch>\n"):
            verify_dispatch_abi(binary, nm)
        if camera_selection(data) != (choice if camera or continued else None):
            raise ValueError(f"Wrong ZeroFG camera selection in {binary}")
        if any(data.count(module) != 1 for module in modules):
            raise ValueError(f"Missing or duplicated ZeroFG dispatch module in {binary}")


def verify_tree(root: Path, pin: dict, *, patched: bool, layer_repair: bool = False,
                gpu_dispatch: bool = False, camera_turn: bool = False, continued_turns: bool = False):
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
    if camera_turn and continued_turns:
        raise ValueError("Select one camera trial")
    if (camera_turn or continued_turns) and not gpu_dispatch:
        raise ValueError("Camera turns require GPU dispatch")
    if gpu_dispatch:
        recipe = dispatch_recipe()
        expected.update(recipe["files"])
        if camera_turn or continued_turns:
            recipe = camera_recipe(continued_turns)
            expected.update(recipe["files"])
        if not patched or layer_repair or tree_digest(root) != recipe["after"]:
            raise ValueError("Unexpected ZeroFG dispatch tree")
    if layer_repair:
        recipe = layer_recipe()
        if not patched or tree_digest(root) != recipe["after"]:
            raise ValueError("Unexpected ZeroFG layer repair tree")
        expected.update(recipe["files"])
    for name, digest in expected.items():
        check(root / name, digest)


def export(repo: Path, target: Path, *, layer_repair: bool = False, gpu_dispatch: bool = False,
           camera_turn: bool = False, continued_turns: bool = False) -> dict:
    """Write a fresh source directory and return its native build receipt fields."""
    if sum((layer_repair, gpu_dispatch, camera_turn, continued_turns)) > 1:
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
        if gpu_dispatch or camera_turn or continued_turns:
            recipe = dispatch_recipe()
            if tree_digest(root) != recipe["before"]:
                raise ValueError("Unexpected ZeroFG base for dispatch")
            subprocess.run([*apply, DISPATCH_PATCH], check=True)
            receipt["gpuDispatch"] = DISPATCH_SHA256
            verify_dispatch(root, receipt)
            if camera_turn or continued_turns:
                camera_recipe(continued_turns)
                # Preserve the exact measured include, including its trailing empty line.
                extra = ["--whitespace=nowarn", CONTINUED_PATCH] if continued_turns else [CAMERA_PATCH]
                subprocess.run([*apply, *extra], check=True)
                receipt["gpuDispatch"] = CONTINUED_SHA256 if continued_turns else CAMERA_SHA256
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
    choice.add_argument("--gpu-camera-turn", action="store_true",
                        help="add experimental inferred-cut camera fitting to qualified GPU dispatch")
    choice.add_argument("--gpu-continued-turns", action="store_true",
                        help="build the separate experimental camera continuation and border shaders")
    choice.add_argument("--verify-dispatch", action="store_true",
                        help="verify an existing build receipt and exported source tree")
    parser.add_argument("--nm", type=Path, help="also check dynamic exports with the target llvm-nm")
    parser.add_argument("--linked", action="append", type=Path, default=[],
                        help="require the matching 14, 19 or 21 dispatch modules in this binary")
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
                                    gpu_dispatch=args.gpu_dispatch, camera_turn=args.gpu_camera_turn,
                                    continued_turns=args.gpu_continued_turns)))
    except (OSError, ValueError, subprocess.CalledProcessError, tarfile.TarError) as error:
        parser.error(str(error))
