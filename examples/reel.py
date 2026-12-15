"""Build an offline Neuron+ player from local 60 fps video excerpts (Linux/WSL)."""

import argparse
from contextlib import contextmanager
import csv
from fractions import Fraction
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tempfile


HERE = Path(__file__).resolve().parent
FPS = 60
CHANNELS = 1280 * 720 * 3


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            result.update(chunk)
    return result.hexdigest()


@contextmanager
def recording(source, expected):
    """Keep the same verified file for the timestamp check and the decoder."""
    if expected is None:
        yield source
        return
    with tempfile.TemporaryDirectory(prefix="zerofg-reel-") as folder:
        local = Path(folder) / ("input" + source.suffix)
        shutil.copyfile(source, local)
        if digest(local) != expected:
            raise ValueError("temporary input differs from recording")
        yield local


def timeline(source, start, count):
    """Check the decoded timestamps. A nominal 60 fps tag alone is insufficient."""
    data = json.loads(sp.check_output([
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
        "stream=time_base:frame=best_effort_timestamp", "-of", "json", str(source)]))
    scale = Fraction(data["streams"][0]["time_base"])
    frames = data["frames"][start:start+count]
    if len(frames) != count:
        raise ValueError(f"{source.name} needs {count} frames starting at {start}")
    pts = [int(f["best_effort_timestamp"]) for f in frames]
    if any((b-a)*scale != Fraction(1, FPS) for a, b in zip(pts, pts[1:])):
        raise ValueError(f"{source.name} must have evenly spaced 60 fps timestamps")


def encode(source, start, count, exe, mode, factor, scores, dest, compare=None):
    # All panels are formed in C++ before encoding. These pipes keep raw
    # full-resolution frames off disk and omit audio, subtitles and metadata.
    ff = ["ffmpeg", "-nostdin", "-v", "error", "-xerror"]
    vf = (f"trim=start_frame={start}:end_frame={start+count},"
          "scale=1280:720:force_original_aspect_ratio=decrease:flags=bicubic,"
          "pad=1280:720:(ow-iw)/2:(oh-ih)/2,setsar=1")
    decode = ff + ["-i", str(source), "-map", "0:v:0", "-an", "-filter_threads", "1",
                   "-vf", vf, "-fps_mode", "passthrough", "-frames:v", str(count),
                   "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1"]
    render = [str(exe), str(mode), str(factor), str(scores)]
    if compare is not None:
        render += [str(compare), str(exe.with_suffix(".details"))]
    size = "2560x1440" if compare is not None else "3840x720"
    pack = ff + ["-f", "rawvideo", "-pixel_format", "rgba", "-video_size", size,
                 "-framerate", str(FPS), "-i", "pipe:0", "-map_metadata", "-1",
                 "-vf", "scale=out_color_matrix=bt709", "-colorspace", "bt709",
                 "-color_primaries", "bt709", "-color_trc", "bt709", "-pix_fmt", "yuv420p",
                 "-c:v", "libx264", "-crf", "13", "-preset", "veryfast", "-g", "30",
                 "-bf", "0", "-movflags", "+faststart", "-n", str(dest)]
    with sp.Popen(decode, stdout=sp.PIPE) as reader:
        with sp.Popen(render, stdin=reader.stdout, stdout=sp.PIPE) as worker:
            reader.stdout.close()
            try:
                sp.run(pack, stdin=worker.stdout, check=True)
            finally:
                worker.stdout.close()
            if worker.wait():
                raise RuntimeError("Neuron+ could not finish the sequence")
        if reader.wait():
            raise RuntimeError(f"Cannot decode {source.name}")
    timeline(dest, 0, count)


