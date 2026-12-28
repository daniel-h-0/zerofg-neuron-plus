"""Pair a missing spatial correction with the original base on the same draw.

Complete replies and every temporal schedule were replayed too. Identical
rows are stored once, in replies-26.json. Input measures and exposure
times come from the bound recordings, motion and resize manifests.
"""

import argparse
import json
import math
import sys
from pathlib import Path
from statistics import fmean

import replies
import reply_pairs as rp
from recording_pairs import _hashes

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "spatial"))
try:
    import ownership_pairs
finally:
    sys.path.pop(0)

DEFAULT = ROOT / "measurements/evidence/temporal/missed-26.json"
GAME_MASKS = ("none", "half", "eight")


def check_fit(fit):
    """Check the regularized normal equations using only the recorded moments."""
    a, b = fit["moments"]
    z = fit["coefficients"]
    if (
        len(z) != 7
        or len(fit["terms"]) != len(z)
        or len(a) != 10
        or len(b) != 10
        or any(len(row) != 10 for row in a + b)
        or not all(math.isfinite(v) for row in a + b for v in row)
    ):
        raise ValueError("invalid fit dimensions or moments")
    _hashes(fit["model"])
    for i, (u, v) in enumerate(zip(a[:7], b[:7], strict=True)):
        row = [x + fit["pair"] * y for x, y in zip(u, v, strict=True)]
        truth = fit["truth"]
        weights = [*z, -0.12, truth - 0.88, -truth]
        residual = sum(x * w for x, w in zip(row, weights, strict=True))
        residual += (0.00035 * row[i] + 1e-11) * z[i]
        if not math.isclose(residual, 0, abs_tol=1e-12):
            raise ValueError("coefficients do not solve recorded system")


def pairs(data, folder):
    for name in ("replies-26.json", "recordings-26.json", "holds-after.json"):
        if replies.sha(folder / name) != data["files"][name]:
            raise ValueError("control digest mismatch")
    _hashes(data["chain"], *data["files"].values(), *data["delayed"].values())
    check_fit(data["fit"])
    before, _ = rp.load(folder / "replies-26.json")
    changes = {}
    for ref, raw in zip(before["cases"], data["raw"], strict=True):
        old = ref["tests"]["raw"]["results"]
        if set(raw) != set(rp.ORDER) - {"all"}:
            raise ValueError("missing or unexpected spatial schedule")
        for key, new in raw.items():
            _hashes(new[-1])
            if len(new) != 5 or not math.isfinite(new[2]):
                raise ValueError("malformed spatial score")
            changes.setdefault(("cameras", key), []).append((old[key][:2], new[:2]))

    archive = json.loads((folder / "recordings-26.json").read_bytes())
    clips = [r for r in archive["cases"] if r["group"] == "sweep"]
    order = list(dict.fromkeys(c["clip"] for c in clips))
    masks = []
    for ref, game in zip(clips, data["games"], strict=True):
        clip = ref["clip"]
        if (game["clip"], game["size"]) != (clip, ref["size"]):
            raise ValueError("recording or size mismatch")
        n = archive["clips"][clip]["frames"]
        masks.append({k: replies.mask(k, order.index(clip), n) for k in GAME_MASKS})
        if any(set(game[k]) != set(GAME_MASKS) for k in ("plain", "edge")):
            raise ValueError("incomplete recording")
        for key in GAME_MASKS:
            # Games store unaligned frame change before the matched motion
            # score. Use only the third figure for motion here.
            old, new = (game[k][key] for k in ("plain", "edge"))
            for row in (old, new):
                _hashes(row[-1])
                if len(row) != 4 or not math.isfinite(row[1]):
                    raise ValueError("malformed game score")
            pair = (old[:3:2], new[:3:2])
            changes.setdefault(("recordings", key), []).append(pair)
            title = "Skyrim" if clip.startswith("sky") else "AC7"
            changes.setdefault((title, key), []).append(pair)
    if rp.digest(masks) != data["masks"]:
        raise ValueError("wrong schedule for recordings")

    holds = json.loads((folder / "holds-after.json").read_bytes())
    if any(holds["binaries"][k] != data["delayed"][k] for k in ("render", "score")):
        raise ValueError("wrong resize renderer or scorer")
    _, controls = ownership_pairs.index(holds, ("npu", "temporal", "gpu"))
    for scene, sizes, hold, digest, image, motion, detail in data["holds"]:
        _hashes(digest)
        key = (scene, sizes, hold)
        if key not in controls or not math.isfinite(detail):
            raise ValueError("duplicate or unregistered hold")
        old = controls.pop(key)["npu"]
        changes.setdefault(("resizes", "short"), []).append(
            (old["values"][:2], [image, motion])
        )
    if controls:
        raise ValueError("missing short hold")
    for comparisons in changes.values():
        for a, b in comparisons:
            if not all(math.isfinite(v) and v > 0 for v in a + b):
                raise ValueError("invalid replay error")
    return changes


def summary(rows):
    means, wins = [], []
    for i in range(2):
        delta = [100 * (new[i] / old[i] - 1) for old, new in rows]
        means.append(fmean(delta))
        wins.append(sum(x < 0 for x in delta))
    return len(rows), means, wins


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("path", nargs="?", type=Path, default=DEFAULT)
    args = p.parse_args()
    rows = pairs(json.loads(args.path.read_bytes()), args.path.parent)
    print("set schedule pairs image% motion% lower-image lower-motion")
    for key, comparisons in rows.items():
        count, (x, y), lower = summary(comparisons)
        print(*key, count, f"{x:+.2f} {y:+.2f}", *lower)


if __name__ == "__main__":
    main()
