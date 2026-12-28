"""Make self-contained views of the two games, with the reference at each frame."""

import argparse
import urllib.parse
from pathlib import Path

import game_codec as codec
import game_trial as game
import numpy as np
import tracking_gallery as gallery
import tracking_models as models
import trial_bank as bank

LABELS = {
    "truth": "Recorded target",
    gallery.FULL: "Lab 13 Full · centered",
    gallery.AUTO: "Lab 13 Full · jitter",
    **{
        mode + "-" + arm: title + " · " + kind
        for mode, kind in (("raw", "centered"), ("rgss", "jitter"))
        for arm, title in (
            ("matched", "Full through R8"),
            ("gpu", "R8 GPU"),
            ("npu", "R8 NPU"),
            ("trial_gpu", "Trial GPU"),
            ("trial_npu", "Trial NPU"),
        )
    },
}
PAIRS = (
    ("GPU single", gallery.FULL, "raw-trial_gpu"),
    ("NPU single", gallery.FULL, "raw-trial_npu"),
    ("GPU jitter", gallery.AUTO, "rgss-trial_gpu"),
    ("NPU jitter", gallery.AUTO, "rgss-trial_npu"),
    *(
        (
            f"{title} · {proc.upper()} {kind}",
            mode + "-" + (base or proc),
            mode + "-trial_" + proc,
        )
        for base, title in (("", "R8 vs trial"), ("matched", "Same filter"))
        for mode, kind in (("raw", "single"), ("rgss", "jitter"))
        for proc in ("gpu", "npu")
    ),
    ("Add GPU history", "raw-trial_gpu", "rgss-trial_gpu"),
    ("Add NPU history", "raw-trial_npu", "rgss-trial_npu"),
    ("Trial processors · single", "raw-trial_gpu", "raw-trial_npu"),
    ("Trial processors · jitter", "rgss-trial_gpu", "rgss-trial_npu"),
)
MARKS = {
    "wing": ("Wing · jitter", "acecloud2-640x360", 3, 16),
    "hud": ("HUD · jitter", "acecloud2-852x480", 2, 60),
    "grass": ("Grass · same filter", "sky13pan-640x360", 8, 14),
    "grass15": ("Trees · R8 vs trial", "sky13pan-852x480", 5, 14),
}


def recorded(root, path, count, expected, size, patch):
    from PIL import Image

    models.check_files(root, path, count, expected)
    x, y, start = patch
    pictures = []
    for i in range(start, start + game.COUNT):
        with Image.open(root / path / f"{i}.webp") as f:
            if f.size != size:
                raise ValueError("different window dimensions")
            rgb = f.crop((x, y, x + game.WIDTH, y + game.HEIGHT)).convert("RGB")
            pictures.append(np.array(rgb, dtype="u1"))
    return np.stack(pictures)


def stream(index, key, sample, metrics, size):
    if key == "truth":
        return {
            "index": index,
            "kind": "truth",
            "scores": [0, 0, 1, None, None, None],
            "texture": [0, 0, 1, 0, 0, 0],
            "colour": [0, 0, 1, 0, 0, 0],
            "persistent": [0, 0, 100],
        }
    errors = sample["error"]
    surface = metrics["surface"]
    detail = game.visible.metrics(surface["bands"][2])
    period = "grid2" if size == models.SIZES[0] else "grid3"
    return {
        "kind": "centered" if key.startswith("raw-") else "jitter",
        "phase": sample["phase"],
        "index": index,
        "scores": [
            round(v, 8) for v in (errors[0], errors[2], errors[3], *sample["video"])
        ],
        "colour": [
            round(metrics["colour"][k], 8)
            for k in ("grid", "grain", "contrast", "change", "fine", "other")
        ],
        "persistent": [
            surface["excess"],
            surface["windows"],
            round(detail["aligned"], 4),
        ],
        "texture": [
            round(metrics[k], 8)
            for k in (period, "grain", "contrast", "change", "fine", "other")
        ],
    }


