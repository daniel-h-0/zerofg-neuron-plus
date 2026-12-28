"""Rebuild both reported crops from a private camera gallery and local chains.

Every route sees the same 23 inputs. Only the last eight RGB crops enter
the page. The reference archive includes Full's original dispatches, the
first GPU/NPU results, the camera order and hashes of the decoded pixels.
"""

import argparse
import base64
import hashlib
import json
import subprocess
import tempfile
import zlib
from pathlib import Path

import natural_motion as pan
import numpy as np
import surface_view as surface

MODES = ("jitter", "single")
LABELS = {
    "full": "Lab 13 Full",
    "first-gpu": "First GPU",
    "first-npu": "First NPU",
    "matched": "Full in R8",
    "r8-gpu": "R8 GPU",
    "r8-npu": "R8 NPU",
    "trial-gpu": "Trial GPU",
    "trial-npu": "Trial NPU",
}
# Reuse identical pixels in nearby versions. Roots predict from the
# preceding column. All arithmetic on RGB components is modulo 256.
PARENT = {
    "r8-gpu": None,
    "r8-npu": "r8-gpu",
    "matched": "r8-gpu",
    "full": "matched",
    "first-gpu": "r8-gpu",
    "first-npu": "first-gpu",
    "trial-gpu": "r8-gpu",
    "trial-npu": "r8-npu",
}
FILES = ("matched", "r8_gpu", "r8_worker", "trial_gpu", "trial_worker")
EARLIER = ("earlier_gpu", "earlier_worker")
EXTENDED = {**PARENT, "earlier-gpu": "r8-gpu", "earlier-npu": "r8-npu"}
ALL_LABELS = {**LABELS, "earlier-gpu": "Earlier GPU", "earlier-npu": "Earlier NPU"}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def encode(rgb, base):
    if (
        rgb.dtype != np.uint8
        or rgb.ndim != 4
        or rgb.shape[0] != 8
        or rgb.shape[-1] != 3
        or 0 in rgb.shape
    ):
        raise ValueError("expected eight frames of RGB bytes")
    if base is None:
        delta = rgb.copy()
        delta[:, :, 1:] -= rgb[:, :, :-1]
        delta[..., 0] -= delta[..., 1]
        delta[..., 2] -= delta[..., 1]
    elif base.shape != rgb.shape or base.dtype != rgb.dtype:
        raise ValueError("different predictor dimensions or format")
    else:
        delta = rgb - base
    return base64.b64encode(zlib.compress(delta.tobytes(), 8)).decode("ascii")


def profile(images, rect, mark, *, earlier=False):
    parents = EXTENDED if earlier else PARENT
    if set(images) != set(parents):
        raise ValueError("incomplete comparison")
    a, b, r, t = mark
    out = {}
    for key, parent in parents.items():
        rgb = images[key]
        if rgb.shape != (8, rect[3], rect[2], 3):
            raise ValueError("different viewing rectangle")
        patch = rgb[:, b:t, a:r]
        out[key] = {
            "code": encode(rgb, images.get(parent)),
            "rgb": digest(rgb.tobytes()),
            "metrics": {
                k: surface.measure(patch, k) for k in ("grid", "fine", "change")
            },
        }
    return out


def archived(folder, route, mode, source, labels, rect):
    from PIL import Image

    path = folder / f"{mode}-{route}"
    record = json.loads((path / "meta.json").read_bytes())
    cfg = record["cfg"]
    phase = [0] * (16 if mode == "jitter" else 0)
    sharp = "0.20" if mode == "jitter" or route == "full" else "0"
    option = {"full": "full", "gpu": "any", "npu": "knot"}[route]
    if (
        cfg["source"] != source
        or cfg["labels"] != labels
        or cfg["size"] != "1280x720"
        or cfg["sharp"] != sharp
        or cfg["option"] != option
        or cfg["origin"] != [0, 0]
        or record["rotations"] != phase
        or record["locked"] != len(phase)
        or len(record["media"]) != 8
        or len(record["pictures"]) != 8
    ):
        raise ValueError("different input, settings or projection order")
    x, y, w, h = rect
    frames = []
    for i, (file_hash, pixels) in enumerate(zip(record["media"], record["pictures"])):
        file = path / f"{i + 15}.webp"
        if pan.digest(file) != file_hash:
            raise ValueError("changed camera picture")
        with Image.open(file) as pic:
            if (
                pic.size != (1920, 1080)
                or digest(pic.convert("RGBA").tobytes()) != pixels
            ):
                raise ValueError("decoded pixels differ from the archive")
            frames.append(np.asarray(pic.crop((x, y, x + w, y + h)).convert("RGB")))
    return np.stack(frames), record


def reply(worker, temp):
    with (temp / "gray").open("rb") as mono, (temp / "replies").open("wb") as out:
        subprocess.run(
            [worker.resolve(), "1280", "720", "1920", "1080", "0"],
            stdin=mono,
            stdout=out,
            cwd=temp,
            check=True,
        )
    if (temp / "replies").stat().st_size != 1280 * 720 * 23 * 4:
        raise ValueError("expected four predictions per input pixel")
    return pan.digest(temp / "replies")


def replay(exe, kind, temp, mode, rect):
    x, y, w, h = rect
    result = temp / "output"
    picture = None
    for _ in range(2):
        phase = pan.run(exe, temp, 3, mode == "jitter", kind, count=23)
        if phase != "0" * (16 if mode == "jitter" else 0):
            raise ValueError("unexpected phase slip")
        new = pan.digest(result)
        if picture is not None and picture != new:
            raise ValueError("different pixels on repeat")
        picture = new
        rgb = (
            np.memmap(result, "u1", "r")
            .reshape(23, 1080, 1920, 4)[15:, y : y + h, x : x + w, :3]
            .copy()
        )
        result.unlink()
    return rgb, picture


