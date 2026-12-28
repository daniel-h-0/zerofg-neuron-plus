"""Independent video metrics on two source-aligned, hash-checked RGBA replays.

Use audited hashes from the replay, not hashes of arbitrary files supplied
to this tool. FFmpeg must include libvmaf, both v0.6.1 models and xpsnr.
"""

import argparse
import hashlib
import json
import math
import os
import re
import statistics
import subprocess
import tempfile
from pathlib import Path

FIELDS = ("vmaf", "vmaf_neg", "xpsnr_y", "xpsnr_u", "xpsnr_v")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def parse(data, text, count):
    if [f["frameNum"] for f in data["frames"]] != list(range(count)):
        raise ValueError("incomplete VMAF")
    if list(map(int, re.findall(r"^n:\s*(\d+)", text, re.MULTILINE))) != list(
        range(1, count + 1)
    ):
        raise ValueError("incomplete XPSNR")
    metrics = []
    for name in ("plain", "neg"):
        frames = [f["metrics"][name] for f in data["frames"]]
        avg = data["pooled_metrics"][name]["mean"]
        if (
            not all(map(math.isfinite, [avg, *frames]))
            or abs(avg - statistics.fmean(frames)) > 2e-6
        ):
            raise ValueError("invalid pooled VMAF")
        metrics.append(avg)
    # XPSNR aggregates distortion across the clip before converting to dB.
    # Do not average the per-frame decibel readings.
    line = text.strip().splitlines()[-1]
    if not line.startswith(f"XPSNR average, {count} frames"):
        raise ValueError("missing XPSNR average")
    channels = re.findall(r"\b([yuv]):\s*([\d.]+)", line)
    if [k for k, _ in channels] != ["y", "u", "v"]:
        raise ValueError("expected three finite XPSNR averages")
    metrics.extend(float(v) for _, v in channels)
    if not all(map(math.isfinite, metrics)):
        raise ValueError("nonfinite metric")
    return dict(zip(FIELDS, metrics, strict=True))


def score(
    reference,
    capture,
    width,
    height,
    fps,
    *,
    first=14,
    truth_sha256,
    output_sha256,
    tail=False,
):
    """Score every frame from first onward. A readback tail includes the preceding frame."""
    if min(width, height, fps) <= 0 or first < int(tail):
        raise ValueError("invalid dimensions, frame rate or start")
    size = width * height * 4
    frames, remainder = divmod(reference.stat().st_size, size)
    count = frames - first
    start = 1 if tail else first
    if remainder or count < 2 or capture.stat().st_size != (count + start) * size:
        raise ValueError("mismatched or incomplete RGBA streams")
    if digest(reference) != truth_sha256 or digest(capture) != output_sha256:
        raise ValueError("input hashes disagree with the replay")

    def rgba(path, skip):
        return [
            "-threads",
            "1",
            "-f",
            "rawvideo",
            "-pixel_format",
            "rgba",
            "-video_size",
            f"{width}x{height}",
            "-framerate",
            str(fps),
            "-skip_initial_bytes",
            str(skip * size),
            "-i",
            str(path.resolve()),
        ]

    # Both filters see the same TV-range BT.709 planes, with no chroma subsampling.
    conversion = "scale=in_range=full:out_range=tv:out_color_matrix=bt709:flags=accurate_rnd+bilinear,format=yuv444p,split"
    graph = (
        f"[0:v]{conversion}[a][b];[1:v]{conversion}[c][d];"
        r"[a][c]libvmaf=model='version=vmaf_v0.6.1\:name=plain|version=vmaf_v0.6.1neg\:name=neg'"
        ":n_threads=1:log_path=metrics.json:log_fmt=json:shortest=1[m];"
        "[b][d]xpsnr=stats_file=xscores.log:shortest=1[x]"
    )
    args = [
        "ffmpeg",
        "-hide_banner",
        "-nostdin",
        "-xerror",
        "-filter_complex_threads",
        "1",
        *rgba(capture, start),
        *rgba(reference, first),
        "-filter_complex",
        graph,
        "-map",
        "[m]",
        "-map",
        "[x]",
        "-c:v",
        "wrapped_avframe",
        "-threads",
        "1",
        "-f",
        "null",
        "-",
    ]
    with tempfile.TemporaryDirectory() as tmp:
        run = subprocess.run(
            args,
            cwd=tmp,
            check=False,
            capture_output=True,
            text=True,
            env={**os.environ, "LC_ALL": "C"},
        )
        if run.returncode:
            raise RuntimeError(run.stderr[-1300:])
        data = json.loads((Path(tmp) / "metrics.json").read_bytes())
        scores = parse(data, (Path(tmp) / "xscores.log").read_text(), count)
    return {"libvmaf": data["version"], "frames": count, **scores}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("reference", type=Path)
    p.add_argument("capture", type=Path)
    p.add_argument("width", type=int)
    p.add_argument("height", type=int)
    p.add_argument("fps", type=int)
    p.add_argument("--first", type=int, default=14)
    p.add_argument("--truth-sha256", required=True)
    p.add_argument("--output-sha256", required=True)
    p.add_argument(
        "--tail",
        action="store_true",
        help="capture starts at the predecessor of the first scored frame",
    )
    print(json.dumps(score(**vars(p.parse_args())), allow_nan=False))
