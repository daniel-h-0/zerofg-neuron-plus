"""Fit-time estimates of the colour-only velocity correction, on synthetic input.

All displacements in the solver are in input pixels. Engine masks and reference
flow enter only through the training rows returned by extract().
"""

import json

import numpy as np


def bilinear(layer, xy):
    h, w = layer.shape[:2]
    xf = np.clip(xy[..., 0], 0, w - 1.001)
    yf = np.clip(xy[..., 1], 0, h - 1.001)
    x = xf.astype("i")
    y = yf.astype("i")
    fx = (xf - x).astype("f")
    fy = (yf - y).astype("f")
    a = layer[y, x] * (1 - fx) + layer[y, x + 1] * fx
    b = layer[y + 1, x] * (1 - fx) + layer[y + 1, x + 1] * fx
    return a * (1 - fy) + b * fy


def length(f):
    return np.sqrt((f * f).sum(-1))


def dot(a, b):
    return np.sum(a * b, axis=-1)


def sat(x):
    return np.clip(x, 0.0, 1.0)


def smooth(a, b, x):
    t = sat((x - a) / (b - a))
    return t * t * (3.0 - 2.0 * t)


def limit(x, n):
    return x * np.minimum(1.0, n / np.maximum(0.001, length(x)))[:, None]


def image(img, p):
    h, w = img.shape
    x, y = np.moveaxis(p.astype("i"), -1, 0)
    a = x.clip(0, w - 1)
    b = (x - 1).clip(0, w - 1)
    c = y.clip(0, h - 1)
    d = (y - 1).clip(0, h - 1)
    return np.stack([img[c, b], img[c, a], img[d, a], img[d, b]], -1).astype("f") * (1.0 / 255.0)


def read_tile(tile, pos):
    # Coordinates measured from upper left, pixel centres at .5.
    out = np.stack([bilinear(layer, pos / 16.0 - 0.5) for layer in tile.transpose(2, 0, 1)], -1)
    if not np.isfinite(out).all():
        raise ValueError("nonfinite tile motion")
    return out


def solve(here, prior, pos, v, samples, loops):
    offsets = np.stack(np.meshgrid(samples, samples), axis=-1).reshape(1, -1, 2)
    loc = pos[:, None, :] + offsets
    current = image(here, loc)
    for _ in range(loops):
        off = np.floor(v + 0.5)
        last = image(prior, loc + off[:, None, :])
        a, b, c, d = np.moveaxis((current + last) * 0.25, -1, 0)
        g = np.stack([b + c - a - d, a + b - c - d], -1)
        delta = (current - last).mean(-1) - dot(g, (v - off)[:, None, :])
        weight = 1.0 / (1.0 + 110.0 * delta * delta)
        wg = g * weight[..., None]
        diag = (wg * g).sum(1) + 0.003
        cross = (wg[..., 0] * g[..., 1]).sum(-1)
        step = (wg * delta[:, :, None]).sum(1)
        det = diag[:, 0] * diag[:, 1] - cross * cross
        adj = (step * diag[:, ::-1] - step[:, ::-1] * cross[:, None]) / det[:, None]
        v = v + limit(adj, 2.4)
        err = (weight * np.abs(delta)).sum(-1) / np.maximum(0.01, weight.sum(-1))
        power = diag.sum(-1) - 0.006
        structure = sat(4.0 * det / (diag.sum(-1) ** 2))
    return v, err, power, structure


