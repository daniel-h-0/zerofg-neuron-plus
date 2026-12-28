"""Separate input grain and weak-line response with the same natural background.

The five probes alter only the observed source bytes, never the camera.
Lab 13 Full supplies its packed correction to R8 at the two trained sizes.
No history or sharpening. The references are for the difference caused by
the probe, not an estimate of the clean scene.

Sintel © copyright Blender Foundation | www.sintel.org | CC BY 3.0.
"""

import argparse
import hashlib
import json
import math
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import scale_pan as pan
import torch
from torch.nn import functional as F

SHAPES = (
    (64, 64),
    (48, 48),
    (65, 64),
    (47, 48),
    (94, 94),
    (96, 64),
    (64, 96),
    (32, 32),
    (24, 24),
)
PROBES = ("grain", "checker", "stripes", "broad", "fine")
REGIONS = ("all", "quiet", "busy")
VALUES = ("output2", "high2", "target2", "cross", "error2")
MARGIN = 2
SOURCE_CODES = 2
FREQUENCIES = (0.23, 0.41)
SEED = 283193


def probes(index, w, h):
    """Use the same random choices for a crop regardless of batching or stride."""
    if min(w, h) < 24 or max(w, h) > 96:
        raise ValueError("only the continuous SR range")
    g = np.random.default_rng([SEED, index])
    phi = g.random()
    angle = g.random() * np.pi
    x, y = np.meshgrid(np.arange(w), np.arange(h))
    side = 1 - 2 * (index % 2)
    grain = SOURCE_CODES * (2 * g.integers(2, size=(h, w)) - 1)
    check = SOURCE_CODES * side * (1 - 2 * ((x + y) % 2))
    lines = SOURCE_CODES * side * (1 - 2 * ((x if g.integers(2) else y) % 2))
    views = [grain, check, lines]
    targets = []
    axis = np.arange(pan.EDGE, 96 - pan.EDGE, dtype=np.float64) + 0.5
    u, v = np.meshgrid(axis * (w / 96), axis * (h / 96))
    for freq in FREQUENCIES:
        a, b = freq * np.cos(angle), freq * np.sin(angle)

        # Sample at the input centre, compare with the analytical integral
        # over each output pixel. Rounding is part of the input only.
        def pattern(x, y, a=a, b=b):
            return (
                SOURCE_CODES * math.sqrt(2) * np.cos(2 * np.pi * (a * x + b * y + phi))
            )

        views.append(pattern(x + 0.5, y + 0.5).round())
        targets.append(pattern(u, v) * np.sinc(a * (w / 96)) * np.sinc(b * (h / 96)))
    return np.stack(views).astype("i1"), np.stack(targets).astype("f4")


def prepare(patches, chart, ids):
    """Pair each probe with a clean observation and a common target mask."""
    if len(patches) != len(ids):
        raise ValueError("need one crop index for each source")
    clean, px, py = pan.samples(patches, chart)
    clean = clean[::3]
    _, h, w = clean.shape
    # Leave three codes either side before adding the known modulation.
    low = (clean * 249).round() + 3
    ds, refs = zip(*(probes(k, w, h) for k in ids))
    dx = torch.from_numpy(np.stack(ds)).to(low.device)
    target = torch.from_numpy(np.stack(refs)).to(low.device)
    src = torch.cat((low[:, None], low[:, None] + dx), 1)
    count = len(PROBES) + 1
    x, y = [c[::3].repeat_interleave(count, 0) for c in (px, py)]
    return src.flatten(0, 1) / 255, x, y, target


def regions(patches):
    truth = F.avg_pool2d(patches[:, None].float(), 2).round()
    ref = truth[:, :, pan.EDGE : -pan.EDGE, pan.EDGE : -pan.EDGE]
    span = F.max_pool2d(ref, 5, 1) + F.max_pool2d(-ref, 5, 1)
    return torch.cat((torch.ones_like(span), span <= 8, span >= 32), 1)


def full_display(low, full):
    """Like scale_pan.specialist with all origins at (0, 0)."""
    q = low.shape[-1] / 96
    axis = ((torch.arange(96, device=low.device) + 0.5) * q - 0.5).expand(len(low), -1)
    taps = pan.knots._samples(low[:, None], axis, axis, None)[:, 0]
    change = pan.matched_luma.split_full(full, low)[1]
    step = 0.46 / 127
    z = (change / step).round().clamp(-128, 127) * step
    out = pan.v.resolve(low, axis, taps, z)
    return out[:, pan.EDGE : -pan.EDGE, pan.EDGE : -pan.EDGE] * 255


