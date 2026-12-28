"""Separate line loss, overshoot and changes on a one-pixel pan.

Use a known straight boundary or stripe. Integrate the ideal step exactly
on each pixel. Both axes may change pitch independently. The source has
either one sample per pixel or a full pixel of coverage. Quantize only
the observations, then compare all three pans at the same world points.
"""

import argparse
import hashlib
import itertools
import json
import math
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import scale_pan as z
import torch

SIZES = (
    (64, 64),
    (48, 48),
    (63, 63),
    (65, 65),
    (83, 83),
    (95, 95),
    (57, 41),
    (41, 57),
    (96, 64),
    (64, 96),
    (32, 32),
    (24, 24),
)
DIRECTIONS = (
    (1, 0),
    (8, 1),
    (2, 1),
    (1, 1),
    (1, 2),
    (1, 8),
    (0, 1),
    (-1, 8),
    (-1, 2),
    (-1, 1),
    (-2, 1),
    (-8, 1),
)
WIDTHS = (0.0, 0.75, 1.75)
HEIGHTS = (8, 128)
OFFSETS = 8
APERTURES = ("direct", "area")
METRICS = ("error2", "move2", "outside2", "detail2", "dot", "target2")
REGION = 3.5


def fraction(distance, dx, dy):
    """Coverage of a half-plane for independent projected box widths.

    An axis-aligned rectangle projected onto the line normal has a
    trapezoidal density. Integrate the nearer tail first to avoid
    cancellation. At zero width use the right-continuous step.
    """
    large = np.maximum(dx, dy)
    small = np.minimum(dx, dy)
    safe = np.where(large > 0, large, 1.0)
    z = np.maximum(0.5 * (large + small) - np.abs(distance), 0.0)
    tail = np.where(
        z < small,
        z * z / (2 * safe * np.where(small > 0, small, 1.0)),
        (z - 0.5 * small) / safe,
    )
    return np.where(distance >= 0, 1.0 - tail, tail)


def coverage(distance, dx, dy, width):
    if not width:
        return fraction(distance, dx, dy)
    return fraction(distance + width * 0.5, dx, dy) - fraction(
        distance - width * 0.5, dx, dy
    )


def cases():
    for w, h in SIZES:
        for kind, width, height in itertools.product(APERTURES, WIDTHS, HEIGHTS):
            yield w, h, kind, width, height


def observations(key):
    """Generate the source exposures on CPU in float64 for repeatability."""
    w, h, kind, width, height = key
    dx, dy = 96 / w, 96 / h
    normals = np.array(DIRECTIONS, dtype=np.float64)
    normals /= np.linalg.norm(normals, axis=1, keepdims=True)
    index, shift, sign = np.indices((len(normals), OFFSETS, 2)).reshape(3, -1)
    a, b = normals[index].T
    radius = np.maximum(abs(a) * dx, abs(b) * dy)
    intercept = ((shift + 0.361) / OFFSETS - 0.5) * radius
    base = 128.0 - height * (0.5 - sign)
    change = height * (1.0 - 2 * sign)
    a, b, offset, start, delta = [
        v[:, None, None] for v in (a, b, intercept, base, change)
    ]

    def view(x, y, s, t):
        d = a * x[None, None, :] + b * y[None, :, None] - offset
        return d, start + delta * coverage(d, abs(a) * s, abs(b) * t, width)

    u = (np.arange(w) + 0.5) * dx - 48
    v = (np.arange(h) + 0.5) * dy - 48
    aperture = float(kind == "area")
    captured = [
        view(u + i, v + j, dx * aperture, dy * aperture)[1].round().astype("u1")
        for i, j in z.SHIFTS
    ]
    low = np.stack(captured, 1)
    axis = np.arange(z.EDGE, 96 - z.EDGE) + 0.5 - 48
    d, truth = view(axis, axis, 1.0, 1.0)
    # Score a constant band about each edge. The center of the stripe
    # is included too. The mask is fixed over all shifts and all models.
    region = np.abs(d) <= REGION + 0.5 * width
    return low, truth, region


def digest(low, truth, region):
    h = hashlib.sha256()
    for x in (low, (truth * 1e6).round().astype("<i4"), region):
        h.update(x.tobytes())
    return h.hexdigest()


