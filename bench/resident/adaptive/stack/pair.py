"""Generate two 720p real inputs and audit one ZeroSR motion record.

Only the two RGBA8 endpoints are needed. Both camera fixtures use a
pinhole lens with a focal length of 768 input pixels. The half turn
has sine 32/257 and cosine 255/257. Pixel centers, world-cell indices,
color and all camera calculations in the fixture use integer arithmetic.
"""
import argparse
import hashlib
from pathlib import Path
import struct

W, H = 1280, 720
BYTES = W * H * 4
RECORD = 32 + 40 * 23 * 8
CASES = ("still", "scroll", "pitch", "cut", "uneven", "split", "roll", "roll-reverse")


def texture(x, y, key):
    # Cross-language integer fixture, including negative coordinates.
    a = (x * 0xA2475F7B + y * 0xACCB77A1 + key) & 0xffffffff
    a = ((a ^ (a >> 16)) * 0xACD509A1) & 0xffffffff
    return (a ^ (a >> 13)) | 0xff000000


def roll_ray(x, y, z, c, s, d):
    # Rotation around (0, 4/5, 3/5), including both yaw and roll.
    # Multiply through by 25*d. The shared scale cancels on projection.
    return (25*c*x - 15*s*y + 20*s*z,
            15*s*x + (16*d + 9*c)*y + 12*(d-c)*z,
            -20*s*x + 12*(d-c)*y + (9*d + 16*c)*z)


