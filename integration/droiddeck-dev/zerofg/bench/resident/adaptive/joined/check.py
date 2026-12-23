"""Joined replay invariants. Only needs NumPy and the host midpoint executable."""
import argparse
import math
from pathlib import Path
import subprocess

import numpy as np
from cycles import probe
from evaluate import GRID
from motion import compare
from replay import RGSS, H, W, analytic_regions, check, errors, grade, interpolate, ledger, positions
from summarize import midpoint_residual


def test_phase():
    check(ledger(7, 2, "late") == ledger(8, 2, "hybrid"), "phase offset")
    check(not any(x[4] for x in ledger(0, 8, "blind")), "blind rows must not claim applied draws")
    check(positions(-1) == [-v for v in positions(1)], "directions not mirrored")
    y, x = np.indices((135, 240))
    for code, pattern in ((1, RGSS), (5, GRID)):
        # Independent orthogonal edges, shifted in source pixels.
        frames = np.full((10, 135, 240, 4), 255, "u1")
        for initial in range(4):
            for i, frame in enumerate(frames):
                dx, dy = pattern[(i+initial)%4]
                luma = 128 + 56*np.sin(.43*(x-dx/16)) + 56*np.cos(.49*(y-dy/16))
                frame[..., :3] = np.rint(luma)[..., None]
            for shift in range(4):
                result = probe(frames, initial+shift, code)
                check(result["confirmed"] == ("conflict" if shift else "consistent"), "phase verdict")
                order = "".join(str((j-shift)%4) for j in range(4))
                check(all(g["order"] == order for g in result["groups"]), "wrong direction")
    blank = np.zeros((10, 135, 240, 4), "u1")
    check(probe(blank, 0, 1)["confirmed"] == "unknown", "flat should abstain")
    blank[-1] = 255
    check(probe(blank, 0, 1)["groups"][1]["reason"] == "moving", "moving should abstain")


def test_metrics():
    regions = analytic_regions(None)
    for label in ("solid", "translucent"):
        all_pixels, ink, halo = (regions[label+suffix][1] for suffix in ("", "_ink", "_halo"))
        check(ink.any() and halo.any() and not (ink & halo).any(), "overlapping HUD regions")
        check(np.array_equal(all_pixels, ink | halo), "binary digit scores dropped pixels")
    zero = np.zeros((32, 32, 3), "i2")
    row = errors(zero, zero+64, zero, zero, zero, zero)
    check(row["severe"] == row["new_severe"] == 1024 and row["fixed_severe"] == 0, "severity boundary")
    check(math.isclose(row["display_jump"], 64) and row["real_jump"] == 0, "generated spike lost")
    for extra in (0, 13, -13):
        row = errors(zero, zero+40+extra, zero+80, zero, zero, zero)
        residual = midpoint_residual(row["display_jump"], row["real_jump"])
        check(math.isclose(residual, abs(extra), abs_tol=1.e-5), "endpoint change misattributed")
    # Perfect motion can have a large color change and no error variation.
    frames = [zero+i*40 for i in range(5)]
    region = {"test": (np.s_[:, :], None)}
    item = grade(frames[::2], frames[1::2], frames, ["a", "b"], region)["test"]
    check(all(x["display_jump"] == x["mid_mae"] == 0 for x in item["pairs"]), "wrong midpoint")
    row = compare(zero+64, zero, zero)
    check(row["fixed"] == 1024 and row["worst_patch_delta"] == -64, "wrong sign")


def test_pipe(exe):
    for args, data in ((["71"], b""), (["70"], b"x"), (["69"], bytes(H*W*4+1))):
        bad = subprocess.run([exe, *args], input=data, stdout=subprocess.PIPE, timeout=30)
        check(bad.returncode == (2 if args[0] == "71" else 4) and not bad.stdout, "invalid stream")
    flat = np.zeros((3, H, W, 4), "u1")
    flat[..., 3] = 255
    flat[:, 100:130, 10:-10:4, :3] = (10, 190, 245)
    for mode in ("69", "70", "70-edge"):
        check(np.array_equal(interpolate(exe, mode, flat), flat[1:]), "identical endpoints changed")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("renderer", type=Path)
    args = p.parse_args()
    test_phase()
    test_metrics()
    test_pipe(args.renderer.resolve())
    print("Phase direction, abstention, reference ordering, severity, stream and duplicate checks passed.")
