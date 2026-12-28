"""Check the camera decision on weak scenes, including real label slips.

Leave the camera detector free to vote. The frame ledger has one row
per draw. At draw 17 the replay can advance the labels by 1, 2 or 3.
"""

import argparse
import hashlib
import json
import math
import os
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import phase_motion as chart
import readback

SHIFT = 17
SCALES = {
    "tiny": 0.75,
    "small": 1.0,
    "mid": 1.4,
    "large": 1.9,
    "walk": 1.0,
    "glow": 1.2,
}
LEDGER = "".join(
    f"{t} {t % 4} {chart.JITTER[t % 4, 0]} {chart.JITTER[t % 4, 1]}\n"
    for t in range(chart.FRAMES)
)


def generate(kind, size):
    if kind == "lights":
        if size not in chart.SIZES:
            raise ValueError("unregistered light size")
        return chart.generate(size, light=True)
    i = chart.EXTRA_SIZES.index(size)
    if kind in ("lamps", "ramp"):
        return chart.exposure(size, 23747 + i, drift=kind == "ramp", framed=False)
    if kind not in SCALES:
        raise ValueError("unknown object")
    # One textured object covering roughly 1–9 percent of the image.
    w, h = size
    span = SCALES[kind]
    pw, ph = chart.PANEL
    frames = np.full((chart.FRAMES, h, w, 4), 255, "u1")
    x = (np.arange(w, dtype="f4") + 0.5) * (pw / w)
    y = (np.arange(h, dtype="f4") + 0.5) * (ph / h)
    for t in range(chart.FRAMES):
        jx, jy = chart.JITTER[t % 4]
        dx = x[None, :] - jx * pw / w
        dy = y[:, None] - jy * ph / h
        field = 101 + 0.047 * dx + 0.053 * dy
        u = dx - (418 - 4 * i) - ((t - 20) * 0.7 if kind == "walk" else 0)
        v = dy - (192 + i * 3)
        a = np.clip(51 * span - np.abs(u), 0, 1) * np.clip(36 * span - np.abs(v), 0, 1)
        object_y = (
            132
            + 41 * np.sin(0.41 * u + 0.69 * v + 0.27 * i)
            + 52 * np.cos(0.46 * u - 0.25 * v)
            + 18 * np.cos(0.13 * u)
        )
        flicker = 13 * np.cos(2 * math.pi * t / 4.17 + i * 0.4) if kind == "glow" else 0
        value = a * object_y + (1 - a) * (field + flicker)
        frames[t, ..., :3] = np.clip(
            value[..., None] + np.array([19.5, 0.5, -12.5]), 0, 255
        )
    return frames


def cases():
    for size in chart.SIZES:
        yield "lights", size, (0,)
    for size in chart.EXTRA_SIZES:
        for name in ("lamps", "ramp", *SCALES):
            yield name, size, range(4) if name in SCALES else (0,)


def decisions(stdout, slip):
    rows = [s.split() for s in stdout.splitlines()]
    if len(rows) != chart.FRAMES or slip not in range(4):
        raise ValueError("bad trace length or shift")
    choices = []
    for t, row in enumerate(rows):
        frame = t + (slip if t >= SHIFT else 0)
        if (
            len(row) != (8 if t >= 7 else 5)
            or int(row[0]) != frame
            or int(row[1]) != frame % 4
            or int(row[3]) != max(0, t - 6)
        ):
            raise ValueError(f"bad phase trace at {t}")
        if t >= 7:
            choices.append(str(readback.rotation(row)))
    return "".join(choices)


def errors(votes, slip):
    if (
        len(votes) != chart.FRAMES - 7
        or set(votes) - set("0123")
        or slip not in range(4)
    ):
        raise ValueError("invalid phase decisions")
    return [
        t
        for t, v in enumerate(votes, start=7)
        if (int(v) + (slip if t >= SHIFT else 0)) % 4
    ]


