"""Replay an original Zero Lab 13 specialist using the release quantization.

Pass the zerosr15 or zerosr20 directory under the release's htp_models.
Read one BT.709 luma byte per input pixel. Emit one residual byte per
output pixel in scanline order for chain_replay residuals= or acc_residuals=.
"""

import argparse
import hashlib
import os
import sys
from pathlib import Path

import numpy as np

# The serialized coefficients are authoritative. Regenerating quant.txt
# from the same floating weights can round calibration peaks differently.
RELEASE = {
    (1280, 720): (
        "6be603d3ce4cd8a5e281f1e314bc750156d1c0f346665de54dd4bd6c87a859ac",
        "1e9b1910645308f20dbf989aa312fb70eaf4d3371458a96ef1be4dce570c67ac",
    ),
    (960, 540): (
        "26adc051266fba5d2b811ccc4f0c96202c02f944f11fcc9eac4f2efe18d6b5de",
        "d33900cd27f3bc48355ca01697a2bc8c9444201714586513affcc7541c9bea02",
    ),
}


def plan(folder):
    files = (folder / "plan.txt", folder / "quant.txt")
    pair = tuple(hashlib.sha256(f.read_bytes()).hexdigest() for f in files)
    size = next((k for k, v in RELEASE.items() if pair == v), None)
    if size is None:
        raise ValueError("expected a paired Lab 13 specialist plan and quantization")
    saved = sys.path.copy()
    try:
        sys.path.insert(
            0, str(os.environ.get("ZEROSR_ROOT", Path(__file__).resolve().parents[5] / "ZeroSR"))
        )
        from networks import quantize
    finally:
        sys.path[:] = saved
    q, ops = quantize.sim.Q8.read(files[1], files[0])
    return size, quantize, q, ops


def replay(info, source, dest):
    (w, h), model, q, ops = info
    count = 0
    while frame := source.read(w * h):
        if len(frame) != w * h:
            raise ValueError("incomplete luma picture")
        y = np.frombuffer(frame, dtype=np.uint8).reshape(1, h, w)
        out = model.unfold(model.infer(model.fold(y), q, ops, padding="edge"))
        if out.shape != (1, 1080, 1920) or out.dtype != np.uint8:
            raise ValueError("unexpected residual shape")
        dest.write(out.tobytes())
        count += 1
    if not count:
        raise ValueError("empty luma input")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    replay(plan(args.folder), sys.stdin.buffer, sys.stdout.buffer)


if __name__ == "__main__":
    main()
