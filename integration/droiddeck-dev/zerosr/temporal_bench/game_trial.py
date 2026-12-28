"""Compare a fixed pair of continuous networks in the same registered game windows.

Use the existing Full displays as the release baseline. Replay Full a
second way, with the same tracker and output stage as both continuous
models. Only short, lossless RGB excerpts stay in the private work folder.
"""

import argparse
import hashlib
import subprocess
import tempfile
from pathlib import Path

import natural_motion as bench
import numpy as np
import recorded
import specialist_window as window
import tracking_colour as colour
import tracking_controls as controls
import tracking_detail as detail
import tracking_gallery as gallery
import tracking_levels as levels
import tracking_models as models
import trial_bank as bank
import video_scores
import visible_detail as visible
from recording_pairs import _hashes

HERE = Path(__file__).resolve().parent
BINS = ("current", "worker", "trial", "trial_worker", "matched")
ROUTES = ("matched", *bank.ROUTES[1:])
LINK = {"raw": gallery.FULL, "rgss": gallery.AUTO}
COUNT = 8
WIDTH = 160
HEIGHT = 90
BASE = "tracking-detail-27.json"
COLOUR = "tracking-colour-27.json"
VISIBLE = "visible-detail-27.json"


def context(folder):
    source = folder / BASE
    cases, earlier, stats, scores = controls.references(folder, models.digest(source))
    body = bank.load(source)
    data = controls.parent(folder, "tracking-models-27.json", body["models"])
    _, locations, _ = models.audit(data, folder)
    return cases, earlier, stats, scores, locations, data["frames"]


def surfaces(folder):
    """Frozen counts and masks shared with the original Full comparisons."""
    original = bank.load(folder / COLOUR)
    errors = colour.audit(original, folder)
    history = visible.audit(bank.load(folder / VISIBLE), folder)
    return {k: (history[k], original["rows"][k], errors[k]) for k in history}


def character(case, ref, shown):
    """Use the same luma and chroma masks as the two archived specialist tests."""
    pair = (ref, shown)

    def y(which, frame):
        return recorded.luma(pair[which][frame])

    def rgb(which, frame):
        return pair[which][frame, :, :, :3].transpose(2, 0, 1).astype("f4", order="C")

    view = visible.measure(case, y, 0, (1,))[1]
    hues = colour.measure(case, rgb, 0, (1,))
    hues["sums"] = hues.pop("routes")[1]
    return {"surface": view, "colour": hues}


def texture_metrics(case, stats, base, row, result):
    reference, signal, _ = base
    item = row["surface"]
    visible.validate(case, stats, reference[LINK["raw"]], item, result)
    hues = row["colour"]
    if any(
        hues[k] != signal[k] or type(hues[k]) is not type(signal[k])
        for k in ("tiles", "pairs", "signal")
    ):
        raise ValueError("different colour mask or reference")
    h, w = detail.dimensions(case["size"])
    count = case["rgss"]["corrected"] - models.FIRST
    return dict(
        result,
        surface=item,
        colour=colour.reduce_colour(signal, hues["sums"], h * w * count),
    )


def profile(a):
    bank.match_programs(a)
    return {
        "files": {k: models.digest(getattr(a, k)) for k in BINS},
        "weights": {
            k: models.digest(getattr(a, k + "_header")) for k in bank.ROUTES[1:]
        },
        "detail": models.digest(a.evidence / BASE),
        "colour": models.digest(a.evidence / COLOUR),
        "surface": models.digest(a.evidence / VISIBLE),
    }


