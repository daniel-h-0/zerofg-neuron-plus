"""Check if matching more of the next camera sample predicts a better 1080p picture.

Read the same-input strength trials alongside the frozen worlds. Every
trial is bound to the camera archive used by camera_pairs.py. The strength
here scales the model's correction, independent of display sharpening.
"""

import argparse
import hashlib
import json
import math
import statistics

import camera_pairs as camera
from recording_pairs import _hashes

SCENES = {58271 + 37 * i: ("mix", "town", "forest", "scrub")[i % 4] for i in range(8)}
INPUTS = ("raw", "aa", "soft")
MOVING = ("direct", "coverage", "soft", "native")
TRIALS = {
    "flat": 0,
    "gpu-50": 0.5,
    "npu-50": 0.5,
    "gpu-115": 1.15,
    "npu-115": 1.15,
    "hl3": 1,
    "he6": 1,
    "mh1": 1,
    "md1": 1,
    "hn2": 1,
}
GAINS = ("gpu-0", "gpu-50", "gpu-75", "npu-50", "npu-75")
CAMERA = ["next", "cycle", "change", "contrast", "bilinear", "output"]
TRUTH = ["next", "bilinear", "image", "masked", "plain", "plain_masked", "output"]


def validate_strength(original, trials):
    if trials["columns"] != CAMERA or set(trials["profiles"]) != TRIALS.keys():
        raise ValueError("wrong strength comparison")
    tools = original["tools"]
    for name, run in trials["profiles"].items():
        _hashes(run["executor"])
        if name.startswith("npu") or name == "hn2":
            _hashes(run["worker"])
        elif run["worker"] is not None:
            raise ValueError("unexpected worker")
        if run["strength"] != TRIALS[name]:
            raise ValueError("wrong correction strength")
        if (name == "flat" or name == "hn2" or "-" in name) and run[
            "executor"
        ] != tools["exact-new"]:
            raise ValueError("wrong base model")
        if name.startswith("npu") and run["worker"] != tools["knot"]:
            raise ValueError("wrong integer reference")
    for record, ref in zip(trials["cases"], original["cases"], strict=True):
        if record["source"] != ref["source"] or set(record["values"]) != TRIALS.keys():
            raise ValueError("unpaired camera input or missing control")
        for row in record["values"].values():
            if (
                len(row) != len(CAMERA)
                or not all(math.isfinite(x) for x in row[:-1])
                or min(*row[:3], row[4]) <= 0
            ):
                raise ValueError("invalid camera score")
            _hashes(row[-1])


