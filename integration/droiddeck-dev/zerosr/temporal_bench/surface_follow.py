"""Recheck the R3 problem locations and all tiles with a new jitter filter.

The gallery must contain lossless replays of Full, R3 and the candidate.
All masks and selections come from the original archive or the previous
measurements. No candidate pixel participates in the choice of location.
"""

import argparse
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import camera_pairs as camera
import numpy as np
import surface_local as local
import surface_pairs
import surface_tiles as tiles

ROUTES = ("jitter-gpu", "jitter-npu")
PROFILES = ("jitter-full", *ROUTES, *("after-" + r for r in ROUTES))


def replay(row, info, bursts, frames, candidate):
    name, size = row["clip"], row["size"]
    w, h = map(int, size.split("x"))
    groups, inside = local.selection(row, info, bursts)
    select = groups.any(0)
    full = groups[:, select]
    scores = {}
    for profile in PROFILES:
        new = profile.startswith("after-")
        if new:
            source = profile.replace("after-jitter-", f"jitter-{candidate}-")
        else:
            source = profile if profile == "jitter-full" else "after-" + profile
        result = tiles.observations(
            local.images(frames / name / size, source), groups, (w, h)
        )
        if not new:
            local.check_scores(result, full, row["totals"][source])
        scores[profile] = result
    return (
        name,
        full,
        inside[:, select],
        np.argwhere(select)[:, ::-1] * tiles.TILE,
        scores,
    )


def revisit(rows, original):
    """Score every worst R3 vs Full tile under the wider source mask."""
    by_clip = {row[0]: row for row in rows}
    result = {}
    for group, field in local.PROBES:
        key = f"surround-{group}-{field}"
        result[key] = {}
        for route in ROUTES:
            worst = original[key]["pairs"][route + "/jitter-full"]["largest_delta"]
            name, xy = worst["clip"], worst["xy"]
            _, _, selected, coords, scores = by_clip[name]
            hit = np.flatnonzero(np.all(coords == xy, axis=1))
            if len(hit) != 1 or not selected[tiles.GROUPS.index(group), hit[0]]:
                raise ValueError("missing prior location")
            metrics = {
                k: np.sqrt(scores[k][hit[0]]).round(6).tolist()
                for k in ("jitter-full", route, "after-" + route)
            }
            i = tiles.FIELDS.index(field)
            if [metrics[a][i] for a in ("jitter-full", route)] != worst["rms"]:
                raise ValueError("unexpected prior scores")
            result[key][route] = {"clip": name, "xy": xy, "metrics": metrics}
    return result


def summarize(rows, original):
    report = local.summarize(rows, ROUTES)
    for key, item in report.items():
        prior = original[key]
        if (item["count"], item["clips"]) != (prior["count"], prior["clips"]):
            raise ValueError("source selection changed")
        for route in ROUTES:
            full = route + "/jitter-full"
            old = prior["pairs"][full]["rms"]
            new = item["pairs"][full]["rms"]
            diff = item["pairs"][route + "/" + route]["rms"]
            if old[0] != new[0] or diff != [old[1], new[1]]:
                raise ValueError("mismatched tile energy")
    return {"surface": report, "worst_before": revisit(rows, original)}


def regions(items, root, version):
    """Return scores on the two reported locations at their original positions."""
    from PIL import Image

    results = []
    for shot in items:
        result = {k: shot[k] for k in ("clip", "size", "box")}
        result["scores"] = {}
        for arm in ROUTES:
            name = arm.replace("jitter-", f"jitter-{version}-")
            folder = root / shot["clip"] / shot["size"] / name
            crops = []
            for frame in range(15, 23):
                with Image.open(folder / f"{frame}.webp") as image:
                    if image.size != (1920, 1080):
                        raise ValueError("unexpected output dimensions")
                    crops.append(np.asarray(image.crop(shot["box"]).convert("RGB")))
            result["scores"][arm] = np.round(tiles.inspection(crops), 6).tolist()
        results.append(result)
    return results


def media(rows, root, version):
    """Bind every compressed frame, in control order, to the tile measurements."""
    h = hashlib.sha256()
    for row in rows:
        for arm in ROUTES:
            name = arm.replace("jitter-", f"jitter-{version}-")
            folder = root / row["clip"] / row["size"] / name
            for frame in range(15, 23):
                h.update(
                    hashlib.sha256((folder / f"{frame}.webp").read_bytes()).digest()
                )
    return h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bursts", type=Path)
    parser.add_argument("frames", type=Path)
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--candidate", default="r5")
    args = parser.parse_args()
    previous = camera.EVIDENCE / "surface-local-27.json"
    original = json.loads(previous.read_bytes())
    path = camera.EVIDENCE / "placement-26.json"
    if hashlib.sha256(path.read_bytes()).hexdigest() != original["placement"]:
        raise ValueError("unexpected R3 report")
    parent = surface_pairs.load(path)[0]
    inputs = json.loads((path.parent / "camera-26.json").read_bytes())["inputs"]

    def one(row):
        return replay(
            row, inputs[row["clip"]], args.bursts, args.frames, args.candidate
        )

    output = {}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for size in camera.SIZES:
            cases = [r for r in parent["camera"] if r["size"] == size]
            output[size] = summarize(
                list(pool.map(one, cases)), original["sizes"][size]
            )
    result = {
        "baseline": hashlib.sha256(previous.read_bytes()).hexdigest(),
        "sizes": output,
        "regions": regions(parent["regions"], args.frames, args.candidate),
        "media": media(parent["camera"], args.frames, args.candidate),
    }
    print(json.dumps(result, allow_nan=False, sort_keys=True, separators=(",", ":")))


if __name__ == "__main__":
    main()
