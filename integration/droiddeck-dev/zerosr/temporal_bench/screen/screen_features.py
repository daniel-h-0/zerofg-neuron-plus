"""Reduce training exemplars to four green taps per cell. Layout matches GLSL."""

import numpy as np

PHASES = np.array([[-0.125, -0.375], [0.375, -0.125], [-0.375, 0.125], [0.125, 0.375]], np.float32)


def features(raw, meta):
    v = raw.reshape(-1, 4, 5, 2, 2, 5, 2, 2).transpose(0, 1, 2, 5, 3, 6, 4, 7).reshape(
        -1, 4, 25, 4, 4
    ).astype("f") * (1 / 255.0)
    c, p, b, e = v.transpose(1, 0, 2, 3, 4)
    lo = np.minimum(np.minimum(c, p), np.minimum(b, e))
    hi = np.maximum(np.maximum(c, p), np.maximum(b, e))
    drift = hi - lo
    now = np.abs(c - p)

    def mx(q):
        return np.maximum(
            np.maximum(q[:, :, :, 0], q[:, :, :, 1]), np.maximum(q[:, :, :, 2], q[:, :, :, 3])
        )

    def avg(q):
        return (q[:, :, :, 0] + q[:, :, :, 1] + q[:, :, :, 2] + q[:, :, :, 3]) * 0.25

    def stable(delta, cap):
        loss = (delta >= cap / 255.0).astype("f")
        return np.maximum(mx(c - loss) + mx(-c - loss), 0.0)

    present = mx(c) + mx(-c)
    level = mx(hi) + mx(-lo)
    lo4 = np.maximum(mx(lo) + mx(-hi), 0.0)
    exact = stable(drift, 1.5)
    near = stable(drift, 7.5)
    recent = stable(now, 2.5)
    # A new stroke can have no stable taps. Compare its local contrast with
    # the largest contrast present on this exact footprint before the change.
    past = np.maximum(np.maximum(mx(p) + mx(-p), mx(b) + mx(-b)), mx(e) + mx(-e))

    def agreement(current, previous, phase):
        dv = PHASES[(phase - 1) % 4] - PHASES[phase % 4]
        a, g, h, f = np.moveaxis(current + previous, 3, 0)
        model = (
            (g + f - a - h) * dv[:, 0, None, None] + (h + f - a - g) * dv[:, 1, None, None]
        ) * 0.25
        obs = avg(current - previous)
        return np.abs(obs) - np.abs(obs - model)

    # A thin projected edge may have almost no change between two phases.
    # Average all three adjacent tests before normalizing and rounding to FP16.
    j = meta[:, 7].astype("i")
    edge = agreement(c, p, j) + agreement(p, b, j - 1) + agreement(b, e, j - 2)
    error = edge * (1 / 3.0) / (level + 0.025)
    rel = np.stack(
        [
            present,
            level,
            avg(drift),
            avg(now),
            lo4,
            exact,
            near,
            recent,
            (present - past) / (level + 0.025),
            lo4 / (level + 0.025),
            near / (level + 0.025),
            error,
        ],
        axis=3,
    )
    return rel.mean(2).astype("f2")


def view(features):
    # 2x2 bilinear groups in the corners, the four immediate neighbours
    # share a boundary. A motion-displaced title can reject a pin.
    t = features.astype("f")
    centre = t[:, 12]
    cross = (t[:, 7] + t[:, 11] + t[:, 13] + t[:, 17]) * 0.25
    outer = np.zeros_like(cross)
    for base in (0, 3, 15, 18):
        outer += 0.0625 * (t[:, base] + t[:, base + 1] + t[:, base + 5] + t[:, base + 6])
    return np.column_stack((centre, cross, outer))


def border_penalty(features):
    """FP32 mirror of jsr_decide.frag for evaluating the trained scores."""

    def smooth(a, b, value):
        t = np.clip((value - a) / (b - a), 0, 1)
        return t * t * (3 - 2 * t)

    contrast, drift = features[:, 0], features[:, 2]
    centered = np.maximum(features[:, 6], features[:, 7])
    quiet = smooth(0.003, 0.035, centered - 0.45 * drift)
    entry = smooth(0.05, 0.17, contrast) * smooth(0.09, 0.20, drift)
    return 2 * smooth(0.008, 0.045, drift) * (1 - np.maximum(quiet, entry))


# Numbers are part of the generation seed. Only scrub and mix are included.
# Use procedural thin edges as counterexamples and reserve the final four.
TRAIN = tuple(i for i in range(84) if i % 4 < 2) + tuple(range(84, 118))
CHECK = tuple(range(118, 122))


def reduce_patches(raw, meta):
    if raw.dtype != np.uint8 or raw.shape != (len(meta), 4, 20, 20) or meta.shape != (len(raw), 8):
        raise ValueError("expected four 20x20 green patches per sample and eight labels")
    if not len(raw) or meta.dtype != np.uint8 or np.any(meta[:, 7] > 3):
        raise ValueError("invalid phases")
    f = np.concatenate(
        [features(raw[a : a + 640], meta[a : a + 640]) for a in range(0, len(raw), 640)]
    )
    return view(f)
