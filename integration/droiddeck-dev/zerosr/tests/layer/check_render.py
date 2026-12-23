"""Compare real Vulkan submissions, pixels and the v1 phase ledger offline."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile

LAYER = "VK_LAYER_THOR_jitter_trial"
VALIDATION = "VK_LAYER_KHRONOS_validation"
WIDTH, HEIGHT, FRAMES = 480, 270, 5
FRAME_BYTES = WIDTH * HEIGHT * 4
PATTERNS = {
    "rgss4": (1, [(-2, -6), (6, -2), (-6, 2), (2, 6)]),
    "grid2x2": (5, [(-4, -4), (4, -4), (-4, 4), (4, 4)]),
}
MODES = {"plain": 0, "viewport": 1, "spirv": 2}
# Each layout in this group must produce identical bytes for its own mode.
LAYOUTS = [
    (),
    ("--secondary",),
    ("--reuse-vp",),
    ("--static-vp", "--secondary"),
    ("--dynamic", "--reuse-vp"),
    ("--dynamic", "--viewport-count", "--submit2", "--secondary"),
    ("--viewport-count", "--submit2", "--secondary"),
    ("--viewport-count", "--submit2", "--reuse-vp"),
]
# The application declares VkPhysicalDeviceVulkan12Features with
# bufferDeviceAddress off, after a run of extension feature structures, as
# DXVK does. spirv mode must still activate, through the layer's private copy.
DXVK_LAYOUTS = [
    ("--dxvk-features",),
    ("--dxvk-features", "--dynamic", "--viewport-count", "--submit2", "--secondary"),
]


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def verify_ledger(data, mode, pattern, flipped, active, size=(WIDTH, HEIGHT)):
    check(len(data) == 384, f"unexpected ledger size {len(data)}")
    seq, magic, version, flags, lane, pat, w, h, _, _, pid, hint, frame = struct.unpack_from("<12IQ", data)
    check(seq and not seq % 2 and seq == struct.unpack_from("<I", data, 376)[0], "torn ledger")
    check(magic == 0x544A4954 and version == 1 and pid and not hint, "invalid header")
    check(frame == FRAMES - 1 and lane == MODES[mode] and pat == PATTERNS[pattern][0], "wrong mode or phase")
    check(bool(flags & 1) == active[-1] and flags & 4, f"bad phase flags {flags}")
    if active[-1]:
        check(bool(flags & 2) == flipped and (w, h) == size, "wrong flip or extent")
    last = 0
    for i, shifted in enumerate(active):
        index, stamp, phase, period, x, y, passes, draws = struct.unpack_from("<QQIIiiII", data, 56 + 40 * i)
        check(index == i and stamp > last and phase == i % 4 and period == 4, f"incorrect slot {i}")
        last = stamp
        offset = PATTERNS[pattern][1][phase] if shifted else (0, 0)
        counts = (2, 9 if mode == "spirv" else 8) if shifted else (0, 0)
        check((x, y) == offset and (passes, draws) == counts,
              f"slot {i} reported {(x, y, passes, draws)}, expected {offset + counts}")


def render(args, folder, mode, scene, layout, flipped, pinned, pattern):
    env = {k: v for k, v in os.environ.items() if not k.startswith("JITTER_TRIAL_")}
    enabled = [LAYER] if mode != "plain" else []
    output = folder / "frames.rgba"
    state = folder / "state.bin"
    if args.validation:
        enabled.append(VALIDATION)
        env["VK_LOADER_DEBUG"] = "layer"
        env["VK_LAYER_ENABLES"] = "VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT"
    env["VK_LOADER_LAYERS_DISABLE"] = "~implicit~"
    env["VK_INSTANCE_LAYERS"] = os.pathsep.join(enabled)
    key = "VK_LAYER_PATH" if env.get("VK_LAYER_PATH") else "VK_ADD_LAYER_PATH"
    env[key] = os.pathsep.join(filter(None, [str(args.layers.resolve()), env.get(key)]))
    env.update(JITTER_TRIAL_SHM=str(state), JITTER_TRIAL_STEP_ON="submit", JITTER_TRIAL_LOG_EVERY="0",
               JITTER_TRIAL_MODE=mode, JITTER_TRIAL_PATTERN=pattern)
    if pinned:
        env["JITTER_TRIAL_FLIP_Y"] = "1" if flipped else "0"
    cmd = [str(args.harness.resolve()), "--gpu", str(args.gpu), "--scene", scene,
           "--width", str(WIDTH), "--height", str(HEIGHT), "--frames", str(FRAMES),
           "--out", str(output), *layout]
    if flipped:
        cmd.append("--flip-y")
    result = subprocess.run(cmd, env=env, cwd=folder, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace", timeout=60)
    log = result.stdout
    check(result.returncode == 0 and f"harness DONE: {FRAMES} frames written, border_black_pixels=0" in log, log)
    check(not any(code in log for code in ("VUID-", "SYNC-HAZARD", "UNASSIGNED-", "Validation Error")), log)
    if args.validation:
        check(f'Inserted device layer "{VALIDATION}"' in log, "validation layer missing\n" + log)
    pixels = output.read_bytes()
    check(len(pixels) == FRAMES * FRAME_BYTES, "truncated readback")
    active = [scene != "menu2d" and (mode == "viewport" or i > 0 or pinned) for i in range(FRAMES)]
    if mode != "plain":
        check(f"ACTIVE mode={mode}" in log and state.exists(), "jitter layer missing or inactive\n" + log)
        if "--dxvk-features" in layout:
            check("harness dxvk-features:" in log, "harness did not declare DXVK-style features\n" + log)
            if mode == "spirv":
                check("bda-feature=private-copy" in log, "spirv mode did not use the private feature copy\n" + log)
        verify_ledger(state.read_bytes(), mode, pattern, flipped, active)
    else:
        check("jitter-trial[" not in log, "plain reference loaded the injection layer")
    return [pixels[i:i + FRAME_BYTES] for i in range(0, len(pixels), FRAME_BYTES)], active


def compare(args, folder, scene, layouts, flipped=True, pinned=False, pattern="rgss4"):
    reference = {}
    for layout in layouts:
        print(f"{scene} {pattern} flip={int(flipped)} pinned={int(pinned)} {' '.join(layout)}", flush=True)
        for mode in MODES:
            try:
                # Each launch must create its own ledger and readback.
                with tempfile.TemporaryDirectory(dir=folder) as tmp:
                    pixels, active = render(args, Path(tmp), mode, scene, layout, flipped, pinned, pattern)
                check(reference.setdefault(mode, pixels) == pixels, f"pixel mismatch across layouts ({mode})")
                if mode != "plain":
                    changed = [a != b for a, b in zip(reference["plain"], pixels)]
                    check(changed == active, f"rendered {changed}, expected {active}")
            except Exception as error:
                raise RuntimeError(f"{mode} {scene} {layout} failed") from error
    return len(layouts) * len(MODES)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--harness", required=True, type=Path)
    parser.add_argument("--layers", required=True, type=Path)
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--gpu", type=int, default=0)
    parser.add_argument("--validation", action="store_true", help="require Khronos validation and sync checks")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=args.scratch.resolve()) as tmp:
        folder = Path(tmp)
        runs = compare(args, folder, "still", LAYOUTS)
        runs += compare(args, folder, "menu2d", [LAYOUTS[-1]])
        runs += compare(args, folder, "pan_slow", [LAYOUTS[1]], flipped=False, pinned=True)
        runs += compare(args, folder, "turn_fast", [LAYOUTS[-2]], pattern="grid2x2")
        runs += compare(args, folder, "still", DXVK_LAYOUTS)
    print(f"PASS GPU {args.gpu}, {runs} Vulkan runs, {runs * FRAMES} readbacks, validation={args.validation}")


if __name__ == "__main__":
    main()
