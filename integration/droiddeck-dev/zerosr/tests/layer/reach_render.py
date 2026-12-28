"""Measure how far the picture moves under the wide pass rules, on a real GPU.

The harness renders one still scene without the layer and with it. A least
squares fit of the difference over the picture's gradients gives the shift in
pixels of the output, which must be the ledger's. The scene is drawn four times
as large and scaled down, so the picture has clean edges, and the layer has to
find a scene that does not have the size of the output.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import struct
import subprocess
import tempfile

import numpy as np

LAYER = "VK_LAYER_THOR_jitter_trial"
W, H, FRAMES = 480, 270, 6
RGSS4 = [(-2, -6), (6, -2), (-6, 2), (2, 6)]
WIDE, ORTHO = 1 << 4, 1 << 6
CASES = [
    # name, scene, harness options, reach, scene moves, wide, ortho
    ("8-bit scene", "still", ["--ldr"], "wide", True, True, False),
    ("8-bit scene, dynamic rendering", "still", ["--ldr", "--dynamic", "--viewport-count", "--submit2", "--secondary"], "wide", True, True, False),
    ("16-bit scene", "still", [], "wide", True, True, False),
    ("8-bit scene, classic rules", "still", ["--ldr"], "classic", False, False, False),
    ("orthographic camera", "ortho3d", [], "wide", False, True, False),
    ("orthographic camera, asked", "ortho3d", [], "ortho", True, True, True),
    ("a page", "menu2d", ["--ldr"], "wide", False, None, None),
]


def render(args, folder, scene, options, reach, flip, frames=FRAMES):
    folder.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith("JITTER_TRIAL_")}
    env["VK_LOADER_LAYERS_DISABLE"] = "~implicit~"
    key = "VK_LAYER_PATH" if env.get("VK_LAYER_PATH") else "VK_ADD_LAYER_PATH"  # the loader ignores the second if the first is set
    env[key] = os.pathsep.join(filter(None, [str(args.layers.resolve()), env.get(key)]))
    if reach:
        env.update(VK_INSTANCE_LAYERS=LAYER, JITTER_TRIAL_SHM=str(folder / "state.bin"), JITTER_TRIAL_STEP_ON="submit",
                   JITTER_TRIAL_LOG_EVERY="0", JITTER_TRIAL_MODE="spirv", JITTER_TRIAL_PATTERN="rgss4",
                   JITTER_TRIAL_RES=f"{W}x{H}", JITTER_TRIAL_REACH=reach)
    run = subprocess.run([str(args.harness.resolve()), "--gpu", str(args.gpu), "--scene", scene, "--width", str(W),
                          "--height", str(H), "--ssaa", "4", "--frames", str(frames), "--out", str(folder / "f.rgba"),
                          *options, *(["--flip-y"] if flip else [])],
                         env=env, cwd=folder, capture_output=True, text=True, timeout=60)
    if run.returncode or "harness DONE" not in run.stdout:
        raise RuntimeError(run.stdout + run.stderr)
    data = np.fromfile(folder / "f.rgba", np.uint8).reshape(frames, H, W, 4)[..., :3].astype(float).mean(-1)
    return data, (folder / "state.bin").read_bytes() if reach else b""


def soft(a):
    """A Gaussian of 1.5 pixels: a difference over two pixels then is a derivative."""
    k = np.exp(-np.arange(-6, 7) ** 2 / 4.5)
    k /= k.sum()
    for axis in (0, 1):
        a = np.apply_along_axis(np.convolve, axis, a, k, "same")
    return a


def shift(still, moved, box):
    part = np.s_[box[0]:box[1], box[2]:box[3]]
    a, b = soft(still), soft(moved)
    gy, gx = np.gradient((a + b) / 2)  # the gradient half way: no curvature term
    fit = np.linalg.lstsq(np.stack([-gx[part].ravel(), -gy[part].ravel()], 1), (b - a)[part].ravel(), rcond=None)[0]
    return fit, np.abs(moved - still)[part].max()


def check(args, folder, case, flip):
    name, scene, options, reach, moves, wide, ortho = case
    still, _ = render(args, folder / "plain", scene, options, None, flip, 1)
    pictures, ledger = render(args, folder / "layer", scene, options, reach, flip)
    flags, width, height = struct.unpack_from("<I", ledger, 12)[0], *struct.unpack_from("<II", ledger, 24)
    phases = [i % 4 for i in range(2, FRAMES)]
    # The world: the left half of the picture. The page over it: the lower right corner.
    found = np.array([shift(still[0], pictures[i], (8, H - 8, 8, W // 2 - 10))[0] for i in range(2, FRAMES)])
    page = max(shift(still[0], pictures[i], (int(H * .73), int(H * .88), int(W * .54), int(W * .93)))[1]
               for i in range(2, FRAMES))
    label = np.array([RGSS4[p] for p in phases]) / 16 * moves
    # The reference rounds its edges to quarter pixels in its own way: one
    # offset common to the four phases, whose labels add up to nothing.
    common = found.mean(0)
    error = np.abs(found - common - label).max()
    ok = error < .02 and np.abs(common).max() < .125 and page == 0
    lines = [f"largest error {error:.3f} px, common offset {common[0]:+.3f} {common[1]:+.3f}, page changed by {page:.0f}"]
    if wide is not None:
        ok &= bool(flags & WIDE) == wide and bool(flags & ORTHO) == ortho
        ok &= not wide or (width, height) == (W, H)
    return ok, f"{'ok  ' if ok else 'FAIL'} {name}, flip={int(flip)}, flags={flags:#x} {width}x{height}: " + ", ".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--harness", required=True, type=Path)
    parser.add_argument("--layers", required=True, type=Path)
    parser.add_argument("--gpu", type=int, default=0)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(6) as pool:
        jobs = [pool.submit(check, args, Path(tmp) / f"{i}{int(f)}", c, f) for i, c in enumerate(CASES) for f in (0, 1)
                if not (Path(tmp) / f"{i}{f}").mkdir()]
        results = [j.result() for j in jobs]
    print("\n".join(text for _, text in results))
    raise SystemExit(0 if all(ok for ok, _ in results) else 1)


if __name__ == "__main__":
    main()
