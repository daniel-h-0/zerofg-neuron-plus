"""Rebuild the small missing-picture trials, including the post-fit set."""

import hashlib
import json
import os
import sys
import tempfile
from pathlib import Path

import natural_motion as pan
import numpy as np

SIZE = (384, 288)
PILOT = (
    (0.5, 0),
    (0.75, 0),
    (-1, 0),
    (0, -0.75),
    (-1.25, 0.5),
    (1.5, 0),
    (0.5, -0.5),
    (0, 1),
)
EXTRA = (
    (-0.5, 0.25),
    (0, 0.5),
    (-0.75, 0),
    (1, 0.5),
    (0.25, -0.75),
    (-1.5, 0),
    (0.5, -0.5),
    (0.75, 0.25),
)


def schedule(i, extra):
    if i not in range(16 if extra else 32):
        raise ValueError("unknown clip")
    if extra:
        at = 24 + (i + i // 8) % 3
        loss = 1 + (i + i // 8) % 2
    else:
        at = 22 + (i + i // 8) % 4
        loss = 1 + int(i >= 16)
    return [t + loss * (t >= at) for t in range(32)]


def tile_order():
    order = np.random.default_rng(8007197).permutation(9354)
    ids = np.r_[order[:2880], order[3456:]]
    np.random.default_rng(108755).shuffle(ids)
    ids = ids[384:]
    np.random.default_rng(10877054).shuffle(ids)
    return ids.reshape(-1)[: (len(ids) // 12) * 12].reshape(-1, 12)


def info(i, extra):
    schedule(i, extra)
    return {
        "index": i,
        "size": [256, 192],
        "step": list((EXTRA if extra else PILOT)[i % 8]),
        "foot": 1.0 if i // 8 % 2 else -1.0,
        "route": "worker",
        "ids": tile_order()[(460 if extra else 420) + i].tolist(),
    }


def load(bank):
    sys.path.insert(
        0,
        str(
            os.environ.get(
                "ZEROSR_ROOT", Path(__file__).resolve().parents[5] / "ZeroSR"
            )
        ),
    )
    try:
        from networks import sintel
    finally:
        sys.path.pop(0)
    if (
        sintel.SPLITS["train"][3]
        != "893c2bbbd1b2373daa043bc9a3fa7eb5db05f6776a8fa702a93cbead8dc65702"
    ):
        raise ValueError("unexpected bank")
    return sintel.load(bank, "train")


def positions(offset, step):
    return np.maximum(0, np.asarray(offset) - pan.STATIC + 1)[:, None] * np.asarray(
        step
    )


def tiles(y, position):
    # Trim 28 pixels on all sides of each 96x96 source patch.
    x0, y0 = position
    if max(abs(x0), abs(y0)) > 28:
        raise ValueError("trajectory outside margin")
    return np.stack(
        [
            y[28 + j * 96 + y0 : 68 + j * 96 + y0, 28 + i * 96 + x0 : 68 + i * 96 + x0]
            for j in range(3)
            for i in range(4)
        ]
    )


def wrong(phase, offset):
    if len(phase) != len(offset) - 7 or set(phase) - set("0123"):
        raise ValueError("incomplete vote stream")
    return [t for t, p in enumerate(phase, 7) if int(p) != (offset[t] - t) % 4]


def trajectory(i, extra, stop):
    scene = info(i, extra or stop)
    if stop:
        # Same sheet and speed as the extra test. Freeze the camera
        # after six steps while the jitter and ledger keep advancing.
        offset = list(range(32))
        xy = positions(np.minimum(offset, 25), scene["step"])
        return scene, offset, 26, xy
    offset = schedule(i, extra)
    start = next(t for t, n in enumerate(offset) if n != t)
    return scene, offset, start, positions(offset, scene["step"])


def replay(imgs, worker, arms, i, extra, *, stop=False):
    return replay_schedule(
        imgs, worker, arms, "stop" if stop else "skip", trajectory(i, extra, stop)
    )


def prefixes(path, size, checks):
    """Hash the entire received stream through each requested picture."""
    if any(type(i) is not int or i not in range(pan.FRAMES) for i in checks):
        raise ValueError("bad prefix boundary")
    if list(checks) != sorted(set(checks)) or not checks:
        raise ValueError("expected increasing prefix boundaries")
    width, height = size
    stride = width * height * 4
    if path.stat().st_size != stride * pan.FRAMES:
        raise ValueError("wrong number of complete frames")
    state = hashlib.sha256()
    parts = []
    first = 0
    with path.open("rb") as stream:
        for stop in checks:
            n = stride * (stop + 1 - first)
            block = stream.read(n)
            if len(block) != n:
                raise ValueError("short read")
            state.update(block)
            parts.append(state.hexdigest())
            first = stop + 1
    return parts


def replay_schedule(imgs, worker, arms, event, motion, *, checks=()):
    scene, offset, start, xy = motion
    source = (
        imgs[scene["ids"], 0]
        .reshape(3, 4, 192, 192)
        .transpose(0, 2, 1, 3)
        .reshape(576, 768)
    )
    pos = np.floor(xy[start:]).astype(int)
    target = np.stack(
        [
            tiles(pan.sample(source, 2, 2, 2 * x, 2 * y), off)
            for (x, y), off in zip(xy[start:], pos, strict=True)
        ]
    ).astype("f4")
    results = {}
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        inputs = pan.paint(
            source,
            scene["index"],
            3,
            scene["foot"] > 0,
            True,
            path,
            worker,
            trajectory=xy,
            pictures=offset,
            resolution=SIZE,
        )
        evidence = {}
        if checks:
            evidence["through"] = {
                key: prefixes(path / key, scene["size"], checks)
                for key in ("input", "replies")
            }
            evidence["frames"] = list(checks)
        for name, (exe, route) in arms.items():
            out = path / "output"
            out.unlink(missing_ok=True)
            phase = pan.run(exe, path, 3, True, route, resolution=SIZE)
            y = np.memmap(out, "u1", "r", shape=(32, 288, 384, 4))
            drawn = np.stack(
                [
                    tiles(frame[..., :3], off)
                    for frame, off in zip(y[start:], pos, strict=True)
                ]
            ).astype("f4") @ np.array([0.25, 0.5, 0.25], "f4")
            ms = ((drawn - target) ** 2).mean(axis=(1, 2, 3), dtype="f8")
            results[name] = {
                "phase": phase,
                "wrong": wrong(phase, offset),
                "picture": pan.digest(out),
                "ms": ms.tolist(),
            }
            if checks:
                results[name]["through"] = prefixes(out, SIZE, checks)
    return {
        **evidence,
        "info": scene,
        "event": event,
        "offset": offset,
        "inputs": inputs,
        "results": results,
    }


if __name__ == "__main__":
    import argparse

    p = argparse.ArgumentParser(description=__doc__)
    for key in ("bank", "worker", "full", "balanced", "glide", "output"):
        p.add_argument(key, type=Path)
    p.add_argument("--index", type=int, required=True)
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--extra", action="store_true")
    mode.add_argument("--stop", action="store_true")
    a = p.parse_args()
    arms = {
        "full": (a.full, "full"),
        "balanced_worker": (a.balanced, "worker"),
        "glide_worker": (a.glide, "worker"),
        "glide_gpu": (a.glide, "gpu"),
    }
    row = replay(load(a.bank), a.worker, arms, a.index, a.extra, stop=a.stop)
    with a.output.open("x") as f:
        json.dump(row, f, allow_nan=False)
