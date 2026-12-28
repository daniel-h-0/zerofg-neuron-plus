"""Predict native game samples from the displayed image at recorded projection offsets."""

import numpy as np

JITTER = np.array([[-1, -3], [3, -1], [-3, 1], [1, 3]], dtype=np.float32) / 8
METHODS = ("lanczos", "bilinear")


def _weights(index, extent, method):
    if method not in METHODS:
        raise ValueError("unknown output sampling method")
    radius = 3 if method == "lanczos" else 1
    coords = np.arange(1 - radius, radius + 1)[:, None] + np.floor(index).astype(int)
    if coords.min() < 0 or coords.max() >= extent:
        raise ValueError("camera sample too close to crop boundary")
    d = index - coords
    w = np.sinc(d) * np.sinc(d / 3) if radius == 3 else 1 - np.abs(d)
    return coords, (w / w.sum(0)).astype("f4")


def _coordinates(points, scale, current, target, accumulated):
    # Raw samples at column x observe x - jitter. The single-frame
    # output has the current shift baked in. History aims at the centre.
    return (points + 0.5 + (0 if accumulated else current) - target) * scale - 0.5


def sample(shown, crop, sites, current, target, accumulated, method):
    """Read a Cartesian grid of sites in the input from a reconstructed luma image."""
    w, h = crop
    oh, ow = shown.shape
    px = _coordinates(sites[0], ow / w, current[0], target[0], accumulated)
    py = _coordinates(sites[1], oh / h, current[1], target[1], accumulated)
    ix, wx = _weights(px, ow, method)
    iy, wy = _weights(py, oh, method)
    # Separable reads. Discard unused columns before filtering rows.
    x0, x1 = ix.min(), ix.max() + 1
    take = shown[:, x0:x1]
    values = take[iy[0]] * wy[0, :, None]
    for loc, weight in zip(iy[1:], wy[1:]):
        values += take[loc] * weight[:, None]
    values = np.ascontiguousarray(values.T)
    ix = ix - x0
    result = values[ix[0]] * wx[0, :, None]
    for loc, weight in zip(ix[1:], wx[1:]):
        result += values[loc] * weight[:, None]
    return result.T


def mean_product(a, b):
    return np.mean(a * b, dtype="f8")


def rms(a):
    return float(np.sqrt(mean_product(a, a)))


def measure(frames, raw, start, crop, xy, mask, phase, accumulated):
    """Score frame i against the input sampled on draw i+1.

    raw and mask refer to the original camera grid. xy gives the top
    left of the unfiltered source crop on that grid. Masks come from
    the input alone and stay identical across methods and ratios.
    """
    h, w = raw.shape[1:]
    if (
        mask.shape != (h, w)
        or mask.dtype != bool
        or not mask.any()
        or not 0 <= phase < 4
        or not 4 <= start <= len(raw) - 8
    ):
        raise ValueError("invalid sample mask or timeline")
    sy, sx = np.nonzero(mask)
    y0, y1 = sy.min(), sy.max() + 1
    x0, x1 = sx.min(), sx.max() + 1
    kept = mask[y0:y1, x0:x1]
    sites = (np.arange(x0, x1) - xy[0], np.arange(y0, y1) - xy[1])
    count = len(raw) - start - 1
    selected = raw[:, sy, sx]
    previous = selected[start:-1]
    unseen = selected[start + 1 :]
    control = unseen - previous
    energy = mean_product(control, control)
    if energy <= 0:
        raise ValueError("no phase contrast")
    states = {m: [] for m in METHODS}
    later = {m: [] for m in METHODS}
    shape = None
    for i, frame in zip(range(start, len(raw) - 1), frames, strict=True):
        if shape is None:
            shape = frame.shape
        if frame.shape != shape or not np.isfinite(frame).all():
            raise ValueError("inconsistent or invalid output")
        now = JITTER[(phase + i) % 4]
        next_point = JITTER[(phase + i + 1) % 4]
        for m in METHODS:

            def observed(target, image=frame, current=now, method=m):
                return sample(image, crop, sites, current, target, accumulated, method)[kept]

            own, predicted = observed(now), observed(next_point)
            states[m].append((own, predicted, observed((0.0, 0.0))))
            if i < start + 4:
                # Check every offset in a disjoint later cycle too. Include the
                # current offset once and the three other offsets once each.
                for k in range(len(raw) - 4, len(raw)):
                    offset = (k - i) % 4
                    if offset == 0:
                        v = own
                    elif offset == 1:
                        v = predicted
                    else:
                        v = observed(JITTER[(phase + k) % 4])
                    diff = v - selected[k]
                    later[m].append(mean_product(diff, diff))
    result = {
        "points": int(kept.sum()),
        "count": count,
        "repeat": rms(unseen - selected[start - 3 : -4]),
        "copy": rms(control),
    }
    for method, estimates in states.items():
        current, predict, center = np.stack(estimates, axis=1)
        result[method] = {
            "next": rms(predict - unseen),
            "current": rms(current - previous),
            "hold": rms(predict[-1] - unseen[-1]),
            "cycle": float(np.sqrt(np.mean(later[method]))),
            "change": rms(np.diff(center, axis=0)),
            "contrast": float(mean_product(predict - current, control) / energy),
        }
    return result


