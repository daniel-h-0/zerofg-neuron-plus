"""Record lossless aligned luminance strips for the translation test."""

import argparse
import base64
import hashlib
import itertools
import json
import tempfile
import zlib
from pathlib import Path

import natural_controls as controls
import natural_motion as pan
import natural_scores as scores
import numpy as np
from recording_pairs import _hashes

# Labels describe the reference crops, selected without predictions.
PATCHES = {
    1: {84: "Hair", 37: "Weave", 36: "Soft light"},
    7: {15: "Timber", 80: "Water", 8: "Haze"},
    2: {36: "Knit", 148: "Gradient", 35: "Strands"},
    6: {95: "Clouds", 12: "Foam", 137: "Streaks"},
    4: {170: "Mist", 131: "Cloth", 67: "Leaves"},
}
ROUTES = {
    "full": ("full", "full"),
    "gpu": ("current", "gpu"),
    "npu": ("current", "worker"),
    "matched": ("control", "matched"),
    "special": ("control", "specialist"),
    "zero": ("current", "worker"),
}
CHECKS = {"full": "check_full", "matched": "check_control"}
BINARIES = ("full", "current", "worker", "control", *CHECKS.values())


def extract(picture, number, i):
    # Keep a pixel around the measured interior for the four-neighbour error.
    pad = pan.EDGE - 1
    left = pan.LEFT + pan.travel(number, i)
    parts = []
    for index in PATCHES[number]:
        row, col = divmod(index, pan.COLS)
        y, x = pan.TOP + row * pan.HEIGHT, left + col * pan.WIDTH
        parts.append(
            picture[y + pad : y + pan.HEIGHT - pad, x + pad : x + pan.WIDTH - pad]
        )
    return np.stack(parts)


def track(path, number):
    raw = np.memmap(path, "u1", "r", shape=(pan.FRAMES, *reversed(pan.OUTPUT), 4))
    strips = []
    for i in range(pan.FIRST - 1, pan.FRAMES):
        a = extract(raw[i], number, i)
        if not np.all(a[..., :3] == a[..., :1]):
            raise ValueError("a single luma byte cannot represent this output")
        strips.append(a[..., 0])
    return np.stack(strips, axis=1)


def verify_repeat(case, results, checks):
    if set(checks) != set(CHECKS):
        raise ValueError("missing independent Full replay")
    for role in CHECKS:
        if checks[role] != results[role]:
            raise ValueError(
                f"Full replays disagree on {role} at {case}. "
                f"First {results[role]}, second {checks[role]}"
            )


