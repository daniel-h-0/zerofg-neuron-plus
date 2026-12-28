"""Audit the specialist game windows and compare the networks in one filter.

Use the display replays, retaining the earlier measurements separately.
The automatic phase order is measured on each build. Supplying the
correct order to Lab 13 is a separate test.
"""

import argparse
import hashlib
import itertools
import json
import math
import statistics
from pathlib import Path

from recording_pairs import _hashes
from tracking_pairs import panel_map, parent

SIZES = ("640x360", "852x480")
MODES = ("raw", "rgss")
ARMS = {"gpu": "gpu", "npu": "npu_reference"}
FILTER = {"gpu": "same_gpu", "npu": "same_npu"}
ROLES = {
    "raw-single_gpu": ("single", "gpu"),
    "raw-single_npu_reference": ("single", "npu_reference"),
    "rgss-auto_full": ("auto", "full"),
    "rgss-r6_gpu": ("r6", "gpu"),
    "rgss-r6_npu_reference": ("r6", "npu_reference"),
    "rgss-r7_gpu": ("r7", "gpu"),
    "rgss-r7_npu_reference": ("r7", "npu_reference"),
    **{
        f"{mode}-matched_{k}": ("matched", v)
        for mode in MODES
        for k, v in FILTER.items()
    },
}
FIRST = 14


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def sequence(hashes):
    """Order matters. Frame 13 contributes to the score but is never displayed."""
    value = hashlib.sha256()
    for item in hashes:
        _hashes(item)
        value.update(bytes.fromhex(item))
    return value.hexdigest()


def check_files(root, path, count, expected):
    direct = root / path
    paths = [direct / f"{i}.webp" for i in range(FIRST, FIRST + count)]
    if any(p.is_symlink() for p in paths) or sequence(map(digest, paths)) != expected:
        raise ValueError(f"wrong display pictures at {path}")


def check_scores(scores, video):
    if (
        len(scores) != 4
        or len(video) != 3
        or not all(map(math.isfinite, [*scores, *video]))
    ):
        raise ValueError("invalid image, motion, detail or video score")
    if min(scores) <= 0:
        raise ValueError("zero or negative error or contrast")


def original(values):
    return [values[6], [values[i] for i in (0, 1, 2, 5)], values[7:10]]


def check_trial(trial, role, case, current, before, truth, chains):
    mode = role.split("-", 1)[0]
    path, arm = ROLES[role]
    route = case[mode]
    key = case["clip"] + "-" + case["size"]
    labels = route["locked"]
    binary = chains[path]
    target = route["scores"][arm]
    base, errors, video = original(target)
    phase = ""
    if path == "r6":
        base, phase, errors = before["automatic"][key][arm]
    elif path in ("auto", "r7"):
        base, phase, errors = current["automatic"][key][arm]
    elif path == "matched" and mode == "rgss":
        phase = current["automatic"][key][ARMS[arm[5:]]][1]
    expected = {
        "chain": binary,
        "phase": phase,
        "labels": route["labels"],
        "input": route["input"],
        "truth": truth,
        "reply": route["replies"].get(arm),
    }
    if len(phase) != labels or any(trial[k] != v for k, v in expected.items()):
        raise ValueError(f"different chain, phase, response or input for {key}/{role}")
    if arm == "same_npu" and expected["reply"] != route["replies"]["npu13"]:
        raise ValueError("different specialist corrections")
    output = trial["output"]
    _hashes(output)
    check_scores(trial["error"], trial["video"])
    if output == target[6] and (
        trial["video"] != video
        or not all(
            math.isclose(x, y, abs_tol=1e-8, rel_tol=0)
            for x, y in zip(trial["error"], original(target)[1], strict=True)
        )
    ):
        raise ValueError("different score on identical images")
    if path == "matched":
        return
    # Keep new hashes and scores for the independently repeated displays.
    # Restrict rounding tolerance to the two affected GPU paths.
    repeat = output != base
    if repeat and not (
        (path == "auto" and case["size"] == SIZES[1])
        or (path == "single" and arm == "gpu")
    ):
        raise ValueError("unrelated display replay")
    if not all(
        math.isclose(a, b, rel_tol=1e-6 if repeat else 0, abs_tol=1e-8)
        for a, b in zip(trial["error"], errors, strict=True)
    ):
        raise ValueError("displayed replay changed score")
    return base if repeat else None


def paths(case, archived, trials):
    """Permit reuse only for byte-identical tails of the same game window."""
    clip, size = case["clip"], case["size"]
    result = {"truth": f"{'games' if size == SIZES[0] else 'inset'}/{clip}/truth"}
    root = f"panel/{clip}/{size}/"
    outputs = {}
    for mode in MODES:
        for arm, values in archived[mode]["scores"].items():
            role = f"{mode}-{arm}"
            outputs[role] = values[6]
            result[role] = root + role
    for role in ROLES:
        trial = trials[role]
        reuse = trial.get("reuse")
        outputs[role] = trial["output"]
        if reuse is not None:
            if reuse not in result or outputs[role] != outputs.get(reuse):
                raise ValueError("different output shares pictures")
            result[role] = result[reuse]
        else:
            result[role] = root + role
    return result