def replay(chain, kind, size, shifts):
    w, h = size
    ow, oh = chart.PANEL
    src = generate(kind, size)
    votes = {}
    score = {}
    lighting = kind in ("lights", "lamps", "ramp")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        src.tofile(root / "draws")
        (root / "ledger").write_text(LEDGER)
        for slip in shifts:
            args = [
                chain.resolve(),
                "draws",
                "ledger",
                "shown" if lighting else os.devnull,
                "grid=any",
                "sharp=0.20",
                "temporal=1",
                f"size={w}x{h}",
                f"out={ow}x{oh}",
            ]
            if slip:
                args.append(f"slip={SHIFT}:{slip}")
            result = subprocess.run(
                args, cwd=root, text=True, check=True, capture_output=True
            )
            if (
                f"Grid dispatches or matched responses: {chart.FRAMES}"
                not in result.stderr.splitlines()
            ):
                raise ValueError("missing spatial dispatch")
            votes[str(slip)] = decisions(result.stdout, slip)
            if lighting:
                if kind == "lights":
                    truth = chart.generate(chart.PANEL, True, light=True)
                else:
                    truth = chart.exposure(
                        chart.PANEL,
                        23747 + chart.EXTRA_SIZES.index(size),
                        truth=True,
                        drift=kind == "ramp",
                        framed=False,
                    )
                shown = np.fromfile(root / "shown", dtype="u1").reshape(truth.shape)
                score[str(slip)] = {
                    "target": hashlib.sha256(truth).hexdigest(),
                    "output": hashlib.sha256(shown).hexdigest(),
                    "metrics": chart.measure(shown, truth).tolist(),
                }
    return {
        "kind": kind,
        "size": size,
        "input": hashlib.sha256(src).hexdigest(),
        "votes": votes,
        "score": score,
    }


def summarize(report):
    """Recount each decision, including failures to recover before the last draw."""
    if report["labels"] != hashlib.sha256(LEDGER.encode()).hexdigest():
        raise ValueError("wrong phase ledger")
    groups = {}
    systems = report["systems"]
    for (kind, size, shifts), case in zip(cases(), report["small"], strict=True):
        if (
            case["kind"] != kind
            or tuple(case["size"]) != size
            or case["votes"].keys() != systems.keys()
        ):
            raise ValueError("unpaired scene")
        for arm, traces in case["votes"].items():
            if traces.keys() != {str(s) for s in shifts}:
                raise ValueError("missing or extra label shift")
            for s in shifts:
                label = ("slipped" if s else "objects") if kind in SCALES else kind
                row = groups.setdefault(
                    (arm, label),
                    {
                        "runs": 0,
                        "decisions": 0,
                        "wrong": 0,
                        "end": 0,
                        "early": 0,
                        "scores": [],
                    },
                )
                bad = errors(traces[str(s)], s)
                start = SHIFT if s else 7
                row["early"] += sum(t < start for t in bad)
                row["runs"] += 1
                row["decisions"] += chart.FRAMES - start
                row["wrong"] += sum(t >= start for t in bad)
                row["end"] += int(chart.FRAMES - 1 in bad)
                if kind not in SCALES:
                    data = np.array(case["scores"][arm][1], dtype="f8")
                    if (
                        data.shape != (len(chart.REGIONS), len(chart.FIELDS))
                        or not np.isfinite(data).all()
                        or np.any(data < 0)
                    ):
                        raise ValueError("invalid chart scores")
                    row["scores"].append(data[:, :2])
    for row in groups.values():
        if row["scores"]:
            row["scores"] = np.mean(row["scores"], axis=(0, 1)).tolist()
    return groups


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("chain", type=Path, nargs="?")
    parser.add_argument("--summary", type=Path)
    a = parser.parse_args()
    if (a.chain is None) == (a.summary is None):
        parser.error("give a chain executable or --summary with an evidence file")
    if a.summary:
        print("build scene runs decisions wrong end early image change")
        for (arm, label), row in summarize(json.loads(a.summary.read_bytes())).items():
            print(
                arm,
                label,
                row["runs"],
                row["decisions"],
                row["wrong"],
                row["end"],
                row["early"],
                *(f"{x:.4f}" for x in row["scores"]),
            )
        return
    report = {
        "chain": hashlib.sha256(a.chain.read_bytes()).hexdigest(),
        "labels": hashlib.sha256(LEDGER.encode()).hexdigest(),
        "cases": [replay(a.chain, *test) for test in cases()],
    }
    print(json.dumps(report, separators=(",", ":")))


if __name__ == "__main__":
    main()
