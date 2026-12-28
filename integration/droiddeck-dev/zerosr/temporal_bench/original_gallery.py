"""Rebuild the private original-frame gallery from matched laptop replays.

Write a single page to a work folder. No frames are copied or served.
For an offline file with embedded pixels see surface_view.py instead.
"""

import argparse
import hashlib
import json
from pathlib import Path

import camera_pairs as camera
import camera_samples as samples
import extinction_pairs
import highlight_pairs
import numpy as np
import surface_follow
import surface_pairs
import surface_view


def label(name):
    if name == "ac7-20261222_f_low":
        return "Ace Combat 7 · F low"
    if name.startswith("live-ac7"):
        return "Ace Combat 7 · " + name[8:].replace("_", " ").upper()
    skyrim = (
        name.removeprefix("live-").replace("zero", "Lab ").replace("motion", "Motion ")
    )
    return "Skyrim · " + skyrim.replace("_", " · ").replace(" 0", " ")


def anchors(mask):
    """Focus on a dense group of measured tiles at each magnification."""
    x0, y0, w, h = samples.FIELD
    cell = samples.CELL
    if mask.shape != (h // cell, w // cell) or not mask.any():
        raise ValueError("missing measured area")
    groups = []
    for k in (4, 8, 16):
        rx = round(36 / k)
        ry = round(21 / k)
        # Neighbours beyond the capture are absent. A summed area table
        # avoids treating the opposite edge as part of the same patch.
        pad = np.pad(mask, ((ry + 1, ry), (rx + 1, rx)))
        grid = pad.cumsum(0).cumsum(1)
        r, c = 2 * ry + 1, 2 * rx + 1
        counts = grid[r:, c:] - grid[r:, :-c] - grid[:-r, c:] + grid[:-r, :-c]
        best = np.argwhere(mask & (counts == counts[mask].max()))
        y, x = best[np.argmin(((best.mean(axis=0) - best) ** 2).sum(1))]
        groups.append([int(x0 + (x + 0.5) * cell), int(y0 + (y + 0.5) * cell)])
    return groups


def recording(name, info, bursts):
    raw = np.memmap(bursts / name / "in.rgba", "u1", "r")
    if hashlib.sha256(raw).hexdigest() != info["archive"]:
        raise ValueError("different source recording")
    start = info["at"]
    frames = raw.reshape(-1, 720, 1280, 4)[start : start + samples.INTERVAL]
    mask = samples.tiles(samples.observations(frames), info["initial"])
    if mask.sum() != info["tiles"] or hashlib.sha256(mask).hexdigest() != info["mask"]:
        raise ValueError("different tile mask")
    return {
        "tiles": np.flatnonzero(mask).tolist(),
        "label": label(name),
        "first": info["initial"],
        "at": start,
        "anchor": anchors(mask),
    }


def combine(original, r2, r3, changes):
    """History revisions share the R3 single-frame output and score order."""
    if set(changes) != {"r5", "r6"}:
        raise ValueError("missing history revision")
    scores = {}
    rows = zip(original["cases"], r2["camera"], r3["camera"], strict=True)
    for i, (first, middle, last) in enumerate(rows):
        key = first["clip"] + "/" + first["size"]
        if key in scores:
            raise ValueError("duplicate recording")
        profile = scores[key] = {k: v[:-1] for k, v in first["scores"].items()}
        for rid, row in (("r2", middle), ("r3", last)):
            if any(row[k] != first[k] for k in ("clip", "size", "source", "labels")):
                raise ValueError("different recording, geometry or phase")
            for k, v in row["scores"].items():
                mode, route = k.split("-")
                profile[f"{mode}-{rid}-{route}"] = v[:-1]
        for j, arm in enumerate(("gpu", "npu")):
            old = last["scores"]["jitter-" + arm]
            for revision, rows_for_revision in changes.items():
                profile[f"jitter-{revision}-{arm}"] = rows_for_revision.get(
                    str(2 * i + j), old
                )[:-1]
        if len(profile) != 27 or any(len(v) != 12 for v in profile.values()):
            raise ValueError("incomplete route or score")
    return scores


def probes():
    for title, clip, size, _, box, field in surface_view.VIEWS:
        if title == "Highlight":
            for dims, y in (("1280x720", 708), ("1136x639", 744), ("960x540", 768)):
                yield f"{clip}/{dims}", "Highlight change", (948, y, 960, y + 12), field
        else:
            name = {
                "Canopy": "Canopy grid",
                "Sky": "Sky fine variation",
                "Fine texture": "Point variation",
            }[title]
            yield f"{clip}/{size}", name, box, field


def patch_metrics(scores, frames, paths, revisions):
    diagnostics = {}
    for key, name, box, field in probes():
        a, b, r, t = box
        checks = {}
        for profile in scores[key]:
            folder = paths.get(profile.split("-")[1], frames)
            images = surface_view.read(folder / key / profile, (a, b, r - a, t - b))
            checks[profile] = surface_view.measure(np.stack(list(images)), field)
        diagnostics[key] = {
            "name": name,
            "box": box,
            "scores": checks,
            "steps": field == "change",
        }
    for revision, run in revisions.items():
        check_patches(diagnostics, run["local"], revision)
    return diagnostics


def check_patches(diagnostics, local, revision):
    for key, item in diagnostics.items():
        if item["steps"]:
            a, b = item["box"][:2]
            report = local["sizes"][key.split("/")[1]]["worst_before"][
                "surround-phase-change"
            ]
            for arm, spot in report.items():
                if spot["clip"] != key.split("/")[0] or spot["xy"] != [a, b]:
                    raise ValueError("different reflection")
                actual = item["scores"][arm.replace("jitter-", f"jitter-{revision}-")][
                    0
                ]
                if abs(actual - spot["metrics"]["after-" + arm][2]) > 2e-6:
                    raise ValueError("reflection differs from archive")
    for region in local["regions"]:
        key = region["clip"] + "/" + region["size"]
        measured = diagnostics[key]
        if list(measured["box"]) != region["box"]:
            raise ValueError("different reported location")
        col = int(measured["name"] == "Canopy grid")
        for arm, known in region["scores"].items():
            readings = measured["scores"][arm.replace("jitter-", f"jitter-{revision}-")]
            if any(
                abs(readings[i] - known[j]) > 2e-6 for i, j in [(0, col), (5, col + 4)]
            ):
                raise ValueError("reported patch differs from replay")


def render(recordings, scores, diagnostics, meter):
    def encode(value):
        return json.dumps(
            value, ensure_ascii=False, allow_nan=False, separators=(",", ":")
        ).replace("<", "\\u003c")

    html = Path(__file__).with_suffix(".html.in").read_text(encoding="utf-8")
    for marker, value in (
        ("/*camera*/null", encode([recordings, scores])),
        ("/*patches*/null", encode(diagnostics)),
        ("/*meter*/", meter.strip()),
    ):
        if html.count(marker) != 1:
            raise ValueError("missing or repeated template marker")
        html = html.replace(marker, value)
    # The deployed page ends with a blank line. Preserve its byte identity.
    return html + "\n"


def build(args):
    root = camera.EVIDENCE
    first = json.loads((root / "camera-26.json").read_bytes())
    r2 = surface_pairs.load(root / "surfaces-26.json")[0]
    r3 = surface_pairs.load(root / "placement-26.json")[0]
    revisions = {
        "r5": highlight_pairs.load(args.archive, root),
        "r6": extinction_pairs.load(args.extinction, root),
    }
    if (
        revisions["r6"]["highlights"]
        != hashlib.sha256(args.archive.read_bytes()).hexdigest()
    ):
        raise ValueError("different R5 control")
    paths = {"r5": args.candidate or args.frames, "r6": args.revised or args.frames}
    changes = {}
    for key, run in revisions.items():
        if surface_follow.media(r3["camera"], paths[key], key) != run["local"]["media"]:
            raise ValueError("candidate gallery frames differ")
        changes[key] = run["replays"]["camera"]["changes"]
    scores = combine(first, r2, r3, changes)
    clips = dict.fromkeys(c["clip"] for c in first["cases"])
    original = {k: recording(k, first["inputs"][k], args.bursts) for k in clips}
    details = patch_metrics(scores, args.frames, paths, revisions)
    return render(original, scores, details, args.meter.read_text(encoding="utf-8"))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("bursts", type=Path, help="Captured sequences indexed by clip")
    p.add_argument("frames", type=Path, help="Private gallery frames/original")
    p.add_argument("output", type=Path)
    p.add_argument(
        "--candidate", type=Path, help="Separate tree with R5 jitter outputs"
    )
    p.add_argument(
        "--archive", type=Path, default=camera.EVIDENCE / "highlights-27.json"
    )
    p.add_argument("--revised", type=Path, help="Separate tree with R6 jitter outputs")
    p.add_argument(
        "--extinction", type=Path, default=camera.EVIDENCE / "extinction-27.json"
    )
    p.add_argument(
        "--meter",
        type=Path,
        default=Path(__file__).resolve().with_name("zerosr_gallery_meter.js"),
    )
    args = p.parse_args()
    html = build(args)
    with args.output.open("x", encoding="utf-8") as stream:
        stream.write(html)
    print(args.output, len(html.encode("utf-8")), "bytes")


if __name__ == "__main__":
    main()
