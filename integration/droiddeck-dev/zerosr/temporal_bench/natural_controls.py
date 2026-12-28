"""Isolate the learned corrections in the registered camera pan.

Use the R7 compositor for every path. The Full specialist and Lab 13
integer replies require the matched test executable from tracking_models.
The neutral run keeps all the display logic, including the history
network when enabled, but fills every spatial knot with the zero code.
"""

import argparse
import hashlib
import io
import itertools
import json
import sys
import tempfile
from pathlib import Path

import natural_motion as bench
import natural_scores as scores
import tracking_models
from hitches import neutral
from recording_pairs import _hashes
from tracking_pairs import parent

sys.path.insert(0, str(bench.here.parent / "spatial"))
try:
    import specialist_ref
finally:
    sys.path.pop(0)

ROLES = ("neutral", "full_r7", "npu13_r7")
PAN = "natural-motion-27.json"
MODELS = "tracking-models-27.json"


def residuals(folder, info, side):
    """A repeated still has the identical luma input and integer answer."""
    w, h = (2 * v // side for v in bench.OUTPUT)
    cache = {}
    with (
        (folder / "luma").open("rb") as source,
        (folder / "residuals").open("xb") as dest,
    ):
        for _ in range(bench.FRAMES):
            frame = source.read(w * h)
            if len(frame) != w * h:
                raise ValueError("incomplete grayscale frame")
            key = hashlib.sha256(frame).digest()
            if key not in cache:
                buf = io.BytesIO()
                specialist_ref.replay(info, io.BytesIO(frame), buf)
                cache[key] = buf.getvalue()
            dest.write(cache[key])
        if source.read(1):
            raise ValueError("extra grayscale frame")


def render(sheet, case, current, control, info):
    number, side, covered, history = case
    w, h = (2 * v // side for v in bench.OUTPUT)
    target = bench.sample(sheet, 2, 2)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp).resolve()
        inputs = bench.paint(sheet, number, side, covered, history, folder, None)
        with (folder / "replies").open("xb") as dst:
            neutral(w, h, bench.FRAMES, dst)
        residuals(folder, info, side)
        results = {}
        for role, exe, kind in (
            ("neutral", current, "worker"),
            ("full_r7", control, "matched"),
            ("npu13_r7", control, "specialist"),
        ):
            phase = bench.run(exe, folder, side, history, kind)
            out = folder / "output"
            results[role] = {
                "phase": phase,
                "picture": bench.digest(out),
                "metrics": bench.score(out, target, number),
            }
        return {
            "case": list(case),
            "source": hashlib.sha256(sheet).hexdigest(),
            "truth": hashlib.sha256(target).hexdigest(),
            "inputs": inputs,
            "residuals": bench.digest(folder / "residuals"),
            "results": results,
        }


def name(case):
    return "-".join(str(int(v)) for v in case) + ".json"


def generate(a):
    bank, current, control, grid20, grid15 = a.render
    info = {side: specialist_ref.plan(p) for side, p in ((4, grid20), (3, grid15))}
    if any(
        v[0] != tuple(2 * n // side for n in bench.OUTPUT) for side, v in info.items()
    ):
        raise ValueError("swapped Lab 13 plans")
    patches = bench.load_validation(bank)
    files = {"current": bench.digest(current), "control": bench.digest(control)}
    a.out.mkdir(parents=True, exist_ok=True)
    for number in range(bench.SHEETS):
        if a.sheet is not None and number != a.sheet:
            continue
        sheet = bench.source(patches, number)
        for side, covered, jitter in itertools.product(
            scores.SIDES, scores.FLAGS, scores.FLAGS
        ):
            case = number, side, covered, jitter
            dst = a.out / name(case)
            if dst.exists():
                raise FileExistsError(dst)
            row = render(sheet, case, current, control, info[side])
            with dst.open("x") as f:
                print(json.dumps(dict(files=files, **row), allow_nan=False), file=f)
            print(dst.name, flush=True)


def collect(raw, evidence):
    rows = []
    files = None
    for case in scores.schedule():
        row = json.loads((raw / name(case)).read_bytes())
        if files is None:
            files = row["files"]
        if row.pop("files") != files:
            raise ValueError("models changed during collection")
        rows.append(row)
    return {
        "motion": bench.digest(evidence / PAN),
        "models": bench.digest(evidence / MODELS),
        "files": files,
        "rows": rows,
    }


def audit(data, evidence):
    motion = parent(evidence, PAN, data["motion"])
    models = parent(evidence, MODELS, data["models"])
    base = scores.audit(motion, evidence)
    tracking_models.audit(models, evidence)
    if models["tracking"] != motion["tracking"] or data["files"] != {
        "current": motion["files"]["current"],
        "control": models["control"],
    }:
        raise ValueError("different comparison binaries")
    seen = set()
    pictures = {r["picture"] for row in base for r in row["results"].values()}
    combined = []
    for row, ref in zip(data["rows"], base, strict=True):
        case = row["case"]
        if (
            case != ref["case"]
            or list(map(type, case)) != [int, int, bool, bool]
            or row["source"] != ref["source"]
            or row["truth"] != ref["truth"]
            or row["inputs"] != {k: ref["inputs"][k] for k in ("input", "labels")}
            or set(row["results"]) != set(ROLES)
        ):
            raise ValueError("unmatched source, target, schedule or control")
        _hashes(row["residuals"])
        if row["residuals"] in seen:
            raise ValueError("reused residual stream")
        seen.add(row["residuals"])
        gpu = ref["results"]["gpu"]
        for role, result in row["results"].items():
            energy = scores.check_scores(result, case[-1], exact=role != "full_r7")
            if result["phase"] != gpu["phase"] or energy != gpu["metrics"][0][3]:
                raise ValueError("different registration or phase decisions")
            if result["picture"] in pictures:
                raise ValueError("duplicate picture in the control set")
            pictures.add(result["picture"])
        combined.append(dict(ref, results={**ref["results"], **row["results"]}))
    return combined


def summary(rows, key, role, reference="neutral"):
    """Count sheets separately from the pooled pan errors. Ties win neither."""
    batch = [r["results"] for r in rows if tuple(r["case"][1:]) == key]
    selected = [b[role] for b in batch]
    rest = scores.pool(selected, "rest")
    pan = scores.pool(selected, "pan")
    start, stop = scores.TIMES["pan"]
    frames = slice(start - bench.FIRST, stop - bench.FIRST)

    def total(trial, field):
        return sum(frame[field] for frame in trial["metrics"][frames])

    wins = tuple(
        sum(total(b[role], i) < total(b[reference], i) for b in batch) for i in (0, 1)
    )
    return rest, pan, wins


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--collect", type=Path)
    parser.add_argument("--sheet", type=int, choices=range(bench.SHEETS))
    inputs = ("bank", "current", "control", "grid20", "grid15")
    parser.add_argument(
        "--render", metavar=tuple(k.upper() for k in inputs), nargs=5, type=Path
    )
    a = parser.parse_args()
    if a.render:
        if a.collect:
            parser.error("render first, then collect")
        generate(a)
        return
    if a.sheet is not None:
        parser.error("--sheet requires --render")
    evidence = a.out.parent
    data = collect(a.collect, evidence) if a.collect else json.loads(a.out.read_bytes())
    rows = audit(data, evidence)
    if a.collect:
        with a.out.open("x") as f:
            print(json.dumps(data, allow_nan=False, separators=(",", ":")), file=f)
    print(
        "side area history role rest_dB pan_dB pan_change pan_contrast pan_unaligned "
        "lower_image_than_neutral lower_change_than_neutral"
    )
    for key in itertools.product(scores.SIDES, scores.FLAGS, scores.FLAGS):
        for role in (*ROLES, "gpu", "npu", "full"):
            rest, pan, wins = summary(rows, key, role)
            print(
                *key,
                role,
                *[
                    round(v, 4)
                    for v in (
                        rest["psnr"],
                        pan["psnr"],
                        pan["motion"],
                        pan["contrast"],
                        pan["other"],
                    )
                ],
                *wins,
            )


if __name__ == "__main__":
    main()
