"""Check the recorded 720p input clips at the original 1080p output.

Replay 23 frames of each clip. Score eight moving pictures against the
next camera sample and against the texture and phase tests defined on
the input itself. No high resolution reference is available. The two
inspection rectangles were chosen after looking at the old gallery.
Only the numerical record is distributed. The raw clips stay private.
"""

import argparse
import re
import subprocess
import tempfile
from pathlib import Path

import numpy as np

import camera_pairs as pairs
import camera_samples as samples
import kestrel_results as audit
import natural_motion as pan
import surface_local as local
import surface_pairs
import surface_tiles as tiles
from recurrent_checks import digest, require

RECORD = audit.RECORD.with_name("kestrel_camera.json")
SIZE = (1280, 720)
PROGRAMS = ("balanced", "full", "lark", "kestrel", "worker")
ARMS = ("full", "balanced_gpu", "balanced_worker", *audit.MOTION)
# Left, top, width and height in the original 1920 x 1080 output.
WINDOWS = {
    "live-ac7k_w1": (947, 713, 23, 36),
    "live-ac7j_p1": (1316, 370, 112, 61),
}
FIRST, STOP = 15, 23


def parents():
    camera = audit.read(pairs.EVIDENCE / "camera-26.json")
    surfaces = audit.read(pairs.EVIDENCE / "surfaces-26.json")
    pairs.validate(camera)
    surface_pairs.check_camera(surfaces, camera)
    surface = {r["clip"]: r for r in surfaces["camera"] if r["size"] == "1280x720"}
    cases = [r for r in camera["cases"] if r["size"] == "1280x720"]
    require(len(cases) == len(surface) == 21)
    require(set(WINDOWS) <= surface.keys())
    return [(r, camera["inputs"][r["clip"]], surface[r["clip"]]) for r in cases]


def programs():
    ids = audit.programs()
    return {key: ids[key] for key in PROGRAMS}


def route(name):
    return ("full", "full") if name == "full" else name.split("_")


def pins(row, info, face):
    return {
        "clip": row["clip"],
        "input": row["source"],
        "burst": info["archive"],
        "held": row["held"],
        "labels": row["labels"]["jitter"],
        "knots": row["packets"]["npu"],
        "mask": info["mask"],
        "surfaces": face["surface_mask"],
    }


def sample(raw, dest, worker, case):
    row, info, face = case
    file = raw / row["clip"] / "in.rgba"
    require(pan.digest(file) == info["archive"])
    movie = np.memmap(file, "u1", "r", shape=(info["frames"], 720, 1280, 4))
    rgba = movie[info["at"] : info["at"] + 24]
    origin = info["initial"]
    source, luma, crop, mask = samples.prepare(rgba, SIZE, origin)
    require(
        local.digest(source) == row["source"] and local.digest(rgba[23]) == row["held"]
    )
    faces, interior = local.masks(source[FIRST:STOP], (origin + FIRST) % 4)
    require(local.digest(source[FIRST:STOP]) == face["surface_source"])
    require(local.digest(faces) == face["surface_mask"])
    require(local.digest(mask[:: samples.CELL, :: samples.CELL]) == info["mask"])
    source.tofile(dest / "input")
    (dest / "labels").write_text(samples.replay_labels(origin, True))
    require(pan.digest(dest / "labels") == row["labels"]["jitter"])
    with (dest / "replies").open("wb") as out:
        subprocess.run(
            [worker.resolve(), "1280", "720", "1920", "1080", "0"],
            input=pan.qualify.luma(source).tobytes(),
            stdout=out,
            check=True,
        )
    require(pan.digest(dest / "replies") == row["packets"]["npu"] == face["packet"])
    return luma, crop, mask, origin, faces, interior


def inspection(rgb, clip):
    if clip not in WINDOWS:
        return None
    x, y, w, h = WINDOWS[clip]
    return tiles.inspection(rgb[:, y : y + h, x : x + w])


def measure(rgb, scene):
    luma, crop, mask, origin, faces, interior = scene
    stats = samples.measure(
        (samples.luma(x) for x in rgb), luma, FIRST, SIZE, crop, mask, origin, True
    )
    values = tiles.observations(iter(rgb), faces, SIZE)
    selected = faces.any(0)

    def totals(group):
        return [
            [int(m.sum()), *np.sum(values[m], axis=0).round(7).tolist()]
            for m in group[:, selected]
        ]

    return {"next": stats, "whole": totals(faces), "inside": totals(interior)}


def replay(raw, paths, case):
    row = pins(*case)
    obs = {}
    with tempfile.TemporaryDirectory() as tmp:
        dest = Path(tmp)
        scene = sample(raw, dest, paths["worker"], case)
        out = dest / "output"
        for arm in ARMS:
            label, kind = route(arm)
            out.unlink(missing_ok=True)
            phase = pan.run(paths[label], dest, 3, True, kind, count=STOP)
            frames = np.memmap(out, "u1", "r", shape=(STOP, 1080, 1920, 4))
            rgb = frames[FIRST:STOP, ..., :3]
            obs[arm] = {
                "phase": phase,
                "picture": pan.digest(out),
                "inspection": inspection(rgb, row["clip"]),
                **measure(rgb, scene),
            }
            del rgb, frames
    return dict(**row, results=obs)


