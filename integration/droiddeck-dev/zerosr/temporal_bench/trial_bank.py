"""Check a fixed pair of continuous networks against R8 and Lab 13 Full.

Render the nominal target once per camera and share it across all shapes.
Centered and four-phase inputs differ. Both continuous pairs run on the
same sampled views per case. No games or handset are required.
"""

import argparse
import hashlib
import itertools
import json
import math
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import tracking_holdout as h
import trial_surface as surfaces

CAMERAS = (
    ("town_pan", 710239, 61),
    ("forest_strafe", 712783, 45),
    ("scrub_walk", 713023, 38),
    ("mix_turn", 715913, 72),
)
PILOT = (("forest_walk", 400103, 40),)
SIZES = (
    (896, 504),
    (672, 378),
    (897, 503),
    (671, 379),
    (775, 436),
    (448, 252),
    (1229, 691),
    (997, 625),
    (811, 756),
    (1344, 466),
)
EVENTS = ("centered", "clean")
REFERENCES = ("truth.rgba", "flow.bin", "id.bin")
ROUTES = ("full", "gpu", "npu", "trial_gpu", "trial_npu")
# Arguments after the scorer are the executable and the optional integer worker.
KEYS = {
    "full": ("full", None),
    "gpu": ("current", None),
    "npu": ("current", "worker"),
    "trial_gpu": ("trial", None),
    "trial_npu": ("current", "trial_worker"),
}
BINS = (
    "render",
    "score",
    "full",
    "check_full",
    "current",
    "worker",
    "trial",
    "trial_worker",
)
VERSION = 1


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def sha(data):
    return hashlib.sha256(
        json.dumps(
            data, separators=(",", ":"), sort_keys=True, allow_nan=False
        ).encode()
    ).hexdigest()


def header(pilot):
    return {
        "version": VERSION,
        "pilot": pilot,
        "output": list(h.OUT),
        "frames": h.COUNT,
        "first": h.hitches.FIRST,
        "metrics": list(h.OUTPUT),
        "cameras": [list(z) for z in (PILOT if pilot else CAMERAS)],
        "sizes": [list(z) for z in SIZES],
    }


def checksums(files, keys):
    require(
        set(files) == set(keys) and len(set(files.values())) == len(keys),
        "missing or reused files",
    )
    for z in files.values():
        require(
            isinstance(z, str) and re.fullmatch(r"[a-f0-9]{64}", z),
            "invalid content digest",
        )


def cases(pilot):
    for i in range(1 if pilot else len(CAMERAS)):
        for j, (w, t) in enumerate(SIZES):
            if pilot and j not in (0, 9):
                continue
            for b, event in itertools.product((False, True), EVENTS):
                yield i, j, b, event


def key(case):
    i, j, b, event = case
    return f"{i}-{j}-{int(b)}-{event}"


def validate_row(row, case):
    _i, j, _, event = case
    require(
        row["case"] == list(case)
        and all(type(x) is type(y) for x, y in zip(row["case"], case, strict=True)),
        "different input",
    )
    proof = row["crop"]
    x, y, w, t = proof["box"]
    require(
        proof["frame"] == FRAME
        and all(type(z) is int for z in proof["box"])
        and 0 <= x <= h.OUT[0] - w
        and 0 <= y <= h.OUT[1] - t
        and (w, t) == CROP
        and isinstance(proof["rgb"], str)
        and re.fullmatch(r"[0-9a-f]{64}", proof["rgb"]),
        "invalid sample",
    )
    checksums(row["inputs"], ("in.rgba", "labels.txt"))
    checksums(row["reference"], REFERENCES)
    checksums(row["packets"], ("npu", "trial_npu"))
    checksums(row["repeat"], ROUTES)
    out = row["results"]
    require(set(out) == set(ROUTES), "missing a route")
    for tag, data in out.items():
        pic, phase, metrics, tracked = data
        require(pic == row["repeat"][tag], "different output on repeat")
        require(
            type(tracked) is int
            and 0 < tracked <= (h.COUNT - h.hitches.FIRST) * math.prod(h.OUT),
            "bad sample count",
        )
        require(tracked == out["full"][-1], "different sites")
        require(
            len(metrics) == len(h.OUTPUT)
            and all(math.isfinite(y) for y in metrics)
            and min(metrics[0], metrics[1], metrics[3]) > 0,
            "invalid score",
        )
        n = h.COUNT - 7 if event == "clean" else 0
        require(len(phase) == n and not set(phase) - set("0123"), "missing phase trace")
        if tag != "full":
            require(phase == out["gpu"][1], "different phase decision")
    expected = out["full"][0] if j == 0 else None
    require(row["crosscheck"] == expected, "missing independent Full check")
    if "surfaces" in row:
        surfaces.validate(row["surfaces"], h.OUT, ROUTES)
    return row