def totals(result, target, mask):
    """Sum energies over the same 42-square window, then pool across crops."""
    out = result.reshape(len(target), len(PROBES) + 1, *target.shape[-2:])
    delta = out[:, 1:] - out[:, :1]
    u = delta[:, :, MARGIN:-MARGIN, MARGIN:-MARGIN]
    fine = pan.high(delta)[:, :, 1:-1, 1:-1]
    v = F.pad(target[:, :, MARGIN:-MARGIN, MARGIN:-MARGIN], (0, 0, 0, 0, 3, 0))
    terms = torch.stack(
        [u.square(), fine.square(), v.square(), u * v, (u - v).square()], 2
    )
    return torch.einsum("nryx,npcyx->rpc", mask.double(), terms.double())


def values(row):
    y, high, target, dot, error = row
    return [
        math.sqrt(y),
        math.sqrt(high),
        100 * dot / target if target else None,
        math.sqrt(error),
    ]


def networks(a):
    nets, teachers, files = pan.load_models(
        SimpleNamespace(device=a.device, gpu=None, npu=None)
    )
    for k in ("gpu", "npu"):
        file = getattr(a, k)
        if file:
            net = pan.distill.load(
                (pan.htp if k == "npu" else pan.export).read(file), a.device
            )
            if net.shape != nets[k].shape:
                raise ValueError("unexpected trial architecture")
            nets["trial_" + k] = net
            files["trial_" + k] = pan.v.digest(file)
    if bool(a.gpu) != bool(a.npu):
        raise ValueError("provide both trial networks")
    return nets, teachers, files


def score(raw, mask, models, teachers, ids, shape, area, batch):
    w, h = shape
    chart = pan.chart(w, h, area, raw.device)
    routes = dict(models)
    if w == h and w in teachers:
        routes["full"] = teachers[w]
    parts = {k: [] for k in routes}
    inputs = hashlib.sha256()
    for start in range(0, len(ids), batch):
        piece = slice(start, start + batch)
        low, x, y, target = prepare(raw[piece], chart, ids[piece])
        inputs.update((low * 255).round().byte().cpu().numpy().tobytes())
        for name, net in routes.items():
            if name == "full":
                out = full_display(low, net)
            else:
                out = pan.render(low, x, y, net)
            parts[name].append(totals(out, target, mask[piece]))
    counts = mask.sum((0, 2, 3), dtype=torch.float64)
    if (counts == 0).any():
        raise ValueError("empty quiet or detail region, include more crops")
    packed = {}
    for key, terms in parts.items():
        item = torch.stack(terms).sum(0) / counts[:, None, None]
        if not torch.isfinite(item).all():
            raise ValueError("nonfinite response")
        packed[key] = item.tolist()
    return {"size": shape, "source": inputs.hexdigest(), "energy": packed}


def check(data):
    """Reject partial ledgers or a change of route, sample, mask or target."""
    _, length, _, sha = pan.v.sintel.SPLITS["val"]
    count, stride = data["count"], data["stride"]
    if stride < 1 or count != len(range(0, length, stride)):
        raise ValueError("inconsistent sample count")
    if (data["validation"], data["seed"]) != (sha, SEED):
        raise ValueError("wrong bank or probe seed")
    for k, fields in (("regions", REGIONS), ("probes", PROBES), ("fields", VALUES)):
        if tuple(data[k]) != fields:
            raise ValueError("unexpected " + k)
    pixels, quiet, busy = data["pixels"]
    side = 96 - 2 * (pan.EDGE + MARGIN)
    if pixels != side * side * count or min(quiet, busy) <= 0 or quiet + busy > pixels:
        raise ValueError("inconsistent region sizes")
    files = set(data["weights"])
    control = {"gpu", "npu", "full64", "full48"}
    if files not in (control, control | {"trial_gpu", "trial_npu"}):
        raise ValueError("expected both continuous routes")
    if set(data["shutters"]) != {"center", "area"}:
        raise ValueError("missing exposure")
    target = {}
    for entries in data["shutters"].values():
        if tuple(tuple(row["size"]) for row in entries) != SHAPES:
            raise ValueError("missing or reordered size")
        for row in entries:
            size = tuple(row["size"])
            expected = {"zero"} | (files - {"full64", "full48"})
            if size in ((64, 64), (48, 48)):
                expected.add("full")
            if set(row["energy"]) != expected:
                raise ValueError("missing or unexpected model")
            for terms in row["energy"].values():
                v = np.asarray(terms)
                if (
                    v.shape != (len(REGIONS), len(PROBES), len(VALUES))
                    or not np.isfinite(v).all()
                ):
                    raise ValueError("bad energy table")
                y, high, signal, cross, error = np.moveaxis(v, -1, 0)
                if any((q < 0).any() for q in (y, high, signal, error)):
                    raise ValueError("negative energy")
                if signal[:, :3].any() or not (signal[:, 3:] > 0).all():
                    raise ValueError("missing or unexpected reference tone")
                if not np.allclose(
                    target.setdefault(size, signal), signal, rtol=1e-10, atol=1e-12
                ):
                    raise ValueError("tone changed across exposures or models")
                if ((cross**2 - y * signal) > 1e-5).any() or not np.allclose(
                    error, y - 2.0 * cross + signal, atol=2e-6, rtol=2e-6
                ):
                    raise ValueError("inconsistent cross-products")