def nonnegative(values, length):
    require(all(type(v) is float for v in values))
    surface_pairs.nonnegative(values, length)


def check_scores(obs, row, info, face):
    require(set(obs) == {"phase", "picture", "next", "whole", "inside", "inspection"})
    digest(obs["picture"])
    require(re.fullmatch(r"[0-3]{16}", obs["phase"]))
    next_sample = obs["next"]
    require(set(next_sample) == {"points", "count", "repeat", "copy", *samples.METHODS})
    require(next_sample["points"] == info["tiles"] * samples.CELL**2)
    require(next_sample["count"] == STOP - FIRST)
    for col in ("repeat", "copy"):
        require(abs(next_sample[col] - row[col]) < 0.00000051)
    for method in samples.METHODS:
        score = next_sample[method]
        require(score.keys() == set(pairs.MEASURES))
        nonnegative(score.values(), len(pairs.MEASURES))
    for group, inside, count in zip(
        obs["whole"], obs["inside"], face["counts"], strict=True
    ):
        require(type(group[0]) is int and group[0] == count)
        require(type(inside[0]) is int and 0 <= inside[0] <= count)
        for selected in (group, inside):
            nonnegative(selected[1:], len(tiles.FIELDS))
            if not selected[0]:
                require(not any(selected))
        require(
            all(a <= b + 1.0e-6 for a, b in zip(inside[1:], group[1:], strict=True))
        )
    if row["clip"] in WINDOWS:
        nonnegative(obs["inspection"], 6)
    else:
        require(obs["inspection"] is None)


def verify(obj):
    require(set(obj) == {"format", "programs", "windows", "cases"})
    require(obj["format"] == "kestrel-camera-v1")
    require(obj["programs"] == programs())
    require(obj["windows"] == {k: list(v) for k, v in WINDOWS.items()})
    for item, case in zip(obj["cases"], parents(), strict=True):
        require({k: v for k, v in item.items() if k != "results"} == pins(*case))
        arms = item["results"]
        require(arms.keys() == set(ARMS))
        coverage = None
        seen = {}
        for result in arms.values():
            check_scores(result, *case)
            counts = [v[0] for v in result["inside"]]
            if coverage is None:
                coverage = counts
            require(counts == coverage)
            digest_key = result["picture"]
            scores = {k: v for k, v in result.items() if k != "phase"}
            require(seen.setdefault(digest_key, scores) == scores)
        for name in ("balanced", "lark", "kestrel"):
            require(arms[name + "_gpu"]["phase"] == arms[name + "_worker"]["phase"])
    return obj


def aggregate(rows, name, method="lanczos", group="inside"):
    """Give every clip equal weight in readback and every tile equal area."""
    values = [r["results"][name] for r in rows]
    errors = np.array(
        [[v["next"][method][col] for col in pairs.MEASURES] for v in values]
    )
    counts = np.sum([v[group] for v in values], axis=0)
    groups = [(int(r[0]), np.sqrt(r[1:] / r[0]) if r[0] else None) for r in counts]
    return np.mean(errors, axis=0), groups


def report(obj):
    for game in (*pairs.GAMES, "all"):
        cases = [
            r
            for r, (_, info, _) in zip(obj["cases"], parents(), strict=True)
            if game == "all" or info["game"] == game
        ]
        for name in ARMS:
            error, surface = aggregate(cases, name)
            print(
                game,
                len(cases),
                name,
                "next, cycle, hold, current, change, contrast",
                error,
            )
            for label, (count, values) in zip(tiles.GROUPS, surface, strict=True):
                print(
                    label, count, values if values is not None else "no eligible tiles"
                )
    for case in obj["cases"]:
        if case["clip"] in WINDOWS:
            for name, obs in case["results"].items():
                print(case["clip"], name, *obs["inspection"])


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bursts", type=Path)
    for key in PROGRAMS:
        p.add_argument("--" + key, type=Path)
    p.add_argument("--clip", type=int, choices=range(21))
    p.add_argument("--allow-rebuilt", action="store_true")
    args = p.parse_args()
    data = verify(audit.read(RECORD))
    paths = {key: getattr(args, key) for key in PROGRAMS}
    if args.bursts:
        if not all(paths.values()):
            p.error("supply all five executables to replay")
        for key, path in paths.items():
            match = pan.digest(path) == data["programs"][key]
            print(key, "matching executable" if match else "rebuilt executable")
            require(match or args.allow_rebuilt)
        for i, case in enumerate(parents()):
            if args.clip is None or i == args.clip:
                require(replay(args.bursts, paths, case) == data["cases"][i])
                print("verified", i, flush=True)
    elif args.clip is not None or any(paths.values()) or args.allow_rebuilt:
        p.error("supply --bursts for replay")
    report(data)


if __name__ == "__main__":
    main()