def validate(report):
    meta = report["meta"]
    pilot = meta["pilot"]
    require(type(pilot) is bool and meta == header(pilot), "different experiment")
    checksums(report["files"], BINS)
    checksums(report["weights"], ROUTES[1:])
    ref = {}
    boxes = {}
    inputs = {}
    active = {"surfaces" in r for r in report["rows"]}
    require(len(active) == 1, "incomplete surface tests")
    truth = {}
    for case, row in zip(cases(pilot), report["rows"], strict=True):
        validate_row(row, case)
        i, _j, _b, _ev = case
        require(
            ref.setdefault(i, row["reference"]) == row["reference"], "reference drift"
        )
        require(
            boxes.setdefault(i, row["crop"]["box"]) == row["crop"]["box"],
            "moved sample",
        )
        if "surfaces" in row:
            for group, values in row["surfaces"]["full"].items():
                signature = values[0], values[2] if values[0] else None
                require(
                    truth.setdefault((i, group), signature) == signature,
                    "changed tile group",
                )
        u = row["inputs"]["in.rgba"]
        require(u not in inputs, "reused projection")
        inputs[u] = case
    return report


def write(file, record):
    tmp = file.with_suffix(".tmp")
    with tmp.open("w") as f:
        json.dump(record, f, allow_nan=False, separators=(",", ":"))
        f.write("\n")
    tmp.replace(file)


def load(file):
    return json.loads(file.read_bytes())


def texture(camera, render, folder):
    scene, seed, fps = camera
    out = folder / "tex"
    out.mkdir()
    subprocess.run(
        [sys.executable, "-c", h.pairs.PATCH, str(seed), h.pairs.TEXTURES, out],
        stdout=sys.stderr,
        check=True,
    )
    return SimpleNamespace(render=render.resolve(), seeds={scene: seed}), scene, fps


# Display one interior draw across all ratios. Choose the rectangle once, using
# only the target and a fixed preference for mixed detail near the centre.
FRAME = 24
CROP = (192, 120)
PICTURES = ("truth", *ROUTES)


def frame(path):
    w, t = h.OUT
    require(path.stat().st_size == w * t * 4 * h.COUNT, "wrong movie length")
    return np.memmap(path, "u1", "r", shape=(h.COUNT, t, w, 4))[FRAME, :, :, :3]