def collect(args, spec, temp):
    title, clip, size, rect, box, field = spec
    mark = surface.location(rect, box)
    folder = args.frames / clip / size
    source = args.inputs / clip / size
    raw = source / "original"
    token = pan.digest(raw)
    shifted = (source / "stamps").read_text()
    plain = "".join(
        f"{i} {line.split()[1]} 0 0\n" for i, line in enumerate(shifted.splitlines())
    )
    (temp / "input").symlink_to(raw.resolve())
    with (temp / "gray").open("wb") as mono:
        for frame in np.memmap(raw, "u1", "r").reshape(23, 720, 1280, 4):
            pan.qualify.luma(frame).tofile(mono)
    page = {"title": title, "rect": rect, "mark": mark, "field": field, "modes": {}}
    proof = {}
    earlier = args.earlier_ledger is not None
    for mode, text in zip(MODES, (shifted, plain)):
        (temp / "labels").write_text(text)
        labels = digest(text.encode())
        images = {}
        hashes = {}
        for route in ("full", "gpu", "npu"):
            key = route if route == "full" else "first-" + route
            images[key], archive = archived(folder, route, mode, token, labels, rect)
            hashes[key] = archive["full"]
            if route == "npu":
                first_packet = archive["packet"]
        packets = {}
        images["matched"], hashes["matched"] = replay(
            args.matched, "matched", temp, mode, rect
        )
        for tag in ("r8", "earlier", "trial") if earlier else ("r8", "trial"):
            packets[tag] = reply(getattr(args, tag + "_worker"), temp)
            if tag == "r8" and packets[tag] != first_packet:
                raise ValueError("R8 integer predictions differ from the first replay")
            for route in ("gpu", "npu"):
                key = tag + "-" + route
                exe, kind = (
                    (getattr(args, tag + "_gpu"), "gpu")
                    if route == "gpu"
                    else (args.r8_gpu, "worker")
                )
                images[key], hashes[key] = replay(exe, kind, temp, mode, rect)
        page["modes"][mode] = profile(images, rect, mark, earlier=earlier)
        proof[mode] = {
            "source": token,
            "labels": labels,
            "replies": packets,
            "pictures": hashes,
        }
        print(
            title,
            mode,
            {k: v["metrics"][field][0] for k, v in page["modes"][mode].items()},
            flush=True,
        )
    if proof["jitter"]["replies"] != proof["single"]["replies"]:
        raise ValueError("different worker predictions on the same input")
    if pan.digest(raw) != token:
        raise ValueError("input changed during replay")
    return page, proof


def verify_earlier(old, new):
    """Check 23-frame streams before reusing the previous comparison's label."""
    titles = {spec[0] for spec in surface.VIEWS[:2]}
    if set(old) != titles or set(new) != titles:
        raise ValueError("expected both earlier views")
    for title in titles:
        for mode in MODES:
            before, after = old[title][mode], new[title][mode]
            if any(before[k] != after[k] for k in ("source", "labels")):
                raise ValueError("earlier input or projection changed")
            for group, keys in (("replies", ("r8", "trial")), ("pictures", LABELS)):
                if set(before[group]) != set(keys):
                    raise ValueError("incomplete earlier record")
                for key in keys:
                    dest = key.replace("trial", "earlier")
                    if before[group][key] != after[group][dest]:
                        raise ValueError(f"earlier {group} changed for {dest}")


def render(views, *, earlier=False):
    payload = {
        "views": views,
        "parents": EXTENDED if earlier else PARENT,
        "labels": ALL_LABELS if earlier else LABELS,
    }
    data = json.dumps(payload, separators=(",", ":"), allow_nan=False).replace(
        "<", "\\u003c"
    )
    template = Path(__file__).with_suffix(".html.in").read_text(encoding="utf-8")
    return template.replace("/*data*/null", data)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("frames", type=Path, help="Gallery frames/original")
    p.add_argument("inputs", type=Path, help="Root of clip/size/{original,stamps}")
    for key in FILES:
        p.add_argument("--" + key.replace("_", "-"), type=Path, required=True)
    extra = p.add_argument_group("include an earlier comparison")
    for key in EARLIER:
        extra.add_argument("--" + key.replace("_", "-"), type=Path)
    extra.add_argument(
        "--earlier-ledger", type=Path, help="check both replays against the old record"
    )
    p.add_argument("output", type=Path)
    p.add_argument("--ledger", type=Path)
    args = p.parse_args()
    earlier = args.earlier_ledger is not None
    if any((getattr(args, k) is not None) != earlier for k in EARLIER):
        p.error("supply --earlier-ledger, --earlier-gpu and --earlier-worker together")
    files = FILES + EARLIER if earlier else FILES
    pages = []
    log = {"files": {k: pan.digest(getattr(args, k)) for k in files}, "views": {}}
    for spec in surface.VIEWS[:2]:
        with tempfile.TemporaryDirectory() as folder:
            page, proof = collect(args, spec, Path(folder))
            pages.append(page)
            log["views"][spec[0]] = proof
    if any(pan.digest(getattr(args, k)) != log["files"][k] for k in files):
        raise ValueError("a replay binary changed during the comparison")
    if earlier:
        raw = args.earlier_ledger.read_bytes()
        verify_earlier(json.loads(raw)["views"], log["views"])
        log["earlier_ledger"] = digest(raw)
    text = render(pages, earlier=earlier)
    args.output.write_text(text, encoding="utf-8")
    log["html"] = digest(text.encode())
    if args.ledger:
        args.ledger.write_text(json.dumps(log, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
