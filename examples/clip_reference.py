"""Audit constant-rate SDR footage before measuring withheld frames.

Scan every decoded picture once. Keep only timestamps, source-plane
checksums and change statistics. Subsequent short seeks must reproduce
the original decoded pictures before any RGB conversion. Apparent
cadence describes the recording. The game clock remains unknown.

Run python examples/clip_reference.py movie.mp4 N scan.npz
with an independently checked frame count N. Use load, survey and excerpt
for local evaluation. The source file and scan are kept outside git.
"""
import argparse
from collections import deque
from contextlib import contextmanager
from fractions import Fraction
import json
from pathlib import Path
import re
import subprocess
from threading import Thread

import numpy as np

if __package__:
    from .clip_quality import digest, require
else:
    from clip_quality import digest, require


def inspect(video):
    cmd = ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json", str(video)]
    stream, = json.loads(subprocess.check_output(cmd))["streams"]
    require(stream["pix_fmt"] == "yuv420p" and stream["width"]*9 == stream["height"]*16
            and stream.get("color_space") == "bt709" and stream.get("color_range") == "tv",
            "expected 16:9 8-bit limited-range BT.709")
    rate = Fraction(stream["avg_frame_rate"])
    unit = Fraction(stream["time_base"])
    require(unit > 0 and rate > 0 and "nb_frames" in stream, "missing rate, time base or count")
    step = 1 / (rate * unit)
    count = int(stream["nb_frames"])
    require(rate.denominator == 1 and step.denominator == 1
            and count >= 2, "expected integral frame rate and PTS stride")
    return count, int(rate), int(step)


def stamps(stream, records, log):
    pattern = re.compile(rb" n:\s*(\d+) pts:\s*(-?\d+).*checksum:([A-F0-9]+) plane_checksum:\[([A-F0-9 ]+)\]")
    with stream:
        for line in stream:
            match = pattern.search(line)
            if match:
                index, pts, whole, planes = match.groups()
                records.append((int(index), int(pts), int(whole, 16), *(int(q, 16) for q in planes.split())))
            elif b"color_range" not in line:
                log.append(line[:200])


def checked(records, count, step, start=0):
    require(count > 0 and step > 0 and start >= 0 and len(records) == count and all(len(r) == 6 for r in records),
            "short or invalid checksum log")
    table = np.array(records, dtype=np.int64)
    index = np.arange(count)
    require(np.array_equal(table[:, 0], index) and np.array_equal(table[:, 1], (index+start)*step),
            "missing, reordered or mistimed picture")
    require(np.all((table[:, 2:] >= 0) & (table[:, 2:] <= 0xffffffff)), "invalid plane checksum")
    return table[:, 2:].astype(np.uint32)


@contextmanager
def decoding(video, filters, records, seek=()):
    args = ["ffmpeg", "-hide_banner", "-nostats", "-xerror", "-threads", "5", "-filter_threads", "1",
            *seek, "-copyts", "-i", str(video), "-map", "0:v:0", "-an", "-sn", "-dn", "-vf", filters,
            "-fps_mode", "passthrough", "-threads", "1", "-f", "rawvideo", "pipe:1"]
    tail = deque(maxlen=6)
    with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as run:
        reader = Thread(target=stamps, args=(run.stderr, records, tail))
        reader.start()
        try:
            with run.stdout as stream:
                yield stream
                require(not stream.read(1), "extra decoded pixels")
        finally:
            reader.join()
        require(run.wait() == 0, f"decoder failed {list(tail)}")


def changes(previous, current):
    """320×180 luma level change, histogram distance and fraction of busy cells."""
    diff = np.abs(previous.astype(np.int16)-current)
    cells = diff.reshape(9, 20, 16, 20).mean(axis=(1, 3))
    a, b = (np.bincount((v >> 3).ravel(), minlength=32) for v in (previous, current))
    return diff.mean(), np.abs(a-b).sum()/(2*current.size), (cells > 16).mean()


def scan(video, expected):
    sha = digest(video)
    count, rate, step = inspect(video)
    require(count == expected, "frame count differs from plan")
    records = []
    delta = np.zeros((count, 3), dtype=np.float32)
    filters = "showinfo,extractplanes=y,scale=320:180:flags=area,format=gray"
    with decoding(video, filters, records) as stream:
        for i in range(count):
            raw = stream.read(320*180)
            require(len(raw) == 320*180, f"short decode at frame {i}")
            plane = np.frombuffer(raw, np.uint8)
            if i:
                delta[i] = changes(prev, plane)
            prev = plane
            if (i+1) % 2400 == 0:
                print(i+1, "of", count, flush=True)
    marks = checked(records, count, step)
    require(digest(video) == sha, "input changed during scan")
    return dict(sha256=sha, rate=rate, step=step, checks=marks, delta=delta)


