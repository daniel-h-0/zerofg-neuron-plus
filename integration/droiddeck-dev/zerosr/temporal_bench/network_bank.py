"""Separate the network from the display on an existing trial_bank.

Re-render the same bytes and use the R8 tracker, accumulator, sharpening
and colour handling throughout. Compare Grid Full through this display
to both continuous pairs and neutral full-strength knot packets. Also
check both routes at zero strength, independently of the measured scores.
"""

import argparse
import hashlib
import math
import re
import tempfile
import time
from functools import lru_cache
from pathlib import Path

import numpy as np
import trial_bank as bank
from trial_bank import h, require

ADDED = ("zero", "matched")
TOOLS = ("render", "score", "current", "matched", "direct")


def meta(source, tools):
    bank.validate(source)
    bank.checksums(tools, TOOLS)
    require(
        all(source["files"][k] == tools[k] for k in TOOLS[:3]),
        "control programs changed",
    )
    require(
        all("surfaces" in row for row in source["rows"]), "reference masks required"
    )
    return {"version": 2, "bank": bank.sha(source), "files": tools}


@lru_cache(maxsize=len(bank.SIZES))
def blank(j):
    return h.hitches.neutral(*bank.SIZES[j], h.COUNT)


def validate_row(ref, row):
    require(bank.sha(ref["case"]) == bank.sha(row["case"]), "changed input case")
    for k in ("inputs", "reference"):
        require(row[k] == ref[k], "different rendered " + k)
    require(row["r8"] == ref["results"]["gpu"], "different R8 replay")
    require(row.get("neutral") == blank(ref["case"][1]), "changed neutral knots")
    off = row.get("disabled")
    require(
        isinstance(off, list)
        and len(off) == 2
        and off[0] == off[1]
        and re.fullmatch("[a-f0-9]{64}", off[0]),
        "zero-strength parity",
    )
    require(
        all(set(row[k]) == set(ADDED) for k in ("results", "surfaces", "repeat")),
        "extra or missing controls",
    )
    for tag in ADDED:
        sha, phase, score, count = row["results"][tag]
        require(
            re.fullmatch("[a-f0-9]{64}", sha) and row["repeat"][tag] == sha,
            "unequal control",
        )
        require(phase == row["r8"][1] and count == row["r8"][-1], "different tracking")
        require(
            len(score) == len(h.OUTPUT)
            and all(map(math.isfinite, score))
            and min(score[0], score[1], score[3]) > 0,
            "invalid score",
        )
    require(
        row["crosscheck"]
        == (row["results"]["matched"][0] if row["case"][1] == 0 else None),
        "missing direct head",
    )
    bank.surfaces.validate(
        {**ref["surfaces"], **row["surfaces"]}, h.OUT, (*bank.ROUTES, *ADDED)
    )
    require(re.fullmatch("[a-f0-9]{64}", row["rgb"]), "invalid control picture")
    return row


def validate(source, data):
    require(data["meta"] == meta(source, data["meta"]["files"]), "wrong trial bank")
    for ref, item in zip(source["rows"], data["rows"], strict=True):
        validate_row(ref, item)
    return data


def rgb(file, row):
    block = file.read_bytes()
    require(
        len(block) == math.prod(bank.CROP) * 3 * len(ADDED)
        and hashlib.sha256(block).hexdigest() == row["rgb"],
        "changed control pictures",
    )
    return np.frombuffer(block, "u1").reshape(len(ADDED), *bank.CROP[::-1], 3)


def collect(source, folder):
    common = None
    rows = []
    for ref in source["rows"]:
        name = folder / (bank.key(ref["case"]) + ".json")
        saved = bank.load(name)
        if common is None:
            common = saved["meta"]
        require(saved["meta"] == common, "mixed controls")
        rgb(name.with_suffix(".rgb"), saved["row"])
        rows.append(saved["row"])
    return validate(source, {"meta": common, "rows": rows})


