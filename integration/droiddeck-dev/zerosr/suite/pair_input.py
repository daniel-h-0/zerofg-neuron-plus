"""Stage a centered or true RGSS4 temporal_bench input for paired Turnip replay."""
import argparse
import hashlib
from pathlib import Path
import re
import tempfile

RGSS = ((-.125, -.375), (.375, -.125), (-.375, .125), (.125, .375))
TIMING = ("gpu", "normal", "early", "current", "parallel")


def stage(src, dest, *, size, height, multiplier, schedule, jitter, knots=False):
    if height not in (720, 1080) or multiplier not in (2, 3, 4) or schedule not in TIMING:
        raise ValueError("unsupported output, multiplier or timing")
    if knots and schedule not in ("normal", "early"):
        raise ValueError("NPU knots require the Normal or Early schedule")
    width = height*16//9
    if not re.fullmatch(r"[1-9]\d{1,3}x[1-9]\d{1,3}", size):
        raise ValueError("expected WxH")
    iw, ih = map(int, size.split("x"))
    if not (64 <= iw <= width and 64 <= ih <= height and (iw, ih) != (width, height)):
        raise ValueError("unusable source")
    labels = (src / "labels.txt").read_text().splitlines()
    n = len(labels)
    if not 16 <= n <= 128 or (jitter and n % 4):
        raise ValueError("expected 16 to 128 frames, whole cycles for jitter")
    for i, row in enumerate(labels):
        number, phase, dx, dy = row.split()
        shift = RGSS[i % 4] if jitter else (0., 0.)
        if int(number) != i or (float(dx), float(dy)) != shift or (jitter and int(phase) != i % 4):
            raise ValueError(f"unexpected frame, phase or shift on line {i+1}")
    frame = iw*ih*4
    source = src / "in.rgba"
    if source.stat().st_size != n*frame:
        raise ValueError("input size and label count disagree")
    gpu = schedule == "gpu"
    grid = "any" if gpu else "npu"
    settings = dict(enable=1, mode=1, grid=grid, fg="neuron", fg_force_mult=multiplier,
                    neuron_mode=70, neuron_workers=4, neuron_corner=1, shm="ledger.bin",
                    autoskip_file="skip.state", npu_sync=0, auto_skip_taa=1, temporal=int(jitter),
                    temporal_detail=0, early_fold=int(schedule in TIMING[2:]),
                    same_source=int(schedule in TIMING[3:]), async_source=int(schedule == "parallel"))
    if knots:
        settings["npu_knots"] = 1
    if dest.exists() or dest.is_symlink():
        raise FileExistsError(dest)
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        root = Path(tmp) / "input"
        root.mkdir()
        with source.open("rb") as stream:
            for i in range(n):
                data = stream.read(frame)
                if len(data) != frame:
                    raise ValueError("truncated frame")
                (root / f"in_{i:02d}.rgba").write_bytes(data)
            if stream.read(1):
                raise ValueError("trailing input")
        (root / "labels.txt").write_text("\n".join(labels)+"\n")
        (root / "compositor.conf").write_text("".join(f"{k}={v}\n" for k, v in settings.items()))
        sums = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(root.iterdir())]
        (root / "INPUT.sha256").write_text("".join(sums))
        root.rename(dest)
    profile = ("npuknots" if knots else grid) + ("j" if jitter else "")
    return n, profile, size, f"pair={height}x{multiplier}"


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("src", type=Path)
    ap.add_argument("dest", type=Path)
    ap.add_argument("--size", required=True)
    ap.add_argument("--height", required=True, type=int, choices=(720, 1080))
    ap.add_argument("--multiplier", required=True, type=int, choices=(2, 3, 4))
    ap.add_argument("--schedule", required=True, choices=TIMING)
    ap.add_argument("--jitter", action="store_true")
    ap.add_argument("--knots", action="store_true", help="continuous NPU correction with Normal or Early")
    n, profile, size, spec = stage(**vars(ap.parse_args()))
    print(f"./turnip_replay {n} 240 {profile} {size} {spec}")