def inspect_details(exe, dest):
    """Save the two extreme local changes losslessly, with exact RGB sums."""
    details = []
    with exe.with_suffix(".details").open("rb") as f:
        while header := f.readline():
            index, x, y, w, h, a, b = map(int, header.split())
            kind = "gain" if a > b else "loss"
            filename = dest.with_name(f"{dest.stem}-{kind}.png")
            rgb = f.read(3*w*h*3)
            if len(rgb) != 3*w*h*3:
                raise ValueError("truncated detail")
            sp.run(["ffmpeg", "-v", "error", "-n", "-f", "rawvideo", "-pixel_format", "rgb24",
                    "-video_size", f"{3*w}x{h}", "-i", "pipe:0", "-frames:v", "1",
                    "-update", "1", str(filename)], input=rgb, check=True)
            details.append(dict(kind=kind, index=index, x=x, y=y, w=w, h=h,
                                before=a, after=b, file=filename.name))
    return details


def report(scores, factor, count):
    with scores.open(newline="") as f:
        rows = list(csv.DictReader(f))
    if [int(r["index"]) for r in rows] != [i for i in range(count) if i % factor]:
        raise ValueError("incomplete intermediate frame sequence")
    def mae(column):
        return round(sum(int(r[column]) for r in rows) / (CHANNELS * len(rows)), 5)
    stats = dict(hold=mae("hold"), output=mae("output"), predicted=len(rows),
                 cuts=sum(int(r["cut"]) for r in rows if int(r["index"]) % factor == 1))
    if "baseline" in rows[0]:
        stats["baseline"] = mae("baseline")
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new directory for the player and clips")
    parser.add_argument("--mode", default=43, type=int)
    parser.add_argument("--compare", type=int, help="also render this mode on the same inputs")
    parser.add_argument("--engine", type=Path, default=HERE.parent,
                        help="Neuron+ source tree containing bench/resident (default: this checkout)")
    parser.add_argument("--seconds", type=int, default=4)
    parser.add_argument("--local-copy", action="store_true",
                        help="check and decode one temporary copy of each compressed recording")
    parser.add_argument("--clip", nargs=4, action="append", required=True,
                        metavar=("FACTOR", "FIRST_FRAME", "TITLE", "VIDEO"))
    args = parser.parse_args()
    if args.mode == args.compare:
        parser.error("compare two different modes")
    include = (args.engine / "bench/resident").resolve()
    if not (include / "adaptive/pipeline.h").is_file():
        parser.error("expected a Neuron+ checkout with bench/resident/adaptive/pipeline.h")
    if not 1 <= args.seconds <= 30:
        parser.error("choose 1 to 30 seconds per excerpt")
    count = FPS * args.seconds + 1
    jobs = []
    for factor, start, title, path in args.clip:
        factor, start, src = int(factor), int(start), Path(path).resolve(strict=True)
        if factor not in (2, 3, 4) or start < 0:
            parser.error("use factor 2, 3 or 4 and a zero-based starting frame")
        if not args.local_copy:
            timeline(src, start, count)
        jobs.append((factor, start, title, src, digest(src) if args.local_copy else None))
    args.output.mkdir(parents=True, exist_ok=False)
    clips = []
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "reel"
        sp.run([os.environ.get("CXX", "g++"), "-std=c++17", "-O3", "-I", str(include),
                str(HERE / "reel.cpp"), "-o", str(exe)], check=True)
        for i, (factor, start, title, src, expected) in enumerate(jobs, 1):
            dest = args.output / f"clip-{i}.mp4"
            scores = dest.with_suffix(".csv")
            print(f"{i}/{len(jobs)}  {title}  x{factor}", flush=True)
            with recording(src, expected) as video:
                if expected is not None:
                    timeline(video, start, count)
                encode(video, start, count, exe, args.mode, factor, scores, dest, args.compare)
            stats = report(scores, factor, count)
            if args.compare is not None:
                stats.update(compare=args.compare, details=inspect_details(exe, dest))
            clips.append(dict(title=title, file=dest.name, count=count, first=start,
                              mode=args.mode, factor=factor, **stats))
            print(stats, flush=True)
    (args.output / "clips.js").write_text("const clips = " + json.dumps(clips) + ";\n", encoding="utf-8")
    shutil.copyfile(HERE / "reel.html", args.output / "index.html")
    print(f"Open {args.output / 'index.html'}")


if __name__ == "__main__":
    main()