def build(green, tiles, labels, t, pos, scale):
    primary = read_tile(tiles[t, 0].astype("f"), pos)
    v = primary[:, :2]
    last = read_tile(tiles[t - 1, 0].astype("f"), pos + v * scale)[:, :2]
    accel = (v - last) * scale
    diff = length(accel)
    init = v * scale
    long, e4, p4, s4 = solve(green[t], green[t - 4], pos, 4.0 * init, np.array([-4, -1, 2, 5]), 2)
    quality = 1.0 - smooth(0.099 * 0.33, 0.099, e4)
    trust = 1.0 - 0.5 * smooth(0.1, 0.6, diff)
    four = long * 0.25 - init
    offset = four * (trust * quality)[:, None]
    base = init + (labels[t - 1, 2:] - labels[t, 2:])[None, :]
    short, e1, p1, s1 = solve(green[t], green[t - 1], pos, base, np.array([-3, 0, 3]), 1)
    one = short - base
    # Costs are invariant to translation and mirror. Vectors transform with the picture.
    a, b, c = limit(accel, 1.0), limit(four, 1.0), limit(one, 1.0)
    prior = limit(init, 4.0) * 0.25
    scale_feature = 1.0 / scale.mean()
    x = np.stack(
        [
            quality,
            trust,
            p4 * 2.0,
            s4,
            diff,
            primary[:, 2],
            primary[:, 3],
            length(four),
            e1 * 10.0,
            p1 * 2.0,
            s1,
            length(one),
            dot(a, b),
            dot(a, c),
            dot(b, c),
            length(b - c),
            dot(a, prior),
            dot(b, prior),
            dot(c, prior),
            length(prior),
            e4 * 10.0,
            np.full(len(pos), scale_feature * 0.5),
            length(one - four),
            length(one - offset),
        ],
        1,
    )
    feat = np.clip(x, -1.0, 1.0)
    vectors = np.stack([a, b, c, offset, prior], axis=1)
    valid = dot(v, v) >= 0.12
    return feat, vectors, offset, valid


def extract(data, i, n=640):
    """Select half-resolution sites with a valid target and the same projection four frames ago."""
    rng = np.random.default_rng(63787 + i)
    cfg = json.loads(str(data["meta"]))["cfg"]
    scale = np.array(cfg["input"], "f") / np.array(cfg["output"], "f")
    planes = data["planes"]
    records = []
    for t in range(11, 19):
        if not data["status"][t, 6]:
            continue
        if not np.allclose(data["labels"][t, 2:], data["labels"][t - 4, 2:]):
            raise ValueError("mismatched projection")
        raw = planes[t, 0].view("<f2").astype("f")
        eligible = data["mask"][t].astype(bool) & (length(raw) > 0.55)
        # Reserve one receptive field on each border for inference safeguards.
        eligible[:6] = eligible[-6:] = False
        eligible[:, :6] = eligible[:, -6:] = False
        ys, xs = np.where(eligible)
        if len(ys) < 48:
            continue
        ix = rng.choice(len(ys), min(n, len(ys)), replace=False)
        y = ys[ix]
        x = xs[ix]
        truth = data["truth"][t, y, x].astype("f")
        base = raw[y, x]
        edge = data["edge"][t, y, x].astype("f")
        xy = np.stack((x, y), 1).astype("f")
        coord = (xy + 0.5) * 0.5 - 0.5
        grid = np.floor(coord)
        sample = grid[:, None, :] + np.array([[0, 0], [1, 0], [0, 1], [1, 1]], "f")
        weights = np.prod(1.0 - np.abs(sample - coord[:, None, :]), axis=-1)
        pos, lookup = np.unique(sample.reshape(-1, 2), return_inverse=True, axis=0)
        lookup = lookup.reshape(-1, 4)
        f, v, _, mask = build(
            data["green"], data["tiles"], data["labels"], t, (pos + 0.5) * 4.0, scale
        )
        weights *= mask[lookup]
        # Target the remaining error after the baseline four-frame correction.
        error = (truth - base) * scale
        components = v[lookup]
        records.append(
            {
                "x": f[lookup],
                "weights": weights,
                "vectors": components,
                "goal": error,
                "edge": edge,
                "truth": truth,
                "unit": np.broadcast_to(scale, base.shape),
            }
        )
    if not records:
        return {}
    out = {k: np.concatenate([r[k] for r in records], 0) for k in records[0]}
    if not all(np.isfinite(v).all() for v in out.values()):
        raise ValueError("nonfinite motion")
    return out
