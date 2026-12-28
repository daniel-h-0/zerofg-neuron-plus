"""Rebuild only the private R7 zero-correction views. Keep the game pixels local.

The clip hashes include the predecessor of the scored window. Verify that
entire sequence before cropping the time range or converting to lossless WebP.
"""

import argparse
import hashlib
import json
import tempfile
from pathlib import Path

import numpy as np
import tracking_controls as controls
import tracking_models as models
import video_scores
from recording_pairs import _hashes
from tracking_pairs import parent

LEDGER = "tracking-controls-27.json"


def location(case, mode):
    if mode not in models.MODES:
        raise ValueError("unknown display control")
    return f"panel/{case['clip']}/{case['size']}/{mode}-neutral"


def exact(metadata, shown, trial):
    if any(trial[k] != v for k, v in metadata.items()):
        raise ValueError("different input, filter or phase")
    if hashlib.sha256(shown[models.FIRST - 1 :]).hexdigest() != trial["output"]:
        raise ValueError("different displayed pixels")


def encode(shown, dest):
    from PIL import Image

    hashes = []
    for i, frame in enumerate(shown[models.FIRST :], models.FIRST):
        rgb = frame[..., :3].copy()
        path = dest / f"{i}.webp"
        with path.open("xb") as stream:
            Image.fromarray(rgb).save(
                stream, format="WEBP", lossless=True, method=1, exact=True
            )
        with Image.open(path) as decoded:
            if not np.array_equal(decoded, rgb):
                raise ValueError("pixel change during encoding")
        hashes.append(models.digest(path))
    return models.sequence(hashes)


def replay(exe, source, frames, case, mode, trial):
    dest = frames / location(case, mode)
    if dest.exists():
        raise FileExistsError(dest)
    dest.parent.mkdir(parents=True, exist_ok=True)
    with controls.playback(exe, source, case, mode) as (meta, truth, display, shape):
        shown = np.memmap(display, "u1", "r").reshape(shape)
        exact(meta, shown, trial)
        measures = video_scores.score(
            truth,
            display,
            shape[2],
            shape[1],
            30,
            first=models.FIRST,
            truth_sha256=trial["truth"],
            output_sha256=models.digest(display),
        )
        video = [measures[k] for k in video_scores.FIELDS[:3]]
        models.check_scores(trial["error"], video)
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            digest = encode(shown, Path(tmp))
            Path(tmp).rename(dest)
        return {"output": trial["output"], "frames": digest, "video": video}


def audit(data, folder, cases, frames=None):
    measured = parent(folder, LEDGER, data["controls"])
    controls.audit(measured, folder)
    if set(data["clips"]) != set(cases):
        raise ValueError("incomplete set of recordings")
    seen = set()
    for name, case in cases.items():
        if set(data["clips"][name]) != set(models.MODES):
            raise ValueError("missing sampling mode")
        for mode, entry in data["clips"][name].items():
            trial = measured["clips"][name][mode]
            if trial["output"] != entry["output"]:
                raise ValueError("different displayed control")
            models.check_scores(trial["error"], entry["video"])
            code = entry["frames"]
            _hashes(code)
            if code in seen:
                raise ValueError("duplicate picture sequence")
            seen.add(code)
            if frames is not None:
                models.check_files(
                    frames,
                    location(case, mode),
                    case[mode]["corrected"] - models.FIRST,
                    code,
                )
    return measured


def generate(folder, exe, roots, frames):
    key = models.digest(folder / LEDGER)
    data = parent(folder, LEDGER, key)
    controls.audit(data, folder)
    cases, _, _, _ = controls.references(folder, data["detail"])
    clips = {}
    for name, case in cases.items():
        source = roots[case["size"]] / case["clip"]
        clips[name] = {}
        for mode in models.MODES:
            trial = data["clips"][name][mode]
            clips[name][mode] = replay(exe, source, frames, case, mode, trial)
            print(name, mode, flush=True)
    result = {"controls": key, "clips": clips}
    audit(result, folder, cases, frames)
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("frames", type=Path)
    p.add_argument("r7", type=Path)
    p.add_argument("root20", type=Path)
    p.add_argument("root15", type=Path)
    a = p.parse_args()
    if a.output.exists():
        raise FileExistsError(a.output)
    roots = dict(zip(models.SIZES, (a.root20, a.root15), strict=True))
    data = generate(a.output.parent, a.r7, roots, a.frames)
    with a.output.open("x") as f:
        print(json.dumps(data, allow_nan=False, separators=(",", ":")), file=f)


if __name__ == "__main__":
    main()
