"""Check a pulled mini.sh result directory. No device or driver access."""
import argparse
import re
import sys
from pathlib import Path

from check_render import FRAMES, check, verify_ledger


def black_stats(raw, width, height):
    # Unique positions in all five frames. The harness border diagnostic also
    # counts corner pixels twice and cannot see the interior of a damaged tile.
    rgb = 0xffffff if sys.byteorder == "little" else 0xffffff00
    rows = set()
    count = 0
    for i, color in enumerate(memoryview(raw).cast("I")):
        if not color & rgb:
            count += 1
            rows.add(i // width % height)
    return count, f"{min(rows)}..{max(rows)}" if rows else "-"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--lavapipe", action="store_true", help="check a host adapter rehearsal instead")
    args = parser.parse_args()
    folder = args.folder
    n = (folder / "normal-plain-explicit.rgba").stat().st_size
    size = next(((w, h) for w, h in [(480, 270), (960, 540), (1280, 720)] if FRAMES * w * h * 4 == n), None)
    check(size, f"unsupported or truncated readback of {n} bytes")
    print(f"{size[0]}x{size[1]} {FRAMES} frames, {n // 4} pixel positions per stream")
    driver = None
    static_reference = None
    failures = []
    for sign in ("normal", "flipped"):
        flipped = sign == "flipped"
        for mode in ("plain", "viewport", "spirv"):
            for layout in (["explicit"] if mode == "plain" else ["explicit", "reused"]):
                key = f"{sign}-{mode}-{layout}"
                log = (folder / f"{key}.log").read_text(errors="replace")
                match = re.search(r"^renderer driver=(\d+) .*", log, re.M)
                check(match and int(match[1]) == (13 if args.lavapipe else 18), f"{key} wrong driver")
                if driver is None:
                    driver = match[0]
                    print(driver)
                check(driver == match[0], "driver changed")
                options = re.search(
                    r"\((\d+)x(\d+), ssaa=1, scene=still, flip_y=([01]), sec=([01]), static_vp=([01])\)", log)
                check(options, f"{key} missing harness settings")
                width, height, flip, secondary, static = map(int, options.groups())
                check((width, height) == size and flip == flipped, f"{key} wrong size or convention")
                if static_reference is None:
                    static_reference = static
                    print("explicit reference:", "static, secondary" if static else "dynamic, inline")
                expected_static = static_reference if layout == "explicit" else 0
                check(secondary == static == expected_static, f"{key} wrong viewport or command buffer layout")
                end = re.search(r"harness DONE: 5 frames written, border_black_pixels=(\d+)", log)
                check(end, f"{key} renderer did not finish")
                check(not any(msg in log for msg in ("VUID-", "SYNC-HAZARD", "UNASSIGNED-")), f"{key} validation")
                pixels = (folder / f"{key}.rgba").read_bytes()
                check(len(pixels) == n, f"{key} readback length")
                black, rows = black_stats(pixels, *size)
                if black:
                    failures.append(key + " black pixels")
                print(f"{key} black={black} rows={rows} border={end[1]}", end="")
                if mode == "plain":
                    check("jitter-trial[" not in log, "plain reference injected")
                    plain = pixels
                else:
                    check(f"ACTIVE mode={mode}" in log, f"{key} inactive")
                    expected = [mode == "viewport" or i > 0 for i in range(FRAMES)]
                    try:
                        verify_ledger((folder / f"{key}.shm").read_bytes(), mode, "rgss4", flipped, expected, size)
                    except RuntimeError as error:
                        # Keep scoring the other layouts when examining an older build.
                        failures.append(f"{key} ledger: {error}")
                    stride = n // FRAMES
                    changed = [pixels[i:i+stride] != plain[i:i+stride] for i in range(0, n, stride)]
                    print(" shifted=" + "".join(str(int(v)) for v in changed), end="")
                    if changed != expected:
                        failures.append(key + " phase mismatch")
                    if layout == "explicit":
                        baseline = pixels
                    else:
                        diff = 0 if pixels == baseline else sum(a != b for a, b in zip(
                            memoryview(pixels).cast("I"), memoryview(baseline).cast("I")))
                        print(f" different_from_explicit={diff}", end="")
                        if diff:
                            failures.append(key + " viewport inheritance")
                print()
    if failures:
        raise SystemExit("FAIL " + ", ".join(failures))
    print("PASS all ten streams and eight phase ledgers")


if __name__ == "__main__":
    main()