def score(out, target, mask, height):
    """Pixel errors in luma levels. Pool energies before taking ratios."""
    error = out - target[:, None]
    move = out[:, 1:] - out[:, :1]
    halo = ((out - 128.0).abs() - 0.5 * height).relu()
    high = z.high(out)
    signal = z.high(target)[:, None]

    def avg(p, area=mask):
        return (p * area[:, None]).sum((1, 2, 3), dtype=torch.float64) / p.shape[1]

    def project(p):
        return avg(p, mask[:, 1:-1, 1:-1])

    return torch.stack(
        (
            avg(error.square()),
            avg(move.square()),
            avg(halo.square()),
            project(high.square()),
            project(high * signal),
            project(signal.square()),
        ),
        1,
    )


def load(args):
    nets, teachers, files = z.load_models(
        SimpleNamespace(gpu=None, npu=None, device=args.device)
    )
    if args.gpu:
        other, _, pins = z.load_models(args)
        for arm in ("gpu", "npu"):
            nets["trial_" + arm] = other[arm]
            files["trial_" + arm] = pins[arm]
    return nets, teachers, files


def measure(key, options, nets, teachers):
    w, h, _, _, height = key
    low, truth, region = observations(key)
    axis = z.chart(w, h, False, options.device)[0][2:]
    active = w == h and w in teachers
    rows = {tag: [] for tag in nets}
    if active:
        rows["full"] = []
    value, aim, mask = [
        torch.from_numpy(t).to(options.device) for t in (low, truth, region)
    ]
    for raw, ref, keep in zip(
        *(t.split(options.batch) for t in (value, aim, mask)), strict=True
    ):
        frame = raw.flatten(0, 1).float() / 255.0
        x, y = [a.repeat(len(raw), 1) for a in axis]
        for tag, total in rows.items():
            image = (
                z.specialist(frame, teachers[w])
                if tag == "full"
                else z.render(frame, x, y, nets[tag])
            )
            total.append(score(image, ref, keep, height))

    raw_sums = {tag: torch.cat(v).cpu().numpy() for tag, v in rows.items()}
    blank = np.ptp(low, axis=(-1, -2)) == 0

    def subset(selected):
        area = region[selected]
        return {
            "patches": int(selected.sum()),
            "pixels": int(area.sum()),
            "inner": int(area[:, 1:-1, 1:-1].sum()),
            "sums": {tag: v[selected].sum(0).tolist() for tag, v in raw_sums.items()},
        }

    parts = {"all": subset(np.ones(len(low), dtype=bool))}
    if blank.any():
        missing = blank.any(axis=1)
        parts["present"] = subset(~missing)
        parts["missing"] = subset(missing)
    return {
        "case": list(key),
        "data": digest(low, truth, region),
        "blank": int(blank.sum()),
        "sets": parts,
    }


def scores(row, key):
    error, motion, outside, high, dot, goal = row["sums"][key]
    size = row["pixels"]
    inner = row["inner"]
    return np.array(
        [
            math.sqrt(error / size),
            math.sqrt(motion / size),
            math.sqrt(outside / size),
            100 * dot / goal,
            math.sqrt(max(0, high - dot * dot / goal) / inner),
            math.sqrt(max(0, high - 2 * dot + goal) / inner),
        ]
    )


