#!/usr/bin/env python3
"""Check offscreen scaler geometry and source identity. No device access."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

import cadence


# Input and output in pixels. Indices also identify the readbacks in thor-geometry.json.
SIZES = (
    (64, 64, 255, 257), (320, 180, 1920, 1080),
    (479, 270, 1920, 1080), (480, 270, 1920, 1080), (481, 270, 1920, 1080),
    (960, 720, 1440, 1080), (1024, 768, 1440, 1080), (1280, 800, 1728, 1080),
    (1137, 639, 1601, 901), (960, 1080, 1920, 1080), (1920, 540, 1920, 1080),
    (1919, 1080, 1920, 1080), (1920, 1079, 1920, 1080),
    (721, 1281, 1080, 1920), (1440, 810, 2048, 1152), (1365, 767, 1920, 1079),
)
FLAT = (37, 83, 117)


def pattern(w, h):
    """Fine diagonals, asymmetric colour ramps and one flat corner."""
    x, y = np.arange(w, dtype=np.int32)[None, :], np.arange(h, dtype=np.int32)[:, None]
    image = np.full((h, w, 4), 255, np.uint8)
    ax, ay = x*512//w, y*512//h
    image[:, :, 0] = 32 + ((3*ax+ay) % 192)
    image[:, :, 1] = 40 + (((ax//16) ^ (ay//13)) & 1)*151
    image[:, :, 2] = 40 + ((x*7-3*y) % 176)
    image[(x*19+y*11) % 347 < 9, :3] = [233, 229, 242]
    image[(ax < 50) & (ay < 50), :3] = FLAT
    return image


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def host(chain, ref, folder, size, gpu=0):
    """Compare DroidDeck mode 9 to the GPU profile. Also render the quantized reference."""
    from qualify import luma, run

    w, h, ow, oh = size
    source = pattern(w, h)
    source.tofile(folder/"in")
    (folder/"labels").write_text("0 0 0 0\n")
    with (folder/"knots").open("wb") as stream:
        subprocess.run([ref, str(w), str(h), str(ow), str(oh), "0"],
                       input=luma(source).tobytes(), stdout=stream, check=True)
    for mode, options in (("gpu", [f"stock=9:{gpu}"]), ("profile", ["grid=any", f"sharp={gpu / 100:.2f}"]),
                          ("npu", ["knots=knots", "sharp=0"]),
                          ("base", ["grid=any", "sharp=0", "grid_strength=0"])):
        trace = run([chain, "in", "labels", mode, f"size={w}x{h}", f"out={ow}x{oh}",
                     "temporal=0", *options], folder)
        count = int(mode != "gpu")  # The normal menu bypasses the compositor counter.
        if (folder/mode).stat().st_size != ow*oh*4 or (
                f"Grid dispatches or matched responses: {count}" not in trace.stderr.splitlines()):
            raise ValueError(f"{size}: incomplete {mode} replay")
        if mode == "npu" and "Replayed 1 aligned knot frames." not in trace.stderr:
            raise ValueError("no reference response")
    results = [digest(folder/k) for k in ("gpu", "npu", "base")]
    if results[0] != digest(folder/"profile") or len(set(results)) != 3:
        raise ValueError(f"{size}: GPU paths disagree or correction is missing")


def check_route(route, out, err, gpu=0):
    frames = cadence.Frames(out, err, 20)
    if any(frames.slots):
        raise ValueError("the same picture must be used for all 20 inputs")
    if route == "npu":
        if ("grid=npu-knots " not in err or "sharp=0.00 " not in err or
                "imported packet=1" not in err or frames.matched(err)[-2:] != [18, 19]):
            raise ValueError("need imported, matched NPU responses on both final inputs")
    elif (route != "gpu" or f"scaling=ZeroSR {gpu}%" not in err or "answer " in err or any(frames.draws)):
        raise ValueError(f"expected the GPU display filter at {gpu}%")


def measure(path, folder, route, size):
    w, h, ow, oh = size
    image = np.fromfile(path, "u1").reshape(oh, ow, 4)
    if not np.all(image[..., 3] == 255):
        raise ValueError("incomplete output")
    rgb = image[..., :3].astype("i2")
    flat = rgb[:max(1, oh//18), :max(1, ow//18)]

    def error(method):
        return np.abs(rgb - np.fromfile(folder/method, "u1").reshape(oh, ow, 4)[..., :3])

    def rms(delta):
        return round(float(np.mean(np.square(delta, dtype=np.float64))**.5), 5)

    diff = error(route)
    return dict(input=[w, h], output=[ow, oh], source=digest(folder/"in"),
                pixels=digest(path), host=digest(folder/route), rgb_rms=rms(diff),
                p99=int(np.percentile(diff, 99, method="higher")), peak=int(diff.max()),
                base_rms=rms(error("base")), flat_max=int(np.abs(flat-FLAT).max()))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("chain", type=Path)
    p.add_argument("reference", type=Path)
    group = p.add_mutually_exclusive_group(required=True)
    group.add_argument("--prepare", type=Path, help="create the inputs in a new directory")
    group.add_argument("--check", type=Path, help="compare saved device outputs and logs to host replays")
    p.add_argument("--gpu", type=int, default=0, help="display filter and profile sharpening in percent")
    args = p.parse_args()
    if not 0 <= args.gpu <= 100:
        p.error("expected 0..100 percent")
    if args.prepare:
        args.prepare.mkdir(parents=True)
        (args.prepare/"labels").write_text("".join(f"{i} 0 0 0\n" for i in range(20)))
    results = {}
    for index, size in enumerate(SIZES):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            host(args.chain.resolve(), args.reference.resolve(), folder, size, args.gpu)
            name = f"probe{index}"
            if args.prepare:
                (args.prepare/name).write_bytes((folder/"in").read_bytes())
                w, h, ow, oh = size
                print(name, f"size={w}x{h}", f"out={ow}x{oh}")
                continue
            for route in ("gpu", "npu"):
                key = name + "_" + route
                prefix = args.check/key
                check_route(route, prefix.with_suffix(".out").read_text(), prefix.with_suffix(".err").read_text(), args.gpu)
                results[key] = measure(prefix.with_suffix(".bin"), folder, route, size)
    if args.check:
        sha = dict(chain_host=digest(args.chain), reference=digest(args.reference))
        print(json.dumps(dict(sha256=sha, gpu=args.gpu, checks=results), indent=1))


if __name__ == "__main__":
    main()
