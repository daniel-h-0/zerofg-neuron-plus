#!/usr/bin/env python3
"""Measure reconstruction and overshoot on steps, wires and lettering at fixed output size."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

OUTPUT = (480, 288)
SIZES = [(160, 96), (239, 144), (240, 144), (241, 144), (296, 177), (319, 192),
         (320, 192), (321, 192), (360, 216), (432, 260), (479, 287)]
LOW, HIGH = 45, 210
INK = [
    "111111 111111 111110 011110",
    "000001 100000 100001 100001",
    "000010 100000 100001 100001",
    "000100 111110 111110 100001",
    "001000 100000 101000 100001",
    "010000 100000 100100 100001",
    "100000 100000 100010 100001",
    "111111 111111 100001 011110",
]
FONT = np.array([[c == "1" for c in row] for row in INK])


def picture(w, h, samples):
    """Sample the same ink geometry at samples × samples positions per pixel."""
    ow, oh = OUTPUT
    total = np.zeros((h, w), np.int32)
    offsets = (np.arange(samples)+.5)/samples
    for dy in offsets:
        y = (np.arange(h)[:, None]+dy)*(oh/h)
        row = (y//72).astype(int)
        for dx in offsets:
            x = (np.arange(w)[None, :]+dx)*(ow/w)
            # Vary subpixel placement between repeats of the same pattern.
            z = x+np.floor(y/18)*.137
            px = np.floor((x + (y//36)*.689)%58/2).astype(int)-1
            py = np.floor((y%36-10.)/2).astype(int)
            text = ((px >= 0) & (px < 27) & (py >= 0) & (py < 8)
                    & FONT[py.clip(0, 7), px.clip(0, 26)])
            total += np.select((row == 0, row == 1, row == 2),
                               (z%39.8 < 19.9, z%15.6 < 2., (x+.394*y)%16.4 < 1.7), default=text)
    return np.rint(LOW+(HIGH-LOW)*total/(samples*samples)).astype("u1")


def measure(image, truth):
    # Exclude transitions between bands and between rows of offset steps.
    y, x = np.indices(image.shape)
    keep = ((x >= 8) & (x < image.shape[1]-8) & (y%72 >= 8) & (y%72 < 64)
            & ((y >= 144) | ((y%18 >= 5) & (y%18 < 13))))
    values = {}
    for i, region in enumerate(["step", "hairline", "diagonal", "type"]):
        good = keep & (y//72 == i)
        a, b = image[good].astype("f8"), truth[good].astype("f8")
        halo = np.maximum(0, np.maximum(a-HIGH, LOW-a))
        values[region] = [round(float(v), 4) for v in
                          (np.mean((a-b)**2)**.5, halo.max(), np.percentile(halo, 99))]
    return values


def probe(chain, source, params, truth, reference=None):
    ow, oh = OUTPUT
    h, w = source.shape
    rgba = np.full((h, w, 4), 255, "u1")
    rgba[:, :, :3] = source[..., None]
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        rgba.tofile(d/"low")
        (d/"labels").write_text("0 0 0 0\n")
        if reference:
            with (d/"knots").open("wb") as out:
                subprocess.run([reference, str(w), str(h), str(ow), str(oh), "0"],
                               input=source.tobytes(), stdout=out, check=True)
        command = [chain, "low", "labels", "high", f"size={w}x{h}", f"out={ow}x{oh}", "temporal=0", *params]
        result = subprocess.run(command, cwd=d, check=True, capture_output=True, text=True)
        if reference and "Replayed 1 aligned knot frames." not in result.stderr:
            raise ValueError("missing NPU response")
        expected = int(reference is not None or "grid=any" in params)
        if f"Grid dispatches or matched responses: {expected}" not in result.stderr.splitlines():
            raise ValueError("unexpected correction coverage")
        rendered = np.fromfile(d/"high", "u1").reshape(oh, ow, 4)
        return measure(rendered[..., 0], truth)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("chain", type=Path)
    p.add_argument("--previous", type=Path)
    p.add_argument("--reference", type=Path)
    p.add_argument("--gpu", type=int, default=0)
    a = p.parse_args()
    if not 0 <= a.gpu <= 100:
        p.error("use a GPU sharpness percentage from 0 to 100")
    chain = a.chain.resolve()
    arms = {"plain": (chain, ["grid=off"]), "fsr20": (chain, ["stock=4:20"]),
            "fsr75": (chain, ["stock=4:75"]), "gpu": (chain, ["grid=any", f"sharp={a.gpu/100:.2f}"])}
    if a.previous:
        arms["previous"] = (a.previous.resolve(), ["grid=any", "sharp=0.20"])
    if a.reference:
        arms["npu"] = (chain, ["knots=knots", "sharp=0"], a.reference.resolve())
    truth = picture(*OUTPUT, 12)
    scores = {}
    for w, h in SIZES:
        for kind, samples in (("raw", 1), ("aa", 4)):
            source = picture(w, h, samples)
            scores[f"{w}x{h}-{kind}"] = {
                name: probe(exe, source, params, truth, *extra)
                for name, (exe, params, *extra) in arms.items()}
    print(json.dumps(dict(gpu=a.gpu, levels=[LOW, HIGH], fields=["rms", "peak", "p99"], scores=scores),
                     allow_nan=False, separators=(",", ":")))


if __name__ == "__main__":
    main()
