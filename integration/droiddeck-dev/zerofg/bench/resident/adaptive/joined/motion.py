"""Independent 1080p RGBA8 motion control. Supply 2N+1 real images in display order."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from replay import H, W, check, interpolate, sha


def compare(a, b, truth):
    # Score RGB only. Count each pixel once even for multichannel errors.
    x = np.abs(a[..., :3].astype("i2") - truth[..., :3])
    y = np.abs(b[..., :3].astype("i2") - truth[..., :3])
    old = (x >= 64).any(axis=-1)
    new = (y >= 64).any(axis=-1)
    change = y.sum(axis=-1, dtype="i4") - x.sum(axis=-1, dtype="i4")
    h = change.shape[0]//32*32
    patch = change[:h].reshape(h//32, 32, -1, 32).mean(axis=(1, 3))/3
    return dict(base=float(x.mean()), trial=float(y.mean()), severe=int(old.sum()),
                introduced=int((new & ~old).sum()), fixed=int((old & ~new).sum()),
                improved=int((change < 0).sum()), worse=int((change > 0).sum()),
                worst_patch_delta=float(patch.max()), best_patch_delta=float(patch.min()))


def audit(exe, images, pairs):
    rows = []
    for start in range(0, pairs, 4):
        n = min(4, pairs-start)
        real = np.ascontiguousarray(images[start*2:(start+n)*2+1:2])
        a = interpolate(exe, "70", real)
        b = interpolate(exe, "70-edge", real)
        for i in range(n):
            ref = images[2*(i+start)+1]
            rows.append(compare(a[i], b[i], ref))
    return rows


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("renderer", type=Path)
    p.add_argument("clip", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--pairs", type=int, default=31)
    args = p.parse_args()
    check(0 < args.pairs <= 512 and not args.out.exists(), "need fresh report and 1..512 pairs")
    data = np.memmap(args.clip, mode="r", dtype="u1").reshape(-1, H, W, 4)
    check(len(data) >= 2*args.pairs+1, "short control")
    data = data[:2*args.pairs+1]
    check(all(not np.array_equal(a, b) for a, b in zip(data, data[1:])), "duplicated frames")
    rows = audit(args.renderer.resolve(), data, args.pairs)
    with args.out.open("x", encoding="utf8") as f:
        json.dump(dict(input_sha256=hashlib.sha256(data).hexdigest(), renderer=sha(args.renderer),
                       pairs=rows), f, allow_nan=False, indent=2)
    print("mean RGB MAE", *(np.mean([r[k] for r in rows]) for k in ("base", "trial")))
    print("total pixels", {k: sum(r[k] for r in rows) for k in ("improved", "worse", "fixed", "introduced")})


if __name__ == "__main__":
    main()