def choose(name, truth):
    """Use one fixed rectangle per window, independent of all outputs."""
    if name in gallery.PATCHES:
        return list(gallery.PATCHES[name])
    # Choose a mix of flat and textured pixels in the central half of
    # the reference. The time range is centred in the scored interval.
    first = (len(truth) + models.FIRST - COUNT) // 2
    middle = truth[first + COUNT // 2, :, :, :3].astype("i2")
    height, width = middle.shape[:2]
    y = (middle[:, :, 0] + 2 * middle[:, :, 1] + middle[:, :, 2]) // 4
    slopes = np.maximum(abs(np.diff(y, axis=0))[:, :-1], abs(np.diff(y, axis=1))[:-1])

    def rank(x, v):
        active = slopes[v - 20 : v + 20, x - 32 : x + 32]
        edges = int(((active >= 5) & (active <= 96)).sum())
        flat = int((active <= 2).sum())
        return 16 * min(edges, 2 * flat) - abs(x - width // 2) - abs(v - height // 2)

    _, cx, cy = max(
        (rank(x, v), x, v)
        for x in range(width // 4, width * 3 // 4, 40)
        for v in range(height // 4, height * 3 // 4, 30)
    )
    return [cx - WIDTH // 2, cy - HEIGHT // 2, first]


def excerpt(data, patch):
    x, y, i = patch
    view = data[i : i + COUNT, y : y + HEIGHT, x : x + WIDTH, :3]
    if view.shape != (COUNT, HEIGHT, WIDTH, 3):
        raise ValueError("short game excerpt")
    return np.ascontiguousarray(view)


def read(path, sha):
    if models.digest(path) != sha:
        raise ValueError("changed RGB excerpt")
    return np.fromfile(path, dtype="u1").reshape(COUNT, HEIGHT, WIDTH, 3)


def respond(worker, folder, win, count):
    w, h = win.input_size
    raw = folder / "input"
    target = folder / "replies"
    with (folder / "luma").open("wb") as f:
        for pic in np.memmap(raw, "u1", "r").reshape(count, h, w, 4):
            bench.qualify.luma(pic).tofile(f)
    with (folder / "luma").open("rb") as src, target.open("wb") as out:
        subprocess.run(
            [worker.resolve(), str(w), str(h), "1920", "1080", "0"],
            stdin=src,
            stdout=out,
            cwd=folder,
            check=True,
        )
    if target.stat().st_size != count * w * h * 4:
        raise ValueError("wrong reply count")
    return models.digest(target)


def display(a, route, folder, win, count, mode):
    if route == "matched":
        chain, worker = "matched", None
    else:
        chain, worker = bank.KEYS[route]
    reply = respond(getattr(a, worker), folder, win, count) if worker else None
    kind = "worker" if worker else ("matched" if route == "matched" else "gpu")
    phase = bench.run(
        getattr(a, chain), folder, win.side, mode == "rgss", kind, count=count
    )
    return reply, phase, models.digest(folder / "output")


def render(a, source, case, tag, meta, target, patch):
    mode, route = tag.split("-", 1)
    win = window.WINDOWS[case["size"]]
    w, h = win.output_size
    root = source / case["size"] / mode
    count = case[mode]["corrected"]
    data = {
        "meta": meta,
        "case": case["clip"] + "-" + case["size"],
        "route": tag,
        "patch": patch,
        "sharp": 20 if mode == "rgss" else 0,
    }
    source_file = root / "in.rgba"
    truth = source / "truth.rgba"
    ref = np.memmap(truth, "u1", "r").reshape(count, h, w, 4)
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp).resolve()
        (d / "labels").write_bytes((root / "labels.txt").read_bytes())
        with source_file.open("rb") as src, (d / "input").open("wb") as dest:
            if window.convert(win, src, dest) != count:
                raise ValueError("wrong recording length")
        data.update(
            input=models.digest(source_file),
            padded=models.digest(d / "input"),
            labels=models.digest(d / "labels"),
            truth=models.digest(truth),
        )
        record = display(a, route, d, win, count, mode)
        (d / "output").unlink()
        if record != display(a, route, d, win, count, mode):
            raise ValueError("different phase, display or replies on repeat")
        data["reply"], data["phase"], data["full_frame"] = record
        out = d / "crop"
        with (d / "output").open("rb") as src, out.open("wb") as dest:
            if window.convert(win, src, dest, extract=True) != count:
                raise ValueError("wrong replay length")
        shown = np.memmap(out, "u1", "r").reshape(ref.shape)
        data.update(controls.measure(case, ref, shown))
        data.update(character(case, ref, shown))
        vid = video_scores.score(
            truth,
            out,
            w,
            h,
            30,
            first=models.FIRST,
            truth_sha256=data["truth"],
            output_sha256=models.digest(out),
        )
        data["video"] = [vid[k] for k in video_scores.FIELDS[:3]]
        block = excerpt(shown, patch)
        data["rgb"] = hashlib.sha256(block).hexdigest()
        block.tofile(target)
    return data


def validate(case, earlier, stats, mode, name, row, base):
    src = case[mode]
    same = earlier[mode + "-matched_gpu"]
    x, y, first = row["patch"]
    h, w = detail.dimensions(case["size"])
    if not (
        all(type(n) is int for n in row["patch"])
        and tuple(row["patch"])
        == gallery.PATCHES.get(case["clip"] + "-" + case["size"], tuple(row["patch"]))
        and 0 <= x <= w - WIDTH
        and 0 <= y <= h - HEIGHT
        and models.FIRST <= first <= src["corrected"] - COUNT
    ):
        raise ValueError("sample outside game window")
    if (
        row["truth"] != same["truth"]
        or any(row[k] != src[k] for k in ("input", "labels", "padded"))
        or row["motion"] != case["motion"]
        or row["phase"] != same["phase"]
        or type(row["sharp"]) is not int
        or row["sharp"] != (20 if mode == "rgss" else 0)
    ):
        raise ValueError("changed source, phase, sharpening or flow")
    if name.endswith("npu"):
        _hashes(row["reply"])
        baseline = row["reply"] == src["replies"]["npu_reference"]
        if baseline != (name == "npu"):
            raise ValueError("wrong worker predictions")
    elif row["reply"] is not None:
        raise ValueError("unexpected NPU input")
    _hashes(row["rgb"], row["full_frame"], row["output"])
    models.check_scores(row["error"], row["video"])
    if any(type(v) not in (int, float) for v in (*row["sums"], *row["video"])) or not (
        0 <= row["video"][0] <= 100
        and 0 <= row["video"][1] <= 100
        and row["video"][2] > 0
    ):
        raise ValueError("invalid trial or video scores")
    result = levels.reduce_trial(case, stats, mode, row)
    return texture_metrics(case, stats, base, row, result)


def item(folder, key, tag):
    return folder / f"{key}-{tag}.json"


def run(a):
    import cv2

    cv2.setNumThreads(1)
    cv2.ocl.setUseOpenCL(False)
    cases, earlier, stats, _, _, _ = context(a.evidence)
    base = surfaces(a.evidence)
    if a.names and set(a.names) - cases.keys():
        raise ValueError("unknown clip")
    meta = profile(a)
    a.work.mkdir(parents=True, exist_ok=True)
    for key in a.names or sorted(cases):
        case = cases[key]
        source = (a.root20 if case["size"] == models.SIZES[0] else a.root15) / case[
            "clip"
        ]
        truth = np.memmap(source / "truth.rgba", "u1", "r").reshape(
            -1, *detail.dimensions(case["size"]), 4
        )
        patch = choose(key, truth)
        for mode in a.modes:
            for name in a.routes:
                tag = f"{mode}-{name}"
                file = item(a.work, key, tag)
                path = file.with_suffix(".rgb")
                if file.exists():
                    row = bank.load(file)
                    if (row["meta"], row["case"], row["route"], row["patch"]) != (
                        meta,
                        key,
                        tag,
                        patch,
                    ):
                        raise ValueError("different run in work folder")
                else:
                    row = render(a, source, case, tag, meta, path, patch)
                read(path, row["rgb"])
                validate(case, earlier[key], stats[key], mode, name, row, base[key])
                if not file.exists():
                    bank.write(file, row)
                print(key, tag, row["rgb"][:8], flush=True)
    if meta != profile(a):
        raise ValueError("replay or weights changed during run")


def audit(report, folder, *, reference=None):
    cases, earlier, stats, scores, _, _ = context(folder)
    base = surfaces(folder)
    meta = report["meta"]
    bank.checksums(meta["files"], BINS)
    bank.checksums(meta["weights"], bank.ROUTES[1:])
    if (
        meta["detail"] != models.digest(folder / BASE)
        or meta["colour"] != models.digest(folder / COLOUR)
        or meta["surface"] != models.digest(folder / VISIBLE)
        or report["clips"].keys() != cases.keys()
    ):
        raise ValueError("different game windows")
    if reference is not None:
        bank.validate(reference)
        if (
            reference["meta"]["pilot"]
            or meta["weights"] != reference["weights"]
            or any(
                reference["files"][k] != v
                for k, v in meta["files"].items()
                if k != "matched"
            )
        ):
            raise ValueError("different models from the scale comparison")
    rows = {}
    seen = set()
    replies = set()
    for key, case in cases.items():
        results = report["clips"][key]
        if set(results) != {f"{m}-{k}" for m in models.MODES for k in ROUTES}:
            raise ValueError("missing replay")
        patch = results["raw-gpu"]["patch"]
        table = rows[key] = {}
        for mode in models.MODES:
            role = LINK[mode]
            motion = (
                earlier[key][role]["error"][2]
                if mode == "rgss"
                else case[mode]["scores"]["full"][2]
            )
            table[role] = dict(
                scores[key][role],
                motion=motion,
                surface=base[key][0][role],
                colour=base[key][2][role],
            )
            for name in ROUTES:
                tag = f"{mode}-{name}"
                trial = results[tag]
                if trial["patch"] != patch or trial["output"] in seen:
                    raise ValueError("crop mismatch or repeated output")
                seen.add(trial["output"])
                if trial["reply"] is not None:
                    if trial["reply"] in replies:
                        raise ValueError("reused worker response")
                    replies.add(trial["reply"])
                table[tag] = validate(
                    case, earlier[key], stats[key], mode, name, trial, base[key]
                )
    return rows


def collect(work, folder):
    cases = context(folder)[0]
    result = {"clips": {}}
    for key in cases:
        outputs = result["clips"][key] = {}
        for mode in models.MODES:
            for name in ROUTES:
                tag = f"{mode}-{name}"
                path = item(work, key, tag)
                trial = bank.load(path)
                read(path.with_suffix(".rgb"), trial["rgb"])
                meta = trial.pop("meta")
                if (
                    result.setdefault("meta", meta) != meta
                    or trial.pop("case") != key
                    or trial.pop("route") != tag
                ):
                    raise ValueError("different trials")
                outputs[tag] = trial
    audit(result, folder)
    return result


def summary(rows):
    print("size mode route base", *levels.REPORT, "lower_image lower_motion")
    for size in models.SIZES:
        for mode in models.MODES:
            for arm in ("gpu", "npu"):
                for base in [arm, "matched", "full"]:
                    current = f"{mode}-trial_{arm}"
                    ref = LINK[mode] if base == "full" else f"{mode}-{base}"
                    d = np.array(
                        [
                            levels.compare(v[current], v[ref], size)
                            for k, v in rows.items()
                            if k.endswith(size)
                        ]
                    )
                    print(
                        size,
                        mode,
                        arm,
                        base,
                        *d.mean(0).round(3),
                        *(d[:, :2] < 0).sum(0),
                    )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--evidence", type=Path, default=HERE.parent / "measurements/evidence/temporal"
    )
    commands = p.add_subparsers(required=True, dest="action")
    make = commands.add_parser("run")
    make.add_argument("work", type=Path)
    for k in (*BINS, "root20", "root15", *(x + "_header" for x in bank.ROUTES[1:])):
        make.add_argument("--" + k.replace("_", "-"), type=Path, required=True)
    make.add_argument("--names", nargs="+")
    make.add_argument("--routes", nargs="+", choices=ROUTES, default=ROUTES)
    make.add_argument("--modes", nargs="+", choices=models.MODES, default=models.MODES)
    join = commands.add_parser("collect")
    join.add_argument("work", type=Path)
    join.add_argument("ledger", type=Path)
    readout = commands.add_parser("report")
    readout.add_argument("ledger", type=Path)
    readout.add_argument("--reference", type=Path)
    a = p.parse_args()
    if a.action == "run":
        run(a)
    elif a.action == "collect":
        if a.ledger.exists():
            raise FileExistsError(a.ledger)
        bank.write(a.ledger, collect(a.work, a.evidence))
    else:
        summary(
            audit(
                bank.load(a.ledger),
                a.evidence,
                reference=bank.load(a.reference) if a.reference else None,
            )
        )


if __name__ == "__main__":
    main()