def frame(case, second):
    if case not in CASES:
        raise ValueError(case)
    if case == "roll-reverse":
        return frame("roll", not second)
    pitch = case == "pitch"
    shift = {"scroll": 12, "uneven": 23, "split": 8}.get(case, 0) * second
    key = 0x314D535A if case == "cut" and second else 57133
    data = bytearray(BYTES)
    for y in range(H):
        if case == "roll":
            line = []
            for x in range(W):
                a, b, den = roll_ray(2*x+1-W, 2*y+1-H, 2*768,
                                     255, -32 if second else 32, 257)
                line.append(texture(768*a // (den*13), 768*b // (den*15), key))
        elif pitch:
            # The vertical world coordinate points down. Reverse the
            # turn on the second real so features move towards +y.
            sine = -32 if second else 32
            v = 2 * y + 1 - H
            den = 2 * 768 * 255 - v * sine
            row = 768 * (v * 255 + 2 * 768 * sine) // (den * 15)
            line = [texture(768 * 257 * (2 * x + 1 - W) // (den * 13), row, key)
                    for x in range(W)]
        else:
            line = [texture((x - shift + 96) // 7, y // 6, key) for x in range(W)]
        struct.pack_into("<1280I", data, y * W * 4, *line)
    return bytes(data)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def checksum(data):
    value = 2166136261
    for b in data:
        value = ((value ^ b) * 16777619) & 0xffffffff
    return value


def endpoints(raw):
    if len(raw) != 2 * BYTES:
        raise ValueError("expected two 1280x720 RGBA8 frames")
    return raw[:BYTES], raw[BYTES:]


def pitch_errors(grid):
    # Inverse projection of B onto A. Skip sites outside A.
    f, c, s = 768, 255 * 255 - 32 * 32, 2 * 255 * 32
    error = []
    for i, (_, _, dx, dy) in enumerate(grid):
        x, y = i % 40 * 32 + 16 - W // 2, i // 40 * 32 + 16 - H // 2
        den = f * c + y * s
        ax = f * x * (257 * 257) / den
        ay = f * (y * c - f * s) / den
        if abs(ax) < W / 2 and abs(ay) < H / 2 and y < H / 2:
            error.append(((x + dx / 16 - ax)**2 + (y + dy / 16 - ay)**2)**.5)
    return sorted(error)


def roll_errors(grid, reverse=False):
    # Each grid center belongs to B. A sees it after the inverse
    # rotation by twice the angle used in frame().
    sine = 2*255*32 if reverse else -2*255*32
    errors = []
    for i, (_, _, dx, dy) in enumerate(grid):
        x, y = i % 40 * 32 + 16 - W // 2, i // 40 * 32 + 16 - H // 2
        a, b, den = roll_ray(x, y, 768, 255**2 - 32**2, sine, 257**2)
        ax, ay = 768*a / den, 768*b / den
        if abs(ax) < W/2 and abs(ay) < H/2 and y < H/2:
            errors.append(((x + dx/16 - ax)**2 + (y + dy/16 - ay)**2)**.5)
    return sorted(errors)


def validate(record, ids):
    """Check one profile.cpp submission against precomputed endpoint checksums."""
    if len(record) != RECORD:
        raise ValueError("wrong record size")
    magic, w, h, seq, flags, first, second, pad = struct.unpack_from("<8I", record)
    if (magic, w, h, seq, pad) != (0x314D535A, W, H, 1, 0) or flags not in (0, 1, 2, 3, 4):
        raise ValueError("invalid record header")
    if (first, second) != ids:
        raise ValueError("record belongs to a different pair")
    if flags in (0, 4) and any(record[32:]):
        raise ValueError("motion leaked through a reset or empty record")
    if flags in (1, 2):
        # Each cell packs the local vector, then the camera vector.
        inactive = 0 if flags == 1 else 1
        if any(cell[inactive] for cell in struct.iter_unpack("<II", record[32:])):
            raise ValueError("inactive field contains motion")
    return flags


def check(raw, record, case=None):
    a, b = endpoints(raw)
    flags = validate(record, (checksum(a), checksum(b)))
    grid = list(struct.iter_unpack("<4h", record[32:]))
    if case in ("cut", "still") and flags != (4 if case == "cut" else 0):
        raise ValueError(f"unexpected {case} decision")
    # The old mode-60 uneven fixture resets. If a producer supplies a
    # field, every entry must have the known 23-pixel displacement.
    if case in ("scroll", "split") or (case == "uneven" and flags != 4):
        dx = -16 * {"scroll": 12, "split": 8, "uneven": 23}[case]
        if flags != 2 or any(v != (dx, 0, 0, 0) for v in grid):
            raise ValueError("scroll direction, units or padding differ")
    if case in ("pitch", "roll", "roll-reverse"):
        if not flags & 1:
            raise ValueError(f"{case} guide missing")
        error = pitch_errors(grid) if case == "pitch" else roll_errors(grid, case == "roll-reverse")
        if not error or error[len(error) // 2] > 2:
            raise ValueError("bad camera direction or scale")
    return flags


def report(raw, gold, result, case=None):
    flags = check(raw, gold, case)
    if check(raw, result, case) != flags:
        raise ValueError("worker changed the motion flags")
    a, b = endpoints(raw)
    print(f"first {sha(a)} second {sha(b)}")
    changed = [abs(x - y) for x, y in zip(struct.unpack_from("<3680h", gold, 32),
                                          struct.unpack_from("<3680h", result, 32)) if x != y]
    print(f"flags {flags} changed {len(changed)} peak_q4 {max(changed, default=0)}")
    print(f"host {sha(gold)} worker {sha(result)}")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("inputs", type=Path)
    p.add_argument("--make", choices=CASES)
    p.add_argument("--check", type=Path, nargs=2, metavar=("HOST", "WORKER"))
    p.add_argument("--case", choices=CASES)
    args = p.parse_args()
    if bool(args.make) == bool(args.check) or args.case and args.make:
        p.error("select --make CASE or --check HOST WORKER [--case CASE]")
    if args.make:
        with args.inputs.open("xb") as f:
            f.write(frame(args.make, False))
            f.write(frame(args.make, True))
    else:
        report(args.inputs.read_bytes(), *(path.read_bytes() for path in args.check), args.case)


if __name__ == "__main__":
    main()