CELL = 8
FIELD = (160, 88, 960, 544)
SIZES = ((1280, 720), (960, 540), (1136, 639))
INTERVAL = 24
FIRST = 15


def replay_labels(phase, temporal):
    """The ledger's frame number and phase must agree in a locked replay."""
    if phase not in range(4):
        raise ValueError("expected the first phase of RGSS4")
    labels = []
    for i in range(INTERVAL - 1):
        p = (phase + i) % 4
        x, y = JITTER[p] if temporal else (0, 0)
        labels.append(f"{i + (phase if temporal else 0)} {p} {x} {y}\n")
    return "".join(labels)


def observations(rgba):
    """Luma on the common camera grid, before resizing or reconstruction."""
    if rgba.ndim != 4 or rgba.shape[1:] != (720, 1280, 4) or rgba.dtype != np.uint8:
        raise ValueError("expected original 1280 x 720 RGBA8 pictures")
    x, y, w, h = FIELD
    return luma(rgba[:, y : y + h, x : x + w])


def luma(rgba):
    a, b, c = (rgba[..., i].astype("f4") for i in range(3))
    return a * 0.25 + b * 0.5 + c * 0.25


def _stable(frames, phase):
    """Screen for repeatability and agreement with the logged jitter."""
    _n, h, w = frames.shape
    data = frames.reshape(-1, 4, h, w)
    avg = np.mean(data, 0)
    scene = avg.mean(0)
    mean = avg - scene

    def pool(u):
        return u.reshape(-1, h // CELL, CELL, w // CELL, CELL).mean((0, 2, 4))

    # A positive camera offset moves the picture right or down. The
    # corresponding scene sample moves left or up.
    dx = (np.roll(scene, 1, 1) - np.roll(scene, -1, 1)) * 0.5
    dy = (np.roll(scene, 1, 0) - np.roll(scene, -1, 0)) * 0.5
    amplitude = np.sqrt(pool(mean**2))
    residual = np.sqrt(pool((data - avg) ** 2))
    clear = (amplitude > 2.5) & (residual < 1.25) & (residual * 5 < amplitude)
    clear[:2] = False
    clear[-2:] = False
    clear[:, :2] = False
    clear[:, -2:] = False
    correlations = []
    for k in range(4):
        j = np.roll(JITTER, -phase - k, 0)
        expected = dx * j[:, 0, None, None] + dy * j[:, 1, None, None]
        g = np.sqrt(pool(expected * expected))
        correlations.append(pool(expected * mean) / (g * amplitude + 1e-7))
    return clear & (correlations[0] > 0.50) & (correlations[0] > np.maximum.reduce(correlations[1:]) + 0.20)


def tiles(raw, phase):
    """Repeated phase-sensitive 8 x 8 regions in both parts of the clip.

    The screen uses original inputs, including the held samples. It never
    examines any candidate's output. This measures conditional agreement
    on these specific regions, not generalization to a blind test set.
    """
    if (
        raw.ndim != 3
        or len(raw) != INTERVAL
        or phase not in range(4)
        or any(v % CELL for v in raw.shape[1:])
    ):
        raise ValueError("expected 24 luma images on a tile grid and a valid first phase")
    h, w = raw.shape[1:]
    a, b = raw[4:16], raw[16:24]
    p = a.reshape(3, 4, h, w).mean(0)
    err = (b.reshape(2, 4, h, w) - p) ** 2
    mse = err.reshape(2, 4, h // CELL, CELL, w // CELL, CELL).mean((0, 1, 3, 5))
    return _stable(a, phase) & _stable(b, phase) & (mse <= 1.25**2)


def window(raw, phase):
    """Take the first aligned window with the largest eligible area."""
    if len(raw) < 32:
        raise ValueError("camera burst too short")
    return max(
        (
            (offset, tiles(raw[offset : offset + INTERVAL], phase))
            for offset in range(0, len(raw) - INTERVAL + 1, 4)
        ),
        key=lambda pair: np.count_nonzero(pair[1]),
    )


def prepare(rgba, size, phase):
    """Return replay bytes, common luma, crop offset on that grid and sites to score."""
    if size not in SIZES or len(rgba) != INTERVAL:
        raise ValueError("unexpected input dimensions or number of frames")
    raw = observations(rgba)
    t = tiles(raw, phase)
    if np.count_nonzero(t) < 16:
        raise ValueError("too few stationary sites")
    w, h = size
    x, y = (1280 - w) // 2, (720 - h) // 2
    mask = t.repeat(CELL, 0).repeat(CELL, 1)
    # Withhold the last frame from the replay, even for the spatial run.
    return rgba[:-1, y : y + h, x : x + w], raw, (x - FIELD[0], y - FIELD[1]), mask