def validate_truth(test):
    _hashes(test["render"], test["scorer"])
    if test["columns"] != TRUTH:
        raise ValueError("wrong calibration score order")
    expected = {(s, t, k) for s in SCENES for t in camera.SIZES for k in INPUTS}
    profiles = (
        set(camera.PROFILES)
        | {"single-ideal", "jitter-ideal"}
        | {"single-" + a for a in GAINS}
    )
    centres, shifted, sources = {}, {}, set()
    for v in test["cases"]:
        s, t, k = v["seed"], v["size"], v["kind"]
        if (
            (s, t, k) not in expected
            or v["scene"] != SCENES[s]
            or v["input"] in sources
        ):
            raise ValueError("duplicate or unregistered calibration input")
        expected.remove((s, t, k))
        sources.add(v["input"])
        w, h = map(int, t.split("x"))
        if not 16 <= v["tiles"] <= (w // 8) * (h // 8) or set(v["scores"]) != profiles:
            raise ValueError("missing screen or calibration control")
        if set(v["packets"]) != {
            "single_new",
            "single_old",
            "jitter_new",
            "jitter_old",
        }:
            raise ValueError("missing worker replies")
        _hashes(
            v["centre"], v["projected"], v["input"], v["mask"], *v["packets"].values()
        )
        if (
            centres.setdefault(s, v["centre"]) != v["centre"]
            or shifted.setdefault((s, t), v["projected"]) != v["projected"]
        ):
            raise ValueError("changed calibration reference")
        for name, row in v["scores"].items():
            if len(row) != len(TRUTH) or not all(
                math.isfinite(x) and x > 0 for x in row[:2]
            ):
                raise ValueError("invalid prediction score")
            temporal, ideal = name.startswith("jitter-"), name.endswith("-ideal")
            if temporal and row[4:6] != [None, None]:
                raise ValueError("unexpected centred input in temporal run")
            errors = row[2 : 4 if temporal else 6]
            if ideal:
                if any(x != 0 for x in errors) or row[-1] is not None:
                    raise ValueError("reference has nonzero error")
            else:
                if not all(
                    x is not None and math.isfinite(x) and x > 0 for x in errors
                ):
                    raise ValueError("invalid calibration score")
                _hashes(row[-1])
    if (
        expected
        or len(set(centres.values())) != len(centres)
        or len(set(shifted.values())) != len(shifted)
    ):
        raise ValueError("missing world or projection")


def archives(folder=camera.EVIDENCE):
    raw = (folder / "camera-26.json").read_bytes()
    original = json.loads(raw)
    camera.validate(original)
    trials, worlds = (
        json.loads((folder / f"camera-{s}.json").read_bytes())
        for s in ("strength", "truth")
    )
    if (
        trials["source"] != worlds["source"]
        or worlds["source"] != hashlib.sha256(raw).hexdigest()
    ):
        raise ValueError("different camera study")
    validate_strength(original, trials)
    validate_truth(worlds)
    return original, trials, worlds


def paired(rows):
    deltas = [(x / y - 1) * 100 for x, y in rows]
    return statistics.fmean(deltas), sum(v < 0 for v in deltas), len(deltas)


def trajectories(folder=camera.EVIDENCE):
    raw = (folder / "sources-26.json").read_bytes()
    sources = json.loads(raw)
    trials = json.loads((folder / "strength-26.json").read_bytes())
    if (
        trials["source"] != hashlib.sha256(raw).hexdigest()
        or trials["fields"] != sources["fields"]
        or sources["fields"] != ["err", "flick2", "detail", "flick", "output_sha256"]
        or len(sources["cases"]) != 96
    ):
        raise ValueError("different moving cameras or score layout")
    pairs = []
    for i, (ref, case) in enumerate(
        zip(sources["cases"], trials["cases"], strict=True)
    ):
        control = ref["tests"]["raw"]
        if (
            ref["group"] != MOVING[i % len(MOVING)]
            or case["source"] != control["source"]
            or set(case["scores"]) != set(GAINS)
        ):
            raise ValueError("missing strength test or changed source")
        for score in case["scores"].values():
            if (
                len(score) != 5
                or not all(math.isfinite(v) for v in score[:-1])
                or min(score[0], score[1], score[3]) <= 0
            ):
                raise ValueError("invalid motion or reconstruction score")
            _hashes(score[-1])
        pairs.append((ref["group"], case["scores"], control["results"]))
    return pairs


def moving(pairs, group, arm, field):
    base = "gpu" if arm.startswith("gpu-") else "npu_reference"
    return paired(
        (v[arm][field], ref[base][field]) for g, v, ref in pairs if g == group
    )


def predictions(original, trials, game, arm, base):
    return paired(
        (a["values"][arm][0], b["scores"]["single-" + base][0])
        for a, b in zip(trials["cases"], original["cases"], strict=True)
        if original["inputs"][b["clip"]]["game"] == game
    )


def differences(worlds, kind, arm, base, field, reference_field=None):
    i, j = TRUTH.index(field), TRUTH.index(reference_field or field)
    return paired(
        (v["scores"][arm][i], v["scores"][base][j])
        for v in worlds["cases"]
        if v["kind"] == kind
    )


def describe(stats):
    mean, wins, count = stats
    return f"{mean:+.2f} ({wins}/{count})"


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--base",
        choices=("release", "common", "spatial", "strength"),
        default="release",
    )
    a = p.parse_args()
    original, trials, worlds = archives()
    if a.base == "strength":
        print("camera next% (lower/pairs) compared with 100% correction")
        for arm in TRIALS:
            base = "npu" if arm.startswith("npu") or arm == "hn2" else "gpu"
            for game in camera.GAMES:
                print(
                    game,
                    arm,
                    base,
                    describe(predictions(original, trials, game, arm, base)),
                )
        runs = trajectories()
        print(
            "moving single frame compared with 100% correction | image% | motion% (lower/pairs)"
        )
        for group in MOVING:
            for arm in GAINS:
                print(
                    group, arm, *(describe(moving(runs, group, arm, f)) for f in (0, 1))
                )
        pairs = [("single-" + tag, "single-" + tag.split("-")[0]) for tag in GAINS]
    else:
        modes = ["jitter"] if a.base == "spatial" else camera.MODES
        pairs = [
            camera.pair(route, mode, a.base)
            for mode in modes
            for route in camera.ROUTES
        ]
    if a.base == "spatial":
        print("input jitter versus centred spatial | image% | masked% (lower/pairs)")
    else:
        print(
            "input model baseline | next% | image% | masked% | centred% (lower/pairs)"
        )
    for kind in INPUTS:
        for arm, base in pairs:
            if a.base == "spatial":
                values = [
                    differences(worlds, kind, arm, base, k, b)
                    for k, b in (("image", "plain"), ("masked", "plain_masked"))
                ]
            else:
                fields = ["next", "image", "masked"]
                if arm.startswith("single-"):
                    fields.append("plain")
                values = [differences(worlds, kind, arm, base, k) for k in fields]
            print(kind, arm, base, *(describe(v) for v in values))


if __name__ == "__main__":
    main()