def play(source, a):
    def pins():
        return {k: h.hitches.sha(getattr(a, k)) for k in TOOLS}

    start = time.monotonic()
    common = meta(source, pins())
    a.folder.mkdir(parents=True, exist_ok=True)
    for c, camera in enumerate(source["meta"]["cameras"]):
        if a.camera is not None and a.camera != c:
            continue
        with tempfile.TemporaryDirectory() as temp:
            stream = Path(temp)
            scratch = stream / "play"
            scratch.mkdir()
            ctx, scene, fps = bank.texture(camera, a.render, stream)
            reference = None
            for ref in source["rows"]:
                i, j, aa, event = ref["case"]
                if i != c or (a.sizes and j not in a.sizes):
                    continue
                name = a.folder / (bank.key(ref["case"]) + ".json")
                picture = name.with_suffix(".rgb")
                if name.exists():
                    prev = bank.load(name)
                    require(prev["meta"] == common, "changed program or ledger")
                    rgb(picture, validate_row(ref, prev["row"]))
                    continue
                size = bank.SIZES[j]
                inputs = h.inputs(
                    ctx,
                    scene,
                    fps,
                    size,
                    aa,
                    event == "clean",
                    stream,
                    reference is None,
                )
                if reference is None:
                    reference = {k: h.hitches.sha(stream / k) for k in bank.REFERENCES}
                    target = bank.surfaces.Target(
                        bank.surfaces.movie(
                            stream / bank.REFERENCES[0], h.OUT, h.COUNT, bank.FRAME
                        )
                    )
                require(
                    inputs == ref["inputs"] and reference == ref["reference"],
                    "different renderer",
                )

                def replay(
                    program,
                    control=None,
                    size=size,
                    event=event,
                    j=j,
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
                        c * len(bank.SIZES) + j,
                        False,
                        False,
                        control=control,
                    )

                # With grid strength zero, both display paths also switch off
                # quiet-area attenuation in single mode. Use only for parity.
                left = replay(a.matched, "full_zero")
                right = replay(a.current, "any_zero")
                require(left == right, "different zero-strength paths")
                current = replay(a.current)
                require(current == ref["results"]["gpu"], "different R8 replay")
                row = {
                    "case": ref["case"],
                    "inputs": inputs,
                    "reference": reference,
                    "r8": current,
                    "disabled": [left[0], right[0]],
                    "results": {},
                    "repeat": {},
                    "surfaces": {},
                    "crosscheck": None,
                }
                block = bytearray()
                for name_id, control in (("zero", "neutral"), ("matched", "matched")):
                    value = replay(a.matched, control)
                    if name_id == "zero":
                        # The adapter's regular knot path must match production.
                        row["neutral"] = h.hitches.sha(scratch / "matched")
                        again = replay(a.current, control)
                        require(
                            h.hitches.sha(scratch / "matched") == row["neutral"],
                            "different neutral inputs",
                        )
                    else:
                        again = replay(a.matched, control)
                    require(value == again, "control mismatch " + name_id)
                    row["results"][name_id] = value
                    row["repeat"][name_id] = again[0]
                    row["surfaces"][name_id] = target.score(
                        bank.surfaces.movie(
                            scratch / "out", h.OUT, h.COUNT, bank.FRAME
                        ),
                        size,
                    )
                    block.extend(bank.crop(scratch / "out", ref["crop"]["box"]))
                if j == 0:
                    other = replay(a.direct, "matched")
                    require(
                        other == row["results"]["matched"], "independent direct head"
                    )
                    row["crosscheck"] = other[0]
                require(
                    inputs == {k: h.hitches.sha(stream / k) for k in inputs},
                    "mutated source",
                )
                row["rgb"] = hashlib.sha256(block).hexdigest()
                validate_row(ref, row)
                tmp = picture.with_suffix(".part")
                tmp.write_bytes(block)
                tmp.replace(picture)
                bank.write(name, {"meta": common, "row": row})
                print(
                    name.stem,
                    *row["results"]["matched"][2],
                    round(time.monotonic() - start, 2),
                    flush=True,
                )
            if reference is not None:
                require(
                    reference == {k: h.hitches.sha(stream / k) for k in reference},
                    "mutated truth",
                )
    require(pins() == common["files"], "program changed during replay")


def summary(source, data, by_size=False):
    validate(source, data)
    desc, scores = bank.table(source)
    for tag in ADDED:
        scores[tag] = np.array([r["results"][tag][2] for r in data["rows"]])
    _, shape, provided, mode = desc.T
    print(
        "route reference mode input size n image% motion% detail_pp raw% image_wins motion_wins"
    )
    for test in ("matched", "gpu", "npu", "trial_gpu", "trial_npu"):
        for base in ["full", "zero"] if test == "matched" else ["matched", "zero"]:
            delta = bank.difference(scores[test], scores[base])
            for moving, label in enumerate(["single", "jitter"]):
                for aa, light in enumerate(["direct", "coverage"]):
                    for size in [-1, *sorted(set(shape))] if by_size else [-1]:
                        mask = (
                            (mode == moving)
                            & (provided == aa)
                            & ((shape == size) | (size == -1))
                        )
                        s = "all" if size < 0 else h.shape(bank.SIZES[size])
                        rows = delta[mask]
                        print(
                            test,
                            base,
                            label,
                            light,
                            s,
                            len(rows),
                            *(f"{x:+.4f}" for x in rows.mean(0)),
                            *(rows[:, :2] < 0).sum(0),
                        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("bank", type=Path)
    commands = p.add_subparsers(dest="action", required=True)
    make = commands.add_parser("run")
    make.add_argument("folder", type=Path)
    for key in TOOLS:
        make.add_argument("--" + key, required=True, type=Path)
    make.add_argument("--camera", type=int, choices=range(len(bank.CAMERAS)))
    make.add_argument("--sizes", type=int, choices=range(len(bank.SIZES)), nargs="+")
    for key in ("collect", "show"):
        section = commands.add_parser(key)
        if key == "collect":
            section.add_argument("folder", type=Path)
        section.add_argument("data", type=Path)
        section.add_argument("--by-size", action="store_true")
    a = p.parse_args()
    source = bank.load(a.bank)
    if a.action == "run":
        play(source, a)
        return
    if a.action == "collect":
        if a.data.exists():
            raise FileExistsError(a.data)
        data = collect(source, a.folder)
        bank.write(a.data, data)
    summary(source, bank.load(a.data), a.by_size)


if __name__ == "__main__":
    main()