def rectangle(rgb):
    w, t = h.OUT
    require(rgb.shape == (t, w, 3), "wrong target")
    y = (rgb.astype(np.int16) @ [1, 2, 1]) // 4
    slopes = np.maximum(
        np.abs(np.diff(y, axis=0))[:, :-1], np.abs(np.diff(y, axis=1))[:-1]
    )

    # Judge only the central 64 by 40 so the same region works in a tiny file.
    def rank(point):
        x, v = point
        window = slopes[v - 20 : v + 20, x - 32 : x + 32]
        hits = int(((window > 4) & (window <= 96)).sum())
        flat = int((window <= 2).sum())
        return min(hits, flat * 2) * 16 - abs(x - w // 2) - abs(v - t // 2)

    points = itertools.product(
        range(w // 4, w * 3 // 4 + 1, 42), range(t // 2 - 180, t // 2 + 181, 30)
    )
    x, v = max(points, key=rank)
    return [x - CROP[0] // 2, v - CROP[1] // 2, *CROP]


def crop(path, box):
    x, y, w, t = box
    return frame(path)[y : y + t, x : x + w].tobytes()


def store_crop(file, block, box):
    require(len(block) == math.prod(CROP) * 3 * len(PICTURES), "short RGB")
    tmp = file.with_suffix(".part")
    tmp.write_bytes(block)
    tmp.replace(file)
    return {"frame": FRAME, "box": box, "rgb": hashlib.sha256(block).hexdigest()}


def read_crop(file, proof):
    block = file.read_bytes()
    require(
        len(block) == math.prod(CROP) * 3 * len(PICTURES)
        and proof["rgb"] == hashlib.sha256(block).hexdigest(),
        "changed RGB",
    )
    return np.frombuffer(block, "u1").reshape(len(PICTURES), *CROP[::-1], 3)


def match_tables(program, header, *, integer):
    """Match the folded-network tables in the little-endian host replay.

    The compiler may inline small slope constants. Check all six terms in
    the large kernel arrays and keep hashes for the complete artifacts.
    """
    required = (
        {
            "kKnotW0": 6 * 25 * 32,
            "kKnotW1": 6 * 288 * 16,
            "kKnotW2": 6 * 144 * 16,
            "kKnotHead": 6 * 16 * 4,
        }
        if integer
        else {"kZsrWeights": 6 * 485 * 4}
    )
    source = header.read_text()
    binary = program.read_bytes()
    for name, count in required.items():
        arrays = re.findall(
            r"static const float " + name + r"\[[^;]*?=([^;]*);", source
        )
        require(len(arrays) == 1, f"{header} has no unique {name}")
        words = re.findall(r"(-?\d\.\d+e[+-]\d+)f", arrays[0])
        values = np.array(words, dtype="<f4")
        require(
            len(values) == count and np.isfinite(values).all(),
            f"bad {name} in {header}",
        )
        require(
            values.tobytes() in binary, f"{program} does not contain {header} {name}"
        )


def match_programs(a):
    for tag in ROUTES[1:]:
        chain, worker = KEYS[tag]
        match_tables(
            getattr(a, worker or chain),
            getattr(a, tag + "_header"),
            integer=worker is not None,
        )


def fingerprints(args):
    return {
        "meta": header(args.pilot),
        "files": {k: h.hitches.sha(getattr(args, k)) for k in BINS},
        "weights": {k: h.hitches.sha(getattr(args, k + "_header")) for k in ROUTES[1:]},
    }


def play(a):
    start = time.monotonic()
    common = fingerprints(a)
    match_programs(a)
    checksums(common["files"], BINS)
    checksums(common["weights"], ROUTES[1:])
    print("bank", sha(common), flush=True)
    a.folder.mkdir(parents=True, exist_ok=True)
    for c, camera in enumerate(PILOT if a.pilot else CAMERAS):
        if a.camera is not None and a.camera != c:
            continue
        with tempfile.TemporaryDirectory() as tmp:
            stream = Path(tmp)
            scratch = stream / "play"
            scratch.mkdir()
            ctx, scene, fps = texture(camera, a.render, stream)
            reference = None
            for case in cases(a.pilot):
                i, j, coverage, event = case
                if i != c or (a.sizes and j not in a.sizes):
                    continue
                filename = a.folder / (key(case) + ".json")
                picture = filename.with_suffix(".rgb")
                if filename.exists():
                    previous = load(filename)
                    require(previous["run"] == common, "input or program changed")
                    validate_row(previous["row"], case)
                    require(
                        ("surfaces" in previous["row"]) == a.surfaces,
                        "changed surface test",
                    )
                    read_crop(picture, previous["row"]["crop"])
                    continue
                size = SIZES[j]
                src = h.inputs(
                    ctx,
                    scene,
                    fps,
                    size,
                    coverage,
                    event == "clean",
                    stream,
                    reference is None,
                )
                if reference is None:
                    reference = {k: h.hitches.sha(stream / k) for k in REFERENCES}
                    box = rectangle(frame(stream / REFERENCES[0]))
                    base = crop(stream / REFERENCES[0], box)
                    if a.surfaces:
                        contrast = surfaces.Target(
                            surfaces.movie(
                                stream / REFERENCES[0], h.OUT, h.COUNT, FRAME
                            )
                        )
                block = bytearray(base)
                row = {
                    "case": list(case),
                    "inputs": src,
                    "reference": reference,
                    "results": {},
                    "repeat": {},
                    "packets": {},
                    "crosscheck": None,
                }
                if a.surfaces:
                    row["surfaces"] = {}
                for tag, (exe, worker) in KEYS.items():
                    if worker:
                        row["packets"][tag] = h.replies(
                            stream, getattr(a, worker), size
                        )

                    def replay(
                        program,
                        worker=worker,
                        size=size,
                        event=event,
                        j=j,
                        tag=tag,
                        c=c,
                        stream=stream,
                        scratch=scratch,
                    ):
                        return h.replay(
                            program,
                            a.score,
                            stream,
                            scratch,
                            size,
                            event,
                            c * len(SIZES) + j,
                            tag == "full",
                            bool(worker),
                        )

                    res = replay(getattr(a, exe))
                    again = replay(getattr(a, exe))
                    require(again == res, f"{key(case)} {tag} changed on repeat")
                    block.extend(crop(scratch / "out", box))
                    if a.surfaces:
                        row["surfaces"][tag] = contrast.score(
                            surfaces.movie(scratch / "out", h.OUT, h.COUNT, FRAME), size
                        )
                    row["results"][tag] = res
                    row["repeat"][tag] = again[0]
                    if tag == "full" and j == 0:
                        # Exercise an independent implementation of the two-pass 3:2 head.
                        alternate = replay(a.check_full)
                        require(alternate == res, "Full implementations disagree")
                        row["crosscheck"] = alternate[0]
                    print(
                        key(case),
                        tag,
                        *res[2],
                        round(time.monotonic() - start, 2),
                        flush=True,
                    )
                require(
                    src == {k: h.hitches.sha(stream / k) for k in src}, "mutated source"
                )
                row["crop"] = store_crop(picture, block, box)
                write(filename, {"run": common, "row": validate_row(row, case)})
            if reference:
                require(
                    reference == {k: h.hitches.sha(stream / k) for k in REFERENCES},
                    "mutated target",
                )
    require(fingerprints(a) == common, "a program changed during the run")


def collect(folder, pilot):
    common = None
    rows = []
    targets = {}
    for case in cases(pilot):
        rec = load(folder / (key(case) + ".json"))
        if common is None:
            common = rec["run"]
        require(
            common == rec["run"] and common["meta"]["pilot"] == pilot,
            "different bank or program",
        )
        data = read_crop(folder / (key(case) + ".rgb"), rec["row"]["crop"])
        require(
            np.array_equal(targets.setdefault(case[0], data[0]), data[0]),
            "different truth",
        )
        rows.append(rec["row"])
    return validate(dict(**common, rows=rows))


def table(report):
    """Group direct and covered results by presentation, network and camera."""
    rows = validate(report)["rows"]
    desc = np.array(
        [
            [i, j, int(b), int(ev == "clean")]
            for i, j, b, ev in (r["case"] for r in rows)
        ]
    )
    data = {
        k: np.array([r["results"][k][2] for r in rows], dtype=np.float64)
        for k in ROUTES
    }
    return desc, data


def difference(first, second):
    result = 100.0 * (first - second)
    result[:, (0, 1, 3)] /= second[:, (0, 1, 3)]
    return result


def summary(report, by_size=False):
    desc, data = table(report)
    routes = ROUTES[1:]
    print(
        "network reference mode input shape cases image% motion% detail_pp unblurred% image_wins motion_wins worst_image% worst_motion%"
    )
    for tag in routes:
        references = ["full"]
        if tag.startswith("trial_"):
            references.append(tag.removeprefix("trial_"))
        for ref in references:
            diff = difference(data[tag], data[ref])
            for mode, event in enumerate(("centered", "jitter")):
                for aa, source in enumerate(("direct", "coverage", "all")):
                    mask = desc[:, 3] == mode
                    if aa != 2:
                        mask &= desc[:, 2] == aa
                    for size in [
                        -1,
                        *(range(len(SIZES)) if by_size and aa < 2 else ()),
                    ]:
                        batch = (
                            diff[mask]
                            if size < 0
                            else diff[mask & (desc[:, 1] == size)]
                        )
                        if len(batch):
                            print(
                                tag,
                                ref,
                                event,
                                source,
                                "all" if size < 0 else h.shape(SIZES[size]),
                                len(batch),
                                *batch.mean(0).round(4),
                                *(batch[:, :2] < 0).sum(0),
                                *batch[:, :2].max(0).round(4),
                            )
    for tag in ("full", "gpu"):
        votes = [v["results"][tag][1][h.hitches.FIRST - 7 :] for v in report["rows"]]
        print(
            tag,
            "wrong rotation",
            sum(ch != "0" for seq in votes for ch in seq),
            "of",
            sum(map(len, votes)),
        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    cmds = p.add_subparsers(dest="cmd", required=True)
    render = cmds.add_parser("run")
    gather = cmds.add_parser("collect")
    score = cmds.add_parser("report")
    for command in (render, gather):
        command.add_argument("folder", type=Path)
        command.add_argument(
            "--pilot", action="store_true", help="one separate camera and two shapes"
        )
    for command in (gather, score):
        command.add_argument("ledger", type=Path)
        command.add_argument(
            "--sizes", action="store_true", help="also break down by render size"
        )
    for k in [*BINS, *(k + "_header" for k in ROUTES[1:])]:
        render.add_argument("--" + k.replace("_", "-"), type=Path, required=True)
    render.add_argument(
        "--surfaces",
        action="store_true",
        help="measure excess grid and lost detail against the reference",
    )
    render.add_argument("--camera", type=int, choices=range(len(CAMERAS)))
    render.add_argument("--sizes", type=int, choices=range(len(SIZES)), nargs="+")
    a = p.parse_args()
    if a.cmd == "run":
        play(a)
    else:
        if a.cmd == "collect":
            if a.ledger.exists():
                p.error("choose a new ledger")
            report = collect(a.folder, a.pilot)
            write(a.ledger, report)
        else:
            report = load(a.ledger)
        summary(report, a.sizes)


if __name__ == "__main__":
    main()
