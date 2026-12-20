"""Extract a private 120 Hz reference plus alternate SR inputs. No invented frames."""
import argparse
from fractions import Fraction
import json
from pathlib import Path
import subprocess

import numpy as np
from PIL import Image


def extract(video, output, start, frames, height=720, width=None):
    if width is None:
        width = height * 16 // 9
    if not 64 <= width <= 1920 or not 64 <= height <= 1080 or (width, height) == (1920, 1080):
        raise ValueError("expected an upscale from at least 64x64 to 1920x1080")
    raw = subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
        "stream=avg_frame_rate,color_transfer", "-of", "json", str(video)])
    stream = json.loads(raw)["streams"][0]
    if Fraction(stream["avg_frame_rate"]) != 120 or stream.get("color_transfer") != "bt709":
        raise ValueError("expected an SDR BT.709 120 Hz reference")
    output.mkdir(parents=True, exist_ok=False)
    ref = output / "reference.rgba"
    subprocess.run([
        "ffmpeg", "-nostdin", "-n", "-v", "error", "-ss", str(start), "-i", str(video),
        "-map", "0:v:0", "-frames:v", str(2*frames), "-vf", "scale=1920:1080:flags=area",
        "-fps_mode", "passthrough", "-pix_fmt", "rgba", "-f", "rawvideo", str(ref)], check=True)
    images = np.memmap(ref, mode="r", dtype=np.uint8).reshape(2*frames, 1080, 1920, 4)
    # A 120 Hz container can include 40/60 fps sections. Flag low-change
    # neighbors for inspection. Static content can also trigger this check.
    diffs = [np.abs(a[..., :3].astype(np.int16) - b[..., :3]).mean()
             for a, b in zip(images, images[1:])]
    print(f"Adjacent RGB MAE range {min(diffs):.3f} to {max(diffs):.3f}")
    if min(diffs) < 0.5:
        print("Check for duplicate frames before scoring this segment.")
    for i, rgba in enumerate(images[::2]):
        small = Image.fromarray(rgba).resize((width, height), Image.Resampling.BILINEAR)
        np.asarray(small).tofile(output / f"in_{i:02d}.rgba")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("video", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--start", type=float, required=True)
    ap.add_argument("--frames", type=int, choices=range(9, 129), default=32)
    ap.add_argument("--height", type=int, default=720)
    ap.add_argument("--width", type=int, help="defaults to floor(height * 16 / 9)")
    args = ap.parse_args()
    extract(args.video, args.output, args.start, args.frames, args.height, args.width)