def compare(data, reference):
    """Return the largest change in response statistics on shared models."""
    for ledger in (reference, data):
        check(ledger)
    for key in ("stride", "pixels"):
        if not np.array_equal(data[key], reference[key]):
            raise ValueError("different masks or sample indices")
    for key, digest in reference["weights"].items():
        if data["weights"].get(key) != digest:
            raise ValueError(f"different {key} weights")
    delta = np.zeros(4)
    for shutter, first in reference["shutters"].items():
        second = data["shutters"][shutter]
        for a, b in zip(first, second, strict=True):
            if a["source"] != b["source"]:
                raise ValueError("different source bytes")
            for key, terms in a["energy"].items():
                for before, after in zip(terms, b["energy"][key], strict=True):

                    def readings(table):
                        return np.array([values(row) for row in table], float)

                    diff = np.abs(readings(after) - readings(before))
                    delta = np.maximum(delta, np.nanmax(diff, axis=0))
    return delta


def summarize(data):
    for label, entries in data["shutters"].items():
        both = [z for z in entries if "full" in z["energy"]]
        for subset in [both, entries]:
            if not subset:
                continue
            for region, name in enumerate(REGIONS):
                print(
                    label,
                    name,
                    len(subset),
                    "sizes · noise, checker and stripe RMS. Broad and fine gain, error",
                )
                for k in subset[0]["energy"]:
                    if not all(k in z["energy"] for z in subset):
                        continue
                    means = np.mean([z["energy"][k][region] for z in subset], 0)
                    group = [values(x) for x in means]
                    print(
                        k,
                        *np.round(
                            [*(x[0] for x in group[:3]), *group[3][2:], *group[4][2:]],
                            4,
                        ),
                    )


@torch.inference_mode()
def run(a):
    torch.set_num_threads(1)
    if a.device == "cuda":
        torch.backends.cuda.matmul.allow_tf32 = False
        torch.backends.cudnn.allow_tf32 = False
    bank = pan.v.sintel.load(a.bank, "val")
    ids = range(0, len(bank), a.stride)
    raw = torch.from_numpy(bank[:: a.stride, 0].copy()).to(a.device)
    mask = regions(raw)
    n = mask.sum((0, 2, 3), dtype=torch.float64).long().tolist()
    nets, teachers, files = networks(a)
    data = {
        "validation": pan.v.sintel.SPLITS["val"][3],
        "weights": files,
        "seed": SEED,
        "stride": a.stride,
        "count": len(ids),
        "regions": REGIONS,
        "pixels": n,
        "fields": VALUES,
        "probes": PROBES,
        "shutters": {},
    }
    for label in ("center", "area"):
        out = data["shutters"][label] = []
        for shape in SHAPES:
            row = score(raw, mask, nets, teachers, ids, shape, label == "area", a.batch)
            out.append(row)
            print(label, shape, row["source"][:12], flush=True)
    check(data)
    if a.reference is not None:
        before = json.loads(a.reference.read_bytes())
        print(
            "Maximum changes in output RMS, high RMS, gain (pp), error RMS",
            compare(data, before),
        )
    with a.output.open("x", encoding="utf-8") as f:
        json.dump(data, f, allow_nan=False, separators=(",", ":"))
    summarize(data)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "bank", type=Path, help="training bank, or a saved result to inspect"
    )
    p.add_argument("output", type=Path, nargs="?")
    p.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    p.add_argument("--stride", type=int, default=1)
    p.add_argument("--batch", type=int, default=8)
    p.add_argument(
        "--reference", type=Path, help="verify the same sources and controls"
    )
    p.add_argument("--gpu", type=Path)
    p.add_argument("--npu", type=Path)
    a = p.parse_args()
    if a.output is None:
        if a.gpu or a.npu:
            p.error("alternate weights require a bank and output")
        saved = json.loads(a.bank.read_bytes())
        check(saved)
        if a.reference:
            print(
                "Maximum changes in output RMS, high RMS, gain (pp), error RMS",
                compare(saved, json.loads(a.reference.read_bytes())),
            )
        summarize(saved)
    elif min(a.batch, a.stride) < 1 or a.output.exists():
        p.error("use a new output and positive batch size and stride")
    else:
        run(a)