def capture(sheet, case, files, binaries, info, ref, control):
    number, side, area, history = case
    truth = pan.sample(sheet, 2, 2)
    identity = {
        "source": hashlib.sha256(sheet).hexdigest(),
        "truth": hashlib.sha256(truth).hexdigest(),
    }
    results = {}
    checks = {}
    strips = {"reference": extract(truth, number, 0)}
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp).resolve()
        inputs = pan.paint(
            sheet, number, side, area, history, folder, binaries["worker"]
        )
        controls.residuals(folder, info, side)
        if (
            any(ref[k] != v or control[k] != v for k, v in identity.items())
            or inputs != ref["inputs"]
            or {k: v for k, v in inputs.items() if k != "replies"} != control["inputs"]
            or pan.digest(folder / "residuals") != control["residuals"]
        ):
            raise ValueError(
                "different reference frame, camera, projection or integer replies"
            )
        for role, (exe, kind) in ROUTES.items():
            if role == "zero":
                with (folder / "replies").open("wb") as dst:
                    controls.neutral(
                        *(2 * i // side for i in pan.OUTPUT), pan.FRAMES, dst
                    )
            phase = pan.run(binaries[exe], folder, side, history, kind)
            expected = ref["results"]["full" if role == "full" else "gpu"]["phase"]
            if phase != expected:
                raise ValueError(
                    f"changed phase decisions {case} {role} {phase!r}, expected {expected!r}"
                )
            output = folder / "output"
            strips[role] = track(output, number)
            results[role] = {"phase": phase, "picture": pan.digest(output)}
            if role in CHECKS:
                verifier = binaries[CHECKS[role]]
                output.unlink()
                phase = pan.run(verifier, folder, side, history, kind)
                checks[role] = {"phase": phase, "picture": pan.digest(output)}
        verify_repeat(case, results, checks)
    record = dict(
        files=files,
        case=case,
        **identity,
        inputs=inputs,
        results=results,
        checks=checks,
        patches=list(PATCHES[number]),
        digests={
            name: hashlib.sha256(data).hexdigest() for name, data in strips.items()
        },
    )
    return dict(metadata=json.dumps(record, sort_keys=True), **strips)


ORDER = ("zero", "matched", "special", "gpu", "npu", "full")
BASE_COUNT = len(ORDER)
KEYS = {
    name: (sheet, i)
    for sheet, labels in PATCHES.items()
    for i, name in enumerate(labels.values())
}
HEIGHT, WIDTH = pan.HEIGHT - 2 * pan.EDGE + 2, pan.WIDTH - 2 * pan.EDGE + 2
COUNT = pan.FRAMES - pan.FIRST + 1


def compress(src):
    raw = np.ascontiguousarray(src, dtype="u1").tobytes()
    return base64.b64encode(zlib.compress(raw, 6)).decode("ascii")


def encode(stack, ref):
    # Difference against a previously saved image. Store all 8 bits.
    # Selection is per picture, so a repeated frame costs almost nothing.
    if stack.shape not in ((6, COUNT, *ref.shape), (8, COUNT, *ref.shape)):
        raise ValueError("expected six control routes and optionally two trials")
    payload = bytearray()
    prior = [ref]
    for route in stack:
        start = len(prior)
        for i, frame in enumerate(route):
            choices = [0]
            if i:
                choices.append(len(prior) - 1)
            if i >= 4:
                choices.append(len(prior) - 4)
            choices.extend(range(i + 1, start, len(route)))
            if i >= 2:
                choices.append(len(prior) - 2)
            if i >= 3:
                choices.append(len(prior) - 3)
            j = min(
                choices, key=lambda k: int(np.abs(frame.astype("i2") - prior[k]).sum())
            )
            payload.append(j)
            payload.extend((frame - prior[j]).tobytes())
            prior.append(frame)
    code = compress(np.frombuffer(payload, dtype="u1"))
    if not np.array_equal(stack, decode(code, ref, len(stack))):
        raise ValueError("strip failed lossless check")
    return code


def decode(encoded, ref, routes=BASE_COUNT):
    if routes not in (len(ORDER), len(ORDER) + 2):
        raise ValueError("unknown route count")
    seq = np.frombuffer(zlib.decompress(base64.b64decode(encoded)), dtype="u1")
    seq = seq.reshape(routes * COUNT, 1 + ref.size)
    decoded = [ref]
    for row in seq:
        decoded.append(decoded[row[0]] + row[1:].reshape(ref.shape))
    return np.stack(decoded[1:]).reshape(routes, COUNT, *ref.shape)


def read(folder, case, index, expected):
    path = (folder / controls.name(case)).with_suffix(".npz")
    with np.load(path, allow_pickle=False) as data:
        meta = json.loads(str(data["metadata"]))
        if (
            set(data.files) != {*ROUTES, "reference", "metadata"}
            or meta["case"] != list(case)
            or set(meta["results"]) != set(ORDER)
        ):
            raise ValueError("unexpected clip")
        verify(meta, expected)

        def one(name):
            group = data[name]
            if (
                len(group) != len(PATCHES[case[0]])
                or group.dtype != np.uint8
                or hashlib.sha256(group).hexdigest() != meta["digests"][name]
            ):
                raise ValueError("missing or altered region")
            return group[index]

        stack = np.stack([one(arm) for arm in ORDER])
        ref = one("reference")
    if (
        stack.shape != (len(ORDER), COUNT, HEIGHT, WIDTH)
        or ref.shape != (HEIGHT, WIDTH)
        or stack.dtype != np.uint8
        or ref.dtype != np.uint8
    ):
        raise ValueError("invalid clip size or dtype")
    return stack, ref, meta


def key(case):
    return "".join(str(int(v)) for v in case[1:])


def pack(folder, name, files, refs, trials=None):
    sheet, index = KEYS[name]
    item = {"sheet": sheet, "patch": list(PATCHES[sheet])[index], "clips": {}}
    for side, area, history in itertools.product((3, 4), (False, True), (False, True)):
        case = (sheet, side, area, history)
        stack, ref, meta = read(folder, case, index, refs[case])
        if not files:
            files.update(meta["files"])
        if files != meta["files"]:
            raise ValueError("changed binary")
        code = compress(ref)
        if item.setdefault("ref", code) != code:
            raise ValueError("changed reference")
        phase = [meta["results"][k]["phase"] for k in ORDER]
        if (
            any(len(s) != (25 if history else 0) or set(s) - set("0123") for s in phase)
            or len(set(phase[:-1])) != 1
        ):
            raise ValueError("inconsistent phase decisions")
        if trials is not None:
            stack = np.concatenate([stack, trials.read(case, meta, index)])
        item["clips"][key(case)] = {"p": [phase[0], phase[-1]], "d": encode(stack, ref)}
    return item


# The compact page has every method, input type and frame of the selected regions.
COMPACT = ("Weave", "Hair", "Timber", "Soft light", "Haze")
COMPACT_SHEETS = sorted({KEYS[name][0] for name in COMPACT})
EVIDENCE = Path(__file__).resolve().parents[1] / "measurements/evidence/temporal"


def indexed(folder):
    data = json.loads((folder / "natural-controls-27.json").read_bytes())
    entries = controls.audit(data, folder)
    return {tuple(r["case"]): r for r in entries}, {
        tuple(r["case"]): r for r in data["rows"]
    }


def verify(meta, expected):
    if set(meta["files"]) != set(BINARIES) or len(set(meta["files"].values())) != len(
        BINARIES
    ):
        raise ValueError("missing or reused replay binary")
    _hashes(*meta["files"].values())
    verify_repeat(meta["case"], meta["results"], meta.get("checks", {}))
    if any(meta[key] != expected[key] for key in ("source", "truth", "case", "inputs")):
        raise ValueError("source or camera mismatch")
    if meta["patches"] != list(PATCHES[meta["case"][0]]):
        raise ValueError("mismatched crop order")
    for role in ORDER:
        _hashes(meta["results"][role]["picture"])
        actual = meta["results"][role]["phase"]
        if actual != expected["results"]["full" if role == "full" else "gpu"]["phase"]:
            raise ValueError("different camera tracking")


def generate(a):
    bank = pan.load_validation(a.bank)
    binaries = {key: getattr(a, key) for key in BINARIES}
    files = {k: pan.digest(v) for k, v in binaries.items()}
    plans = {
        side: controls.specialist_ref.plan(a.plans / tag)
        for side, tag in [(3, "zerosr15"), (4, "zerosr20")]
    }
    a.out.mkdir(parents=True, exist_ok=True)
    refs, controls_by_case = indexed(a.evidence)
    for side, plan in plans.items():
        if plan[0] != tuple(2 * n // side for n in pan.OUTPUT):
            raise ValueError("wrong integer plan size")
    for number in a.sheets or (COMPACT_SHEETS if a.compact else PATCHES):
        sheet = pan.source(bank, number)
        for case in scores.schedule():
            if case[0] != number:
                continue
            dst = (a.out / controls.name(case)).with_suffix(".npz")
            if dst.exists():
                if read(a.out, case, 0, refs[case])[2]["files"] != files:
                    raise ValueError("mixed binaries")
                continue
            record = capture(
                sheet,
                case,
                files,
                binaries,
                plans[case[1]],
                refs[case],
                controls_by_case[case],
            )
            with dst.open("xb") as f:
                np.savez_compressed(f, **record)
            print(dst.name, flush=True)


def build(folder, refs, *, compact=False, gallery=False, trials=None):
    picks = COMPACT if compact else tuple(KEYS)
    files = {}
    data = {k: pack(folder, k, files, refs, trials) for k in picks}
    html = Path(__file__).with_name("pan_view.html.in").read_text(encoding="utf-8")
    body = json.dumps(data, separators=(",", ":"), allow_nan=False)
    if "<" in body or html.count("@@CLIPS@@") != 1 or html.count("@@NAV@@") != 1:
        raise ValueError("invalid viewer template")
    nav = (
        (
            '<nav aria-label="Gallery"><a href="original.html">Original games</a>'
            ' <a href="panel.html">Lab 13 specialists</a>'
            ' <a href="focus.html">Canopy and sky</a>'
            ' <a href="ratios.html">Scale sweep</a>'
            ' <a href="clips.html">Game crops</a></nav>'
        )
        if gallery
        else ""
    )
    if html.count("@@TRIALS@@") != 1:
        raise ValueError("missing viewer route flag")
    html = html.replace("@@TRIALS@@", "true" if trials is not None else "false")
    return html.replace("@@NAV@@", nav).replace("@@CLIPS@@", body)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "out", type=Path, help="private directory for intermediate strips"
    )
    parser.add_argument(
        "--compact", action="store_true", help="five textures in two sheets"
    )
    parser.add_argument("--evidence", type=Path, default=EVIDENCE)
    group = parser.add_subparsers(dest="command", required=True)
    render = group.add_parser("render")
    for key in ("bank", "full", "current", "worker", "control", "plans"):
        render.add_argument(key, type=Path)
    for key in CHECKS.values():
        render.add_argument(
            "--" + key.replace("_", "-"),
            type=Path,
            required=True,
            help="independent Grid15 build for full-frame verification",
        )
    render.add_argument("--sheets", type=int, nargs="+", choices=tuple(PATCHES))
    make = group.add_parser("pack")
    make.add_argument("page", type=Path)
    make.add_argument(
        "--gallery", action="store_true", help="link to the sibling replay pages"
    )
    a = parser.parse_args()
    if a.command == "render":
        generate(a)
    else:
        refs, _ = indexed(a.evidence)
        page = build(a.out, refs, compact=a.compact, gallery=a.gallery)
        with a.page.open("x", encoding="utf-8") as f:
            f.write(page)
        print(a.page.name, a.page.stat().st_size)


if __name__ == "__main__":
    main()