def clip(case, patch, streams, stats, samples, shape):
    name, size = case["clip"], case["size"]
    w, h = shape
    x, y, i = patch
    return {
        "scene": name,
        "size": size,
        "fullWidth": game.detail.dimensions(size)[1],
        "width": w,
        "height": h,
        "title": gallery.SCENES[name],
        "first": i,
        "crop": [x + (game.WIDTH - w) // 2, y + (game.HEIGHT - h) // 2],
        "total": case["raw"]["corrected"] - models.FIRST,
        "n": game.COUNT,
        "streams": streams,
        "quiet": stats["quiet"],
        "pairs": stats["pairs"],
        "rgb": codec.pack(samples, shape),
    }


def page(clips, proof, origin=""):
    if origin:
        dest = urllib.parse.urlsplit(origin)
        if (
            dest.scheme != "https"
            or not dest.hostname
            or dest.username is not None
            or dest.password is not None
            or dest.query
            or dest.fragment
            or dest.path != "/clips.html"
        ):
            raise ValueError("expected HTTPS game crops address")
    if not clips:
        raise ValueError("missing game clips")
    marks = {}
    for key, (_, scene, index, frame) in MARKS.items():
        if scene not in clips:
            continue
        _, a, b = PAIRS[index]
        marks[key] = urllib.parse.urlencode(gallery.jump(scene, a, b, frame))
    body = {
        "ledger": proof,
        "clips": clips,
        "labels": LABELS,
        "recipes": PAIRS,
        "origin": origin,
        "parents": codec.PARENTS,
        "bookmarks": marks,
        "marks": {k: v[0] for k, v in MARKS.items()},
        "start": "acecloud2-640x360",
    }
    text = gallery.document(body, "clips")
    if len(text.encode()) > (3700000 if origin else 16 * 1024**2):
        raise ValueError("game page too large")
    return text


def build(report, source, frames, folder, shape, reference):
    rows = game.audit(report, folder, reference=reference)
    cases, earlier, stats, _, paths, pins = game.context(folder)
    result = {}
    for scene in gallery.SCENES:
        for size in models.SIZES:
            name = f"{scene}-{size}"
            case = cases[name]
            trials = report["clips"][name]
            patch = trials["raw-gpu"]["patch"]
            frames_used = case["raw"]["corrected"] - models.FIRST
            pictures = []
            streams = {}
            for i, role in enumerate(LABELS):
                if role in trials:
                    sample = trials[role]
                    path = game.item(source, name, role).with_suffix(".rgb")
                    view = game.read(path, sample["rgb"])
                else:
                    if role == gallery.FULL:
                        _, err, video = models.original(case["raw"]["scores"]["full"])
                        sample = {"error": err, "video": video, "phase": ""}
                    elif role == gallery.AUTO:
                        sample = earlier[name][role]
                    else:
                        sample = None
                    path = paths[name][role]
                    actual = game.detail.dimensions(size)[::-1]
                    view = recorded(
                        frames, path, frames_used, pins[path], actual, patch
                    )
                streams[role] = stream(i, role, sample, rows[name].get(role), size)
                pictures.append(view)
            result[name] = clip(
                case, patch, streams, stats[name], np.stack(pictures), shape
            )
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for k in ("trial", "work", "frames", "reference", "gallery", "preview"):
        p.add_argument(k, type=Path)
    p.add_argument("--origin", required=True)
    p.add_argument(
        "--evidence",
        type=Path,
        default=game.HERE.parent / "measurements/evidence/temporal",
    )
    p.add_argument("--units", type=int, choices=(5, 6, 7, 8), default=6)
    a = p.parse_args()
    if a.preview.exists() or a.gallery.exists() or a.preview == a.gallery:
        p.error("choose two new pages")
    body = bank.load(a.trial)
    report = build(
        body,
        a.work,
        a.frames,
        a.evidence,
        (16 * a.units, 9 * a.units),
        bank.load(a.reference),
    )
    digest = bank.sha(body)
    small = page({k: report[k] for k in gallery.PATCHES}, digest, a.origin)
    full = page(report, digest)
    for data, path in [(small, a.preview), (full, a.gallery)]:
        with path.open("x") as f:
            f.write(data)
        print(path, len(data.encode()), models.digest(path))


if __name__ == "__main__":
    main()
