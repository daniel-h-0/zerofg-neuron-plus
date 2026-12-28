"""Separate sampling position, temporal reconstruction and display sharpening.

Run current_sample.py and the normal chain on the same 96 registered inputs.
This is a full-coverage host test, with no simulation of worker latency.
"""

import argparse
import json
import math
import subprocess
import tempfile
from pathlib import Path

import input_sweep as sweep
import numpy as np
from input_sweep import paired, qualify, video_scores

EVIDENCE = Path(__file__).resolve().parents[1] / "measurements/evidence/temporal"
BANK = EVIDENCE / "sources-26.json"
ROUTES = ("neutral", "gpu", "npu")
STAGES = ("center", "placed", "history", "sharp")
TOOLS = ("render", "scorer", "reference", "chain", "sample")
digest = video_scores.digest


def load(path):
    return json.loads(path.read_bytes())


def controls(stage):
    if stage not in STAGES:
        raise ValueError("unexpected replay stage")
    return (
        "sample" if stage == "placed" else "chain",
        "raw" if stage == "center" else "rgss",
        "sharp=0.20" if stage == "sharp" else "sharp=0",
    )


def sources(bank):
    rows = load(bank)
    paired.cases(rows, True)
    if (
        rows["first"] != 14
        or rows["output"] != "1280x720"
        or len(rows["cases"]) != len(sweep.SIZES) * len(sweep.KINDS)
    ):
        raise ValueError("unexpected size or interval")
    for i, row in enumerate(rows["cases"]):
        c = sweep.case(i // len(sweep.KINDS))
        if (
            row["group"] != sweep.KINDS[i % len(sweep.KINDS)]
            or any(
                row[key] != getattr(c, key)
                for key in ("scene", "fps", "frames", "seed", "size")
            )
            or set(row["tests"]) != {"raw", "rgss"}
        ):
            raise ValueError("unregistered camera order")
    return rows


def replay(folder, c, tools, stage, arm, expected):
    chain, mode, sharp = controls(stage)
    temporal = mode == "rgss"
    output = folder / "output"
    labels = folder / "labels.txt"
    opts = [f"size={c.size}", "out=1280x720", sharp, f"temporal={int(temporal)}"]
    if arm == "gpu":
        opts.append("grid=any")
    else:
        opts.append(("acc_knots=" if temporal else "knots=") + arm)
    result = qualify.run(
        [tools[chain], folder / "in.rgba", labels, output, *opts], folder
    )
    locks = qualify.check_replay(c.frames, temporal, output, 1280 * 720, result.stdout)
    qualify.check_order(labels.read_text(), result.stdout, temporal)
    if locks != expected["locked"] or (
        temporal
        and any(
            len(line.split()) != 8 or qualify.rotation(line.split())
            for line in result.stdout.splitlines()[7:]
        )
    ):
        raise ValueError("unexpected camera phase")
    if (
        f"Grid dispatches or matched responses: {c.frames}"
        not in result.stderr.splitlines()
    ):
        raise ValueError("incomplete correction coverage")
    if (
        arm != "gpu"
        and f"Replayed {c.frames} aligned knot frames." not in result.stderr
    ):
        raise ValueError("incorrect response stream")
    raw = json.loads(
        qualify.run(
            [tools["scorer"], folder, output, "size=1280x720", "first=14"], folder
        ).stdout
    )["all"]
    if raw["share"] != (c.frames - 14) * 1280 * 720:
        raise ValueError("incomplete score interval")
    return [raw[k] for k in paired.HOST_FIELDS[:-1]] + [digest(output)]


def camera(c, rows, tools):
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        result = {k: {r: {} for r in ROUTES} for k in sweep.KINDS}
        size = c.w * c.h * 4
        with (folder / "neutral").open("wb") as f:
            zero = bytes([128]) * size
            for _ in range(c.frames):
                f.write(zero)
        for kind, mode, src, labels in sweep.sources(folder, c, tools["render"]):
            row = rows[sweep.KINDS.index(kind)]
            expected = row["tests"][mode]
            if (
                digest(src) != expected["source"]
                or digest(labels) != expected["labels"]
                or any(
                    digest(folder / name) != key
                    for name, key in row["reference"].items()
                )
            ):
                raise ValueError(
                    "source, order or reference differs from the camera bank"
                )
            gray = folder / "luma"
            with gray.open("wb") as f:
                for image in np.memmap(src, "u1", "r").reshape(c.frames, c.h, c.w, 4):
                    qualify.luma(image).tofile(f)
            with gray.open("rb") as raw, (folder / "npu").open("wb") as answers:
                subprocess.run(
                    [tools["reference"], str(c.w), str(c.h), "1280", "720", "0"],
                    stdin=raw,
                    stdout=answers,
                    check=True,
                )
            if digest(folder / "npu") != expected["knots"]:
                raise ValueError("integer replies differ from the registered camera")
            for stage in STAGES:
                if controls(stage)[1] != mode:
                    continue
                for arm in ROUTES:
                    result[kind][arm][stage] = replay(
                        folder, c, tools, stage, arm, expected
                    )
        return [result[k] for k in sweep.KINDS]


def audit(data, bank=BANK, *, subset=False):
    master = sources(bank)
    if data["bank"] != digest(bank) or data["fields"] != paired.HOST_FIELDS:
        raise ValueError("wrong bank or measurement columns")
    tools = data["tools"]
    paired.hashes(tools.values())
    if (
        set(tools) != set(TOOLS)
        or tools["chain"] == tools["sample"]
        or any(
            tools[k] != master["binaries"][k] for k in ("reference", "render", "scorer")
        )
    ):
        raise ValueError("unexpected control or input binaries")
    indices = data["cameras"]
    if (
        not indices
        or indices != sorted(set(indices))
        or any(type(i) != int or i not in range(len(sweep.SIZES)) for i in indices)
    ):
        raise ValueError("unexpected camera indices")
    if not subset and indices != list(range(len(sweep.SIZES))):
        raise ValueError("incomplete camera set")
    cases = data["cases"]
    expected = [(i, k) for i in indices for k in sweep.KINDS]
    if len(cases) != len(expected):
        raise ValueError("missing camera or sampling mode")
    scores = []
    for row, (i, k) in zip(cases, expected, strict=True):
        if row["camera"] != i or row["group"] != k or set(row["routes"]) != set(ROUTES):
            raise ValueError("unordered or incomplete routes")
        entry = []
        for arm in ROUTES:
            sequence = row["routes"][arm]
            if set(sequence) != set(STAGES):
                raise ValueError("incomplete stages")
            values = []
            for stage in STAGES:
                v = sequence[stage]
                if (
                    len(v) != 5
                    or any(
                        type(x) not in (int, float) or not math.isfinite(x)
                        for x in v[:-1]
                    )
                    or min(v[0], v[1], v[3]) <= 0
                ):
                    raise ValueError("invalid RMS or detail")
                paired.hashes([v[-1]])
                values.append(v[:-1])
            entry.append(values)
        scores.append(entry)
    return np.array(scores).reshape(
        len(indices), len(sweep.KINDS), len(ROUTES), len(STAGES), 4
    )


def report(scores):
    print(
        "source model clip count | mean motion error by stage | mean paired change (%) and count lower"
    )
    for j, group in enumerate(sweep.KINDS):
        for i, arm in enumerate(ROUTES):
            x = scores[:, j, i, :, 1]
            q = 100 * (x[:, 1:] / x[:, :-1] - 1.0)
            print(
                group,
                arm,
                len(x),
                "|",
                *x.mean(0).round(4),
                "|",
                *q.mean(0).round(3),
                "|",
                *(q < 0).sum(0),
            )


def comparisons(scores, indices, bank=BANK):
    """Within-clip percent changes in image and motion RMS, in source order."""
    cases = sources(bank)["cases"]
    full = np.array(
        [
            [row["tests"][mode]["results"]["full"][:2] for mode in ("raw", "rgss")]
            for i in indices
            for row in cases[i * len(sweep.KINDS) : (i + 1) * len(sweep.KINDS)]
        ]
    ).reshape(len(indices), len(sweep.KINDS), 2, 2)
    # The centered and sharpened stages match the two profile settings.
    # Use the same camera for the denominator of every individual comparison.
    out = {}
    for arm in ("gpu", "npu"):
        x = scores[:, :, ROUTES.index(arm)]
        a = x[:, :, STAGES.index("center"), :2]
        b = x[:, :, STAGES.index("sharp"), :2]
        out[arm, "single/full"] = 100 * (a / full[:, :, 0] - 1.0)
        out[arm, "jitter/full"] = 100 * (b / full[:, :, 1] - 1.0)
        out[arm, "jitter/single"] = 100 * (b / a - 1.0)
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("results", type=Path)
    p.add_argument("--index", type=int, choices=range(len(sweep.SIZES)))
    p.add_argument("--run", type=Path, nargs=len(TOOLS), metavar=TOOLS)
    a = p.parse_args()
    if not a.run:
        data = load(a.results)
        if a.index is not None and data["cameras"] != [a.index]:
            p.error("expected a single camera report")
    else:
        if a.results.exists():
            p.error("use a new output file")
        tools = {k: v.resolve() for k, v in zip(TOOLS, a.run, strict=True)}
        cameras = list(range(len(sweep.SIZES))) if a.index is None else [a.index]
        master = sources(BANK)
        data = {
            "bank": digest(BANK),
            "fields": master["fields"],
            "tools": {k: digest(v) for k, v in tools.items()},
            "cameras": cameras,
            "cases": [],
        }
        for i in cameras:
            n = len(sweep.KINDS)
            results = camera(sweep.case(i), master["cases"][i * n : (i + 1) * n], tools)
            data["cases"].extend(
                {"camera": i, "group": k, "routes": v}
                for k, v in zip(sweep.KINDS, results, strict=True)
            )
            print("scored", i, flush=True)
    scores = audit(data, subset=a.index is not None)
    if a.run:
        with a.results.open("x") as f:
            json.dump(data, f, separators=(",", ":"), allow_nan=False)
            f.write("\n")
    report(scores)
    print(
        "source model comparison | mean paired image and motion change (%) | count lower"
    )
    for (arm, name), delta in comparisons(scores, data["cameras"]).items():
        for j, group in enumerate((*sweep.KINDS, "all")):
            x = delta[:, j] if group != "all" else delta.reshape(-1, 2)
            print(group, arm, name, "|", *x.mean(0).round(3), "|", *(x < 0).sum(0))


if __name__ == "__main__":
    main()
