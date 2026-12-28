"""Pack real same-draw samples for judging ZeroSR across render sizes.

The page reads no sibling files. A single row in the ledger authenticates
a six-picture RGB block, in order from trial_bank.PICTURES. Trim the large
crop symmetrically so both versions show exactly the same centre pixels.
Optionally add two further pictures from the matched-display controls.
"""

import argparse
import base64
import json
import zlib
from pathlib import Path

import network_bank as net
import numpy as np
import trial_bank as b

# Store the reference only once per camera. Within each record, make
# full -> gpu, gpu -> truth, npu -> gpu, and trial -> previous deltas.
PARENTS = (2, 0, 2, 2, 3)
ORDER = (2, 1, 3, 4, 5)
BUDGET = (3_700_000, 16 * 1024**2)
TEMPLATE = Path(__file__).with_suffix(".html.in")


def centre(sample, shape):
    w, h = shape
    x, y = ((a - b1) // 2 for a, b1 in zip(b.CROP, shape, strict=True))
    if (
        min(x, y) < 0
        or min(w, h) < 1
        or 2 * x + w != b.CROP[0]
        or 2 * y + h != b.CROP[1]
    ):
        raise ValueError("non-centred crop")
    return sample[:, y : y + h, x : x + w]


def encode(rgb):
    # Red-minus-green, green, and blue-minus-green, in whole planes.
    v = rgb.copy()
    v[..., 0] -= v[..., 1]
    v[..., 2] -= v[..., 1]
    data = np.moveaxis(v, -1, -3).tobytes()
    return base64.b64encode(zlib.compress(data, level=7)).decode("ascii")


def decode(text, shape):
    raw = zlib.decompress(base64.b64decode(text, validate=True))
    v = np.moveaxis(np.frombuffer(raw, "u1").reshape(-1, 3, *shape[::-1]), 1, -1).copy()
    v[..., 0] += v[..., 1]
    v[..., 2] += v[..., 1]
    return v


def layout(added):
    if added:
        return (*PARENTS, 2, 2), (*ORDER, 6, 7)
    return PARENTS, ORDER


def unpack(ref, routes, shape, *, added=False):
    parents, order = layout(added)
    rgb = np.concatenate((decode(ref, shape), decode(routes, shape)))
    b.require(len(rgb) == 1 + len(parents), "wrong routes")
    for i in order:
        rgb[i] += rgb[parents[i - 1]]
    return rgb


# sqrt only after pooling over every selected pixel and draw.
# Keep full precision in the ledger and show three decimals here.
def metrics(g):

    def take(name):
        return dict(zip(b.surfaces.FIELDS, g[name][1:], strict=True))

    quality = []
    if g["quiet"][0]:
        quiet = take("quiet")
        quality.extend(
            [round(quiet[k] ** 0.5, 4) for k in ("unexplained2", "excess2", "color2")]
        )
        quality.append(quiet["persistent"])
    else:
        quality.extend([None] * 4)
    if g["texture"][0]:
        detail = take("texture")
        quality.extend(
            (
                round(detail["missing2"] ** 0.5, 4),
                round(100.0 * detail["dot"] / detail["ref2"], 3),
            )
        )
    else:
        quality.extend([None] * 2)
    return quality


def data(report, folder, shape, *, controls=None):
    meta = b.validate(report)["meta"]
    cameras = {}
    sizes = {}
    rows = {}
    extra = controls is not None
    parents, order = layout(extra)
    routes = b.PICTURES
    if extra:
        record, root = controls
        net.validate(report, record)
        routes = (*routes, *net.ADDED)
    for index, r in enumerate(report["rows"]):
        case = r["case"]
        c, j, _coverage, _event = case
        key = b.key(case)
        samples = b.read_crop(folder / f"{key}.rgb", r["crop"])
        results, surfaces = r["results"], r.get("surfaces")
        if extra:
            row = record["rows"][index]
            samples = np.concatenate([samples, net.rgb(root / f"{key}.rgb", row)])
            results = {**results, **row["results"]}
            surfaces = {**surfaces, **row["surfaces"]}
        crop = centre(samples, shape)
        if c not in cameras:
            x, y, w, h = r["crop"]["box"]
            cameras[c] = {
                "name": meta["cameras"][c][0],
                "fps": meta["cameras"][c][2],
                "at": [x + (w - shape[0]) // 2, y + (h - shape[1]) // 2],
                "rgb": encode(crop[:1]),
            }
        sizes[j] = meta["sizes"][j]
        packed = encode(crop[1:] - crop[list(parents)])
        if not np.array_equal(
            unpack(cameras[c]["rgb"], packed, shape, added=extra), crop
        ):
            raise ValueError(f"different pixels or reference at {key}")
        d = []
        for tag in routes[1:]:
            _digest, phase, numbers, _tracked = results[tag]
            wrong = sum(
                i >= b.h.hitches.FIRST
                for i in b.h.mistakes(phase, list(range(b.h.COUNT)))
            )
            d.append([*numbers, wrong])
        rows[key] = {"rgb": packed, "scores": d}
        if "surfaces" in r:
            groups = r["surfaces"]["full"]
            rows[key]["tiles"] = [groups[k][0] for k in ("quiet", "texture")]
            rows[key]["diagnostics"] = [metrics(surfaces[k]) for k in routes[1:]]
    return {
        "ledger": b.sha(report),
        "weights": report["weights"],
        "draw": b.FRAME + 1,
        "frames": meta["frames"],
        "first": meta["first"],
        "shape": shape,
        "pilot": meta["pilot"],
        "out": meta["output"],
        "cameras": cameras,
        "sizes": sizes,
        "routes": routes,
        "deltas": [[i, parents[i - 1]] for i in order],
        "controls": b.sha(record) if extra else None,
        "cases": rows,
    }


def embed(payload, template):
    tag = "@@RENDER_SIZES@@"
    if template.count(tag) != 1:
        raise ValueError("missing data placeholder")
    text = json.dumps(payload, separators=(",", ":"), allow_nan=False).replace(
        "<", "\\u003c"
    )
    return template.replace(tag, text).encode()


def build(ledger, folder, *, gallery=False, units=None, networks=None):
    report = b.load(ledger)
    b.require(report == b.collect(folder, report["meta"]["pilot"]), "wrong records")
    controls = None
    if networks is not None:
        path, root = networks
        extra = b.load(path)
        b.require(extra == net.collect(report, root), "wrong control records")
        controls = (extra, root)
    template = TEMPLATE.read_text()
    sizes = (units,) if units is not None else range(12 if gallery else 6, 1, -1)
    for n in sizes:
        value = data(report, folder, [n * 16, n * 10], controls=controls)
        page = embed(value, template)
        if len(page) <= BUDGET[int(gallery)]:
            return page, value
    raise ValueError("file too large")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("ledger", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("page", type=Path)
    p.add_argument(
        "--gallery", action="store_true", help="allow the larger remote version"
    )
    p.add_argument(
        "--units", type=int, choices=range(2, 13), help="crop width in blocks of 16"
    )
    p.add_argument(
        "--networks",
        metavar=("LEDGER", "FOLDER"),
        nargs=2,
        type=Path,
        help="include Full through R8 and the zero-correction control",
    )
    a = p.parse_args()
    page, value = build(
        a.ledger, a.folder, gallery=a.gallery, units=a.units, networks=a.networks
    )
    with a.page.open("xb") as f:
        f.write(page)
    print(len(page), value["shape"], len(value["cases"]), value["ledger"])


if __name__ == "__main__":
    main()
