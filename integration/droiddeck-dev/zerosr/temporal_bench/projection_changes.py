"""Measure the failure and return of real projection offsets with a plausible ledger.

Only pictures and an RGSS4 ledger go to the replay. The simultaneous native
reference, camera trajectory and record of missing offsets remain on the host.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np

from phase_motion import FRAMES, JITTER, PANEL, draw

SCENES = ("chart", "pan", "brake", "filtered")
CASES = ("present", "absent", "lost", "restored", "late", "off")
SWITCH = 22
WINDOW = 14


def projected(case, t):
    if case not in CASES or not 0 <= t < FRAMES:
        raise ValueError("invalid case or time")
    return (case in ("present", "late") or (case == "lost" and t < SWITCH) or
            (case == "restored" and t >= SWITCH))


def ledger(case):
    # A plausible ledger continues to advance when the offsets disappear.
    if case not in CASES:
        raise ValueError("invalid case")
    rows = []
    for t in range(FRAMES):
        x, y = JITTER[t % 4] if case != "off" else (0, 0)
        rows.append(f"{t} {t % 4} {x} {y}\n")
    return "".join(rows)


def picture(scene, size, t, assist, truth=False):
    if (scene not in SCENES or not 0 <= t < FRAMES or min(size) < 64 or
            any(a > b for a, b in zip(size, PANEL)) or truth and (size != PANEL or assist)):
        raise ValueError("invalid shot")
    if scene == "chart":
        return draw(size, t, truth, anchor=True, assisted=assist)
    w, h = size
    pw, ph = PANEL
    jx, jy = JITTER[t % 4] if assist else (0., 0.)
    sx = (np.arange(w, dtype="f") + .5 - jx) * (pw / w)
    sy = (np.arange(h, dtype="f")[:, None] + .5 - jy) * (ph / h)
    position = min(t, SWITCH - 1) if scene == "brake" else t
    x, y = sx - 2.3 * position, sy + .64 * position
    # Two depths, fine diagonals and sparse moving shutters. The geometry
    # survives a change of scale. The overlay below stays in screen space.
    p = x + .23 * y
    background = 117. + 18. * np.sin(.116 * x) + 19. * np.cos(.63 * y)
    background += 12. * np.sin(.51 * x + .62 * y) + 18. * np.cos(.48 * x - .23 * y)
    background += 91. * np.clip(1.45 - np.abs((p + 18.5) % 37. - 18.5), 0., 1.)
    shutters = np.clip(7.8 - np.abs((sx + 4.2 * position - .12 * sy) % 99. - 49.5), 0., 1.)
    u = np.stack([background - 15., background, background + 18.], axis=-1)
    u += shutters[..., None] * (np.array([202., 49., 42.], dtype="f") - u)
    if scene == "filtered" and not truth:
        # A symmetric source filter after projection. Do not wrap the edges.
        q = np.pad(u, ((1, 1), (1, 1), (0, 0)), mode="edge")
        u = .44 * u + .14 * (q[2:, 1:-1] + q[:-2, 1:-1] + q[1:-1, :-2] + q[1:-1, 2:])
    xx = np.abs((np.arange(w) + .5) * (pw / w) - 67.)
    yy = np.abs((np.arange(h)[:, None] + .5) * (ph / h) - 69.)
    cross = (np.maximum(xx, yy) < 29.) & (np.minimum(xx, yy) < 3.)
    if t // 8 % 2 == 0:
        u[cross] = 223.
    rgba = np.empty((h, w, 4), dtype="u1")
    rgba[..., :3] = np.rint(u).clip(0, 255)
    rgba[..., 3] = 255
    return rgba


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def evidence(trace, lead=0):
    count = re.findall(r"^post_motion_sources=(\d+)$", trace, re.M)
    if len(count) != 1:
        raise ValueError("expected one counter from the motion trial")
    records = {}
    for line in trace.splitlines():
        if not line.startswith("post_evidence "):
            continue
        values = line.split()
        t = int(values[1]) - lead
        data = list(map(float, values[2:]))
        if (len(data) != 12 or not np.isfinite(data).all() or t not in range(FRAMES) or
                t <= max(records, default=-1) or data[4] not in (0., 1.) or
                not 0. <= data[0] <= 1. or not 0. <= data[6] <= 12. or
                data[4] and data[6] < 4.):
            raise ValueError("invalid post evidence")
        records[t] = data
    if int(count[0]) != len(records):
        raise ValueError("missing or surplus post evidence")
    return records


def measure(display, target, case, decisions):
    if display.shape != target.shape or display.shape != (FRAMES, PANEL[1], PANEL[0], 4):
        raise ValueError("invalid frame count or extent")
    # Use the same frame indices for each arm, even if the controller declined.
    rows = []
    for t in range(WINDOW, FRAMES):
        delta = display[t, ..., :3].astype("i2") - target[t, ..., :3]
        error = np.abs(delta)
        rows.append(dict(t=t, assisted=projected(case, t), selected=t in decisions,
                         fallback=bool(decisions[t][4]) if t in decisions else None,
                         mae=float(error.mean()), severe=int(np.sum(error.max(-1) >= 64)),
                         mse=float(np.square(delta, dtype="f").mean(dtype="d"))))
    return rows


def replay(binary, arm, frames, case):
    n, h, w, _ = frames.shape
    labels = ledger(case)
    options = [f"size={w}x{h}", f"out={PANEL[0]}x{PANEL[1]}", "grid=any", "sharp=0",
               "temporal=1", "ms=33"]
    if arm == "trial":
        options += ["post_motion=1", "evidence=1"]
    elif arm == "off":
        options += ["post_motion=0"]
    else:
        raise ValueError("unknown route")
    lead = int(case == "late")
    if lead:
        options.append("lead=1")
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        frames.tofile(root / "input")
        (root / "ledger").write_text(labels)
        run = subprocess.run([binary, "input", "ledger", "display", *options], cwd=root,
                             capture_output=True, text=True)
        if run.returncode or re.search("Validation Error|VUID-|SYNC-HAZARD", run.stdout + run.stderr):
            raise RuntimeError((run.stdout + run.stderr)[-1500:])
        parsed = [line.split() for line in run.stdout.splitlines()]
        if (n != FRAMES or len(parsed) != n or
                any(len(r) not in (5, 8) or int(r[0]) != t + lead or
                    int(r[1]) != (t + lead) % 4 for t, r in enumerate(parsed))):
            raise ValueError("incomplete source sequence")
        if arm == "off" and re.search("^post_(?:motion|evidence)", run.stderr, re.M):
            raise ValueError("motion control was active")
        decisions = evidence(run.stderr, lead) if arm == "trial" else {}
        if arm == "trial" and (case == "off") == bool(decisions):
            raise ValueError("unexpected activation of the motion trial")
        output = np.fromfile(root / "display", dtype="u1").reshape(n, PANEL[1], PANEL[0], 4)
    return output, dict(options=options, display=digest(output), decisions=decisions,
                        phase=[(int(v[5]) + int(v[6])) % 4 if len(v) == 8 else None for v in parsed])


def compare(binary, scene, size, cases):
    target = np.stack([picture(scene, PANEL, t, False, True) for t in range(FRAMES)])
    result = dict(scene=scene, size=size, target=digest(target), cases={})
    inputs = [np.stack([picture(scene, size, t, on) for t in range(FRAMES)]) for on in (False, True)]
    for case in cases:
        frames = np.stack([inputs[projected(case, t)][t] for t in range(FRAMES)])
        pair = dict(input=digest(frames), ledger=digest(ledger(case).encode()))
        for arm in ("off", "trial"):
            output, record = replay(binary, arm, frames, case)
            record["scores"] = measure(output, target, case, record["decisions"])
            pair[arm] = record
        if case == "off" and pair["off"]["display"] != pair["trial"]["display"]:
            raise ValueError("changed output with assistance disabled")
        result["cases"][case] = pair
        scores = pair["trial"]["scores"]
        mean = [np.mean([r["mae"] for r in pair[a]["scores"]]) for a in ("off", "trial")]
        print(scene, size, case, f"{mean[0]:.4f} -> {mean[1]:.4f}",
              "".join("." if r["fallback"] is None else "c" if r["fallback"] else "+" for r in scores),
              flush=True)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--scenes", choices=SCENES, nargs="+", default=SCENES)
    parser.add_argument("--cases", choices=CASES, nargs="+", default=CASES)
    parser.add_argument("--size", nargs=2, type=int, default=(512, 288))
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    identity = digest(binary.read_bytes())
    if args.out.exists() or len(set(args.cases)) != len(args.cases) or len(set(args.scenes)) != len(args.scenes):
        raise ValueError("choose a new output and unique cases and scenes")
    reports = [compare(binary, s, tuple(args.size), args.cases) for s in args.scenes]
    if identity != digest(binary.read_bytes()):
        raise ValueError("binary changed during replay")
    with args.out.open("x") as stream:
        json.dump(dict(binary=identity, scenes=reports), stream, allow_nan=False)
        stream.write("\n")