def audit(data, folder, frames=None):
    current = parent(folder, "tracking-27.json", data["tracking"])
    before = parent(folder, "extinction-27.json", current["parent"])
    sparse = parent(folder, "sparse-26.json", current["sparse"])
    panel = parent(folder, "panel-placement-26.json", sparse["padded"])
    history = parent(folder, "panel-26.json", panel["parent"])
    evidence = {
        s: parent(folder, f"{k}-26.json", panel[k])["clips"]
        for s, k in zip(SIZES, ("recordings", "specialist"), strict=True)
    }
    rows, archived = panel_map(panel), panel_map(history)
    if data["panels"].keys() != rows.keys() or rows.keys() != archived.keys():
        raise ValueError("incomplete window set")
    if set(data["nulls"]) != {
        f"{s}-{m}" for s in ("960x540", "1280x720", "1365x767") for m in MODES
    }:
        raise ValueError("missing zero-strength comparison")
    _hashes(data["control"], *data["nulls"].values())
    chains = {
        "single": current["files"]["chain"],
        "r7": current["files"]["chain"],
        "auto": panel["binaries"]["release"],
        "r6": before["files"]["chain"],
        "matched": data["control"],
    }
    if len(set(chains.values())) != 4:
        raise ValueError("missing comparison executable")
    repeats = {}
    locations = {}
    for key, case in rows.items():
        trials = data["panels"][key]
        if trials.keys() != ROLES.keys():
            raise ValueError("incomplete trial")
        count = case["rgss"]["corrected"] - FIRST
        truth = evidence[case["size"]][case["clip"]]["truth"]
        for mode in MODES:
            old, src = archived[key][mode], case[mode]
            for item in ("input", "labels", "padded", "corrected", "locked"):
                if old[item] != src[item]:
                    raise ValueError("different source for original comparison")
            for arm in ("full", "npu13"):
                if old["scores"][arm] != src["scores"][arm]:
                    raise ValueError("different specialist baseline")
        for role, trial in trials.items():
            changed = check_trial(trial, role, case, current, before, truth, chains)
            if changed:
                repeats[key + "/" + role] = changed
        locations[key] = paths(case, archived[key], trials)
        for path in set(locations[key].values()):
            expected = data["frames"][path]
            _hashes(expected)
            if frames:
                check_files(frames, path, count, expected)
    if set(data["frames"]) != set(
        itertools.chain.from_iterable(r.values() for r in locations.values())
    ):
        raise ValueError("unknown display assets")
    return archived, locations, repeats


def difference(trial, other):
    """Image and registered motion RMS in %, aligned contrast in pp, NEG points."""
    a = trial["error"]
    b = other["error"]
    return (
        100 * (a[0] / b[0] - 1),
        100 * (a[2] / b[2] - 1),
        100 * (a[3] - b[3]),
        trial["video"][1] - other["video"][1],
    )


def comparisons(data, archived, size, mode, arm, source):
    route = ARMS[arm]
    name = "rgss-r7_" if mode == "rgss" else "raw-single_"
    for key, row in data["panels"].items():
        if archived[key]["size"] != size:
            continue
        if source == "network":
            baseline = row[f"{mode}-matched_{arm}"]
        elif source == "Full network":
            baseline = row[f"{mode}-matched_gpu"]
        elif source == "automatic" and mode == "rgss":
            baseline = row["rgss-auto_full"]
        elif source == "add jitter" and mode == "rgss":
            baseline = row["raw-single_" + route]
        elif source in ("automatic", "labelled", "predecessor"):
            role = "npu13" if source == "predecessor" and arm == "npu" else "full"
            _, errors, video = original(archived[key][mode]["scores"][role])
            baseline = {"error": errors, "video": video}
        else:
            raise ValueError("unknown comparison")
        yield difference(row[name + route], baseline)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument(
        "--frames",
        type=Path,
        help="verify every displayed WebP under this frames/ directory",
    )
    args = parser.parse_args()
    data = json.loads(args.path.read_bytes())
    archived, _, repeats = audit(data, args.path.parent, args.frames)
    print("Scored afresh for display:", *repeats)
    print(
        "Mean image, motion, detail, NEG delta, counts with lower image and motion error"
    )
    for size, mode, arm in itertools.product(SIZES, MODES, ARMS):
        choices = ["network", "automatic"]
        if mode == "rgss":
            choices += ["labelled", "add jitter"]
        if arm == "npu":
            choices.extend(("Full network", "predecessor"))
        for source in choices:
            columns = list(
                zip(*comparisons(data, archived, size, mode, arm, source), strict=True)
            )
            print(
                size,
                mode,
                arm,
                source,
                *[round(statistics.mean(v), 3) for v in columns],
                *[sum(x < 0 for x in v) for v in columns[:2]],
            )


if __name__ == "__main__":
    main()