def validate(record, reference=None):
    if (
        record.get("metrics") != list(METRICS)
        or record.get("directions") != [list(k) for k in DIRECTIONS]
        or record.get("count") != 2 * len(DIRECTIONS) * OFFSETS
        or record.get("region") != REGION
    ):
        raise ValueError("changed chart")
    files = record["weights"]
    base = {"gpu", "npu", "full64", "full48"}
    if set(files) not in (base, base | {"trial_gpu", "trial_npu"}):
        raise ValueError("unexpected weights")

    def sha(x):
        return (
            isinstance(x, str) and len(x) == 64 and not set(x) - set("0123456789abcdef")
        )

    if not all(sha(x) for x in files.values()):
        raise ValueError("invalid checksum")
    if reference:
        validate(reference)
        if any(reference["weights"][k] != files[k] for k in base):
            raise ValueError("different control weights")
    for i, (row, key) in enumerate(zip(record["rows"], cases(), strict=True)):
        w, h, _kind, width, _ = key
        controls = {"zero", "gpu", "npu"}
        if w == h and w in (64, 48):
            controls.add("full")
        if row["case"] != list(key) or not sha(row["data"]):
            raise ValueError("changed case order or inputs")
        if not 0 <= row["blank"] <= record["count"] * len(z.SHIFTS) or (
            not width and row["blank"]
        ):
            raise ValueError("invalid empty observations")
        sets = row["sets"]
        if set(sets) != ({"all", "present", "missing"} if row["blank"] else {"all"}):
            raise ValueError("wrong visibility split")
        if sets["all"]["patches"] != record["count"]:
            raise ValueError("wrong observation count")
        if reference:
            old = reference["rows"][i]
            if row["data"] != old["data"] or row["blank"] != old["blank"]:
                raise ValueError("different images")
        for part, sub in sets.items():
            if (
                not 0
                < sub["inner"]
                <= sub["pixels"]
                <= sub["patches"] * (96 - 2 * z.EDGE) ** 2
            ):
                raise ValueError("invalid mask")
            sums = sub["sums"]
            if set(sums) != controls | (set(files) - base):
                raise ValueError("unexpected outputs")
            for v in sums.values():
                if (
                    len(v) != len(METRICS)
                    or not np.isfinite(v).all()
                    or min(v[:4]) < 0
                    or v[5] <= 0
                    or v[5] != sums["zero"][5]
                    or v[4] ** 2 > v[3] * v[5] * (1 + 1e-6)
                ):
                    raise ValueError("invalid energy or target")
            if reference:
                check = old["sets"][part]
                if any(check[k] != sub[k] for k in ("inner", "pixels", "patches")):
                    raise ValueError("different subset")
                for tag in controls:
                    if not np.allclose(
                        scores(sub, tag), scores(check, tag), atol=0.004, rtol=0.0003
                    ):
                        raise ValueError(f"changed {tag} for {key} {part}")
        if row["blank"]:
            whole, good, miss = (sets[k] for k in ("all", "present", "missing"))
            if not miss["patches"] <= row["blank"] <= len(z.SHIFTS) * miss[
                "patches"
            ] or any(
                whole[k] != good[k] + miss[k] for k in ("patches", "inner", "pixels")
            ):
                raise ValueError("visibility counts do not sum")
            for k, v in whole["sums"].items():
                if not np.allclose(
                    v, np.add(good["sums"][k], miss["sums"][k]), atol=1e-8, rtol=1e-10
                ):
                    raise ValueError("visibility energies do not sum")


def show(result):
    print(
        "w h shutter line step blank subset patches model error move outside aligned% unaligned fine"
    )
    for row in result["rows"]:
        for subset, v in row["sets"].items():
            for tag in v["sums"]:
                print(
                    *row["case"],
                    row["blank"],
                    subset,
                    v["patches"],
                    tag,
                    *scores(v, tag).round(4),
                )


@torch.inference_mode()
def run(args):
    if args.device == "cuda":
        torch.cuda.set_per_process_memory_fraction(0.2)
        torch.backends.cuda.matmul.allow_tf32 = False
        torch.backends.cudnn.allow_tf32 = False
    nets, teachers, files = load(args)
    rows = []
    for case in cases():
        rows.append(measure(case, args, nets, teachers))
        if len(rows) % 12 == 0:
            print("complete", case[:2], flush=True)
    return {
        "weights": files,
        "rows": rows,
        "metrics": list(METRICS),
        "region": REGION,
        "count": 2 * OFFSETS * len(DIRECTIONS),
        "directions": [list(k) for k in DIRECTIONS],
    }


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("file", type=Path)
    p.add_argument("--show", action="store_true")
    p.add_argument("--gpu", type=Path)
    p.add_argument("--npu", type=Path)
    p.add_argument("--reference", type=Path)
    p.add_argument("--device", choices=["cuda", "cpu"], default="cpu")
    p.add_argument("--batch", type=int, default=16)
    args = p.parse_args()
    if bool(args.gpu) != bool(args.npu) or args.batch < 1 or args.show and args.gpu:
        p.error("use a pair of headers for generation and a positive batch size")
    if args.file.exists() and not args.show:
        p.error("choose a fresh path or read the saved file with --show")
    ref = json.loads(args.reference.read_bytes()) if args.reference else None
    torch.set_num_threads(1)
    data = json.loads(args.file.read_bytes()) if args.show else run(args)
    validate(data, ref)
    if args.show:
        show(data)
    else:
        with args.file.open("x") as f:
            json.dump(data, f, allow_nan=False, sort_keys=True, separators=(",", ":"))
            f.write("\n")
