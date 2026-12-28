"""Score a ZeroSR readback against the registered reference from real.py.

These recordings have no ground-truth motion. The second error compares
successive frames at fixed screen coordinates. --estimate-motion also
tracks a subset using the reference alone. Keep both separate from the
renderer motion vectors used by score.cpp.
"""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
import readback
import real
from smear import fine


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def luma(rgba):
    r, g, b = (rgba[..., i].astype("f4") for i in range(3))
    return r * 0.25 + g * 0.5 + b * 0.25


def check_host(labels, capture, trace, log, temporal, first, *, stock=False, crop=None):
    """Require one aligned correction per frame, or zero for a stock spatial filter."""
    n = len(labels)
    if stock and temporal:
        raise ValueError("stock controls require an unjittered input")
    if first != 14 or n <= first:
        raise ValueError("host replay must include the predecessor and frame 14")
    rows = [line.split() for line in trace.splitlines()]
    if len(rows) != n or any(len(r) not in (5, 8) for r in rows):
        raise ValueError("incomplete host trace")
    if [r[:2] for r in rows] != [r[:2] for r in labels]:
        raise ValueError("wrong source or phase in host trace")
    prefix = "Grid dispatches or matched responses: "
    counts = [s[len(prefix):] for s in log.splitlines() if s.startswith(prefix)]
    if counts != [str(0 if stock else n)]:
        raise ValueError("expected no corrections" if stock else "expected one correction per input")
    ow, oh = real.crop_size(crop)
    if capture.stat().st_size != n * ow * oh * 4:
        raise ValueError("incomplete host capture")
    locks = [int(row[3]) for row in rows]
    for i, (row, lock) in enumerate(zip(rows, locks, strict=True)):
        if not temporal and lock:
            raise ValueError("unexpected temporal lock")
        if temporal and i >= first - 1:
            if lock < 1 or lock != locks[i - 1] + 1:
                raise ValueError(f"missing host lock at frame {i}")
            if readback.rotation(row):
                raise ValueError(f"incorrect host phase at frame {i}")
    return {"backend": "host-stock" if stock else "host", "locked": locks[-1], "scored": n - first,
            "verified": n - first + 1, "offset": 0}