def classify(delta):
    """Report a probable repeat interval only for a consistent phase.

    Omit the jump from outside the window. Treat abrupt image changes,
    uneven motion and low contrast conservatively. Keep every category
    in the primary survey, including the quiet and irregular cases.
    """
    require(delta.ndim == 2 and delta.shape[1] == 3 and len(delta) >= 13
            and np.isfinite(delta).all() and np.all(delta >= 0), "invalid change table")
    level, hist, busy = delta[1:].T
    quiet = level < .20
    jump = (level >= 18) & ((hist >= .25) | (busy > .65))
    if jump.any():
        return "jump", 0
    if quiet.all():
        return "quiet", 0
    moving = np.flatnonzero(~quiet)
    for span in (1, 2, 3, 4):
        expected = np.arange(moving[0] % span, len(level), span)
        if np.array_equal(moving, expected):
            diff = level[moving]
            if diff.min() >= .5 and diff.max() <= 2.75*diff.min() and hist.max() < .20:
                return "regular", span
    return "uneven", 0


def survey(table, seconds=20, length=49):
    """One fixed window per complete interval, independent of model scores."""
    rate, step = int(table["rate"]), int(table["step"])
    delta, checks = table["delta"], table["checks"]
    period = seconds*rate
    require(rate > 0 and step > 0 and 13 <= length <= min(period, 49) and length % 2 == 1
            and len(delta) >= period and checks.shape == (len(delta), 4)
            and delta.shape == (len(checks), 3) and np.isfinite(delta).all(), "invalid survey")
    for segment in range(len(delta)//period):
        start = segment*period + period//2 - length//2
        stop = start+length
        info = delta[start:stop]
        kind, stride = classify(info)
        repeated = (checks[start:stop-1] == checks[start+1:stop]).all(axis=1)
        yield dict(start=start, count=length, category=kind, stride=stride,
                   quiet=int((info[1:, 0] < .2).sum()), same=int(repeated.sum()))


def excerpt(video, table, start, count, height):
    """Verify all PTS and checksums at original resolution, before scaling."""
    rate, step = int(table["rate"]), int(table["step"])
    require(height in (720, 1080) and 0 < count <= 49 and rate > 0 and step > 0 and
            0 <= start <= len(table["checks"])-count, "invalid excerpt")
    width = height*16//9
    seek = ("-ss", f"{max(0, start-3)/rate:.8f}")
    vf = (f"trim=start_pts={start*step}:end_pts={(start+count)*step},showinfo,"
          f"scale={width}:{height}:flags=bicubic:in_color_matrix=bt709:in_range=tv:out_range=pc,format=rgba")
    records = []
    size = count*height*width*4
    with decoding(video, vf, records, seek) as stream:
        raw = stream.read(size)
        require(len(raw) == size, f"short excerpt at {start}")
    actual = checked(records, count, step, start)
    require(np.array_equal(actual, table["checks"][start:start+count]), f"decoded pictures changed at {start}")
    return np.frombuffer(raw, np.uint8).reshape(count, height, width, 4)


def load(video, receipt):
    with np.load(receipt, allow_pickle=False) as data:
        table = {key: data[key] for key in ("sha256", "rate", "step", "delta", "checks")}
    checks, delta = table["checks"], table["delta"]
    require(checks.dtype == np.uint32 and checks.ndim == 2 and checks.shape[1] == 4
            and delta.shape == (len(checks), 3) and len(checks) >= 2 and np.isfinite(delta).all()
            and np.all((delta >= 0) & (delta <= [255, 1, 1])) and not delta[0].any(),
            "invalid scan data")
    require(str(table["sha256"]) == digest(video), "wrong source file")
    require(inspect(video) == (len(table["checks"]), int(table["rate"]), int(table["step"])),
            "recording format changed")
    return table


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("frames", type=int)
    parser.add_argument("output", type=Path, help="new .npz receipt, no decoded imagery")
    args = parser.parse_args()
    require(not args.output.exists(), args.output)
    info = scan(args.source, args.frames)
    with args.output.open("xb") as stream:
        np.savez_compressed(stream, **info)


if __name__ == "__main__":
    main()