def estimated_change(reference, shown, first):
    """Follow reference texture where forward and backward flow agree.

    Both arrays start at the audited predecessor (source first - 1).
    Include a digest of the correspondence map and mask to detect a
    change of reference, sampling phase or optical flow implementation.
    """
    import cv2

    if first < 1 or len(reference) < 2 or reference.shape != shown.shape:
        raise ValueError("expected matching frames including a predecessor")
    height, width = reference.shape[1:3]
    if min(width, height) < 64 or max(width, height) > 2048:
        raise ValueError("expected 64 to 2048 pixels per axis")
    grid = np.mgrid[:height, :width].transpose(1, 2, 0)[..., ::-1].astype("f4")

    def flow(a, b):
        model = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)
        return model.calc(a, b, None)

    def sample(pixels, at):
        return cv2.remap(pixels, at, None, cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)

    def blur(y):
        return cv2.GaussianBlur(y, (5, 5), .85)

    digest_map = hashlib.sha256()
    count = tested = 0
    total = 0.
    previous = luma(reference[0])
    last_error = luma(shown[0]) - previous
    for i, (ref, frame) in enumerate(zip(reference[1:], shown[1:], strict=True), first):
        target = luma(ref)
        a, b = np.rint(previous).astype("u1"), np.rint(target).astype("u1")
        # Rotate through the four sites in each 2x2. Always estimate on full frames.
        sites = (slice((i // 2) % 2, None, 2), slice(i % 2, None, 2))
        backward = flow(b, a)[sites]
        at = grid[sites] + backward
        x, y = at[..., 0], at[..., 1]
        valid = (x >= 1) & (y >= 1) & (x < width - 2) & (y < height - 2)
        valid &= np.square(backward + sample(flow(a, b), at)).sum(2) < .75**2
        valid &= np.abs(blur(target)[sites] - sample(blur(previous), at)) < 8.
        # Sample at the exact 1/32-pixel coordinates recorded in the
        # digest. A backend may otherwise interpolate at higher precision.
        coords = np.where(valid[..., None], np.rint(at * 32), 65535).astype("<u2")
        digest_map.update(coords)
        error = luma(frame) - target
        delta = error[sites] - sample(last_error, coords.astype("f4") / 32)
        total += np.square(delta[valid]).sum(dtype="f8")
        count += int(valid.sum())
        tested += valid.size
        last_error, previous = error, target
    if not count:
        raise ValueError("no consistent reference motion")
    return {"opencv": cv2.__version__, "correspondence": digest_map.hexdigest(),
            "accepted": count, "tested": tested, "rms": float(np.sqrt(total / count))}


def score(folder, capture, trace, log, *, npu, temporal, tail=False, first=14, size=None, host=False,
          estimate_motion=False, stock=False):
    if stock and not host:
        raise ValueError("stock controls require a full host trace")
    crop_file = folder / "crop.txt"
    crop = real.parse_crop(crop_file.read_text().strip()) if crop_file.exists() else None
    if crop and not host:
        raise ValueError("cropped recordings require a host replay")
    ow, oh = real.crop_size(crop)
    pixels = ow * oh
    stamp = folder / "size.txt"
    if stamp.exists():
        recorded_size = real.parse_size(stamp.read_text().strip())
        if size is not None and real.dimensions(size) != recorded_size:
            raise ValueError("input size disagrees with the resampled recording")
        size = recorded_size
    w, h = real.dimensions(size, crop)
    labels = folder / "labels.txt"
    source, truth = folder / "in.rgba", folder / "truth.rgba"
    rows = [line.split() for line in labels.read_text().splitlines()]
    if host:
        if npu or tail:
            raise ValueError("host replays cannot use delayed device responses or tails")
        checks = check_host(rows, capture, trace, log, temporal, first, stock=stock, crop=crop)
        n, skip = len(rows), first - 1
    else:
        checks, n, skip = readback.audit(folder, capture, trace, log, temporal, npu, tail, first, pixels)
    for i, (source_id, phase, x, y) in enumerate(rows):
        offset = real.JITTER[i % 4] if temporal else (0, 0)
        if int(source_id) != i or int(phase) != i % 4 or (float(x), float(y)) != offset:
            raise ValueError(f"incorrect registered offset at frame {i}")
    if source.stat().st_size != n * 4 * w * h or truth.stat().st_size != n * 4 * pixels:
        raise ValueError("incomplete recording or reference")
    reference = np.memmap(truth, "u1", "r").reshape(n, oh, ow, 4)
    shown = np.memmap(capture, "u1", "r").reshape(-1, oh, ow, 4)[skip:]
    errors, changes = [], []
    energy = aligned = 0.0
    output = hashlib.sha256()
    previous = None
    # Include the predecessor in the digest. Only subsequent pairs of
    # errors contribute to the RMS values. The last one needs the NPU drain.
    for ref, picture in zip(reference[first - 1 :], shown, strict=True):
        output.update(picture)
        target, current = luma(ref), luma(picture)
        error = current - target
        if previous is not None:
            errors.append(np.square(error).mean(dtype="f8"))
            changes.append(np.square(error - previous).mean(dtype="f8"))
            detail = fine(target)
            energy += (detail * detail).sum(dtype="f8")
            aligned += (detail * fine(current)).sum(dtype="f8")
        previous = error
    result = {
        "checks": checks,
        "input": digest(source),
        "labels": digest(labels),
        "truth": digest(truth),
        "output": output.hexdigest(),
        "image_rms": float(np.sqrt(np.mean(errors))),
        "change_rms": float(np.sqrt(np.mean(changes))),
        "detail": float(aligned / energy) if energy else None,
    }
    if estimate_motion:
        result["estimated_motion"] = estimated_change(reference[first - 1:], shown, first)
    if crop:
        result["crop"] = [ow, oh]
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("folder", "capture", "stdout", "stderr"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--temporal", action="store_true")
    parser.add_argument("--size", type=real.parse_size, metavar="WxH")
    parser.add_argument("--host", action="store_true", help="full host trace, no live worker or drain")
    parser.add_argument("--stock", action="store_true", help="require zero Grid dispatches with --host")
    parser.add_argument("--estimate-motion", action="store_true", help="reference-only DIS diagnostic (OpenCV)")
    parser.add_argument("--npu", action="store_true")
    parser.add_argument("--tail", action="store_true", help="pulled only source frames 13 through the end")
    args = parser.parse_args()
    if args.estimate_motion:
        import cv2
        cv2.setNumThreads(1)
        cv2.ocl.setUseOpenCL(False)
    result = score(
        args.folder, args.capture, args.stdout.read_text(), args.stderr.read_text(),
        npu=args.npu, temporal=args.temporal, tail=args.tail, size=args.size, host=args.host,
        estimate_motion=args.estimate_motion, stock=args.stock,
    )
    print(json.dumps(result, indent=2))
