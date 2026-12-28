"""Exercise repeat detection with lighting, disocclusion, thin edges and HUDs.

Every chain sees the same four projection positions and target sequence.
Coordinates are output pixels. Compare with the value at the pixel centre.
The first chart contains an intentionally ambiguous pair. A second chart
changes only the illumination, at several rates around the four-draw cycle.
"""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from camera_samples import JITTER
from surface_chart import PANEL, high, luma, render, rms

FRAMES = 44
WARMUP = 14
SIZES = ((384, 216), (512, 288), (454, 255), (632, 357))
REGIONS = (
    "bias",
    "bias_noise",
    "weak",
    "track",
    "reveal",
    "colour",
    "step",
    "pulse",
    "loop",
    "wire",
    "pan",
    "hud",
)
PERIODS = (2, 3, 3.5, 3.9, 4, 4.1, 4.5, 5, 6, 8, 12, 24)
EXTRA_SIZES = ((408, 230), (540, 306), (362, 204), (619, 347))
PULSES = (2.1, 3.8, 3.9, 3.95, 4.05, 4.1, 4.23, 5.8, 3.95, 4.05, 3.52, 4.5)
AMPLITUDES = (12, 14, 8, 16, 13, 9, 17, 16, 6, 24, 9, 12)
NOISE = (0.0, 0.4, 0.8, 1.25, 1.8, 2.5)
FIELDS = ("image", "change", "high", "red_blue", "fall", "peak_change")


def draw(size, t, truth, *, light=False, anchor=False, seed=371, assisted=True):
    """Generate an RGB8 observation, or the simultaneous unshifted target."""
    pw, ph = PANEL
    w, h = size
    if min(w, h) < 64 or w > pw or h > ph or (truth and size != PANEL):
        raise ValueError("expected a supported chart size")
    if not 0 <= t < FRAMES:
        raise ValueError("time outside the chart")
    phase = t % 4
    jx, jy = JITTER[phase] if assisted and not truth else (0.0, 0.0)
    sx = (np.arange(w, dtype="f4") + 0.5) * (pw / w)
    sy = (np.arange(h, dtype="f4") + 0.5) * (ph / h)
    rgb = np.empty((h, w, 4), "u1")
    rgb[..., 3] = 255
    rtime = t - 20

    def sat(x):
        return np.clip(x, 0, 1)

    rnd = np.random.default_rng(seed + t)
    for idx in range(len(REGIONS)):
        r, k = divmod(idx, 4)
        iw = np.where((sx * 4 / pw).astype(int) == k)[0]
        ih = np.where((sy * 3 / ph).astype(int) == r)[0]
        x0 = sx[iw] - (k + 0.5) * pw / 4
        y0 = sy[ih, None] - (r + 0.5) * ph / 3
        x = x0 - jx * pw / w
        y = y0 - jy * ph / h
        base = 122.0 + 0.13 * x + 0.09 * y
        u = (t + 0.2) * np.pi / 2
        values = [-14.0, 4.0, -6.0, 16.0]
        shift = values[phase]
        if light:
            # Here each flicker is real. A matched phase alone cannot tell.
            a = (
                base
                + 1.6 * np.cos(0.17 * x + 0.39 * y)
                + 15.0 * np.cos(2 * np.pi * t / PERIODS[idx])
            )
        elif idx < 2:
            a = base + 1.6 * np.cos(0.17 * x + 0.39 * y)
            if not truth:
                a = a + shift
                if idx:
                    a += rnd.normal(0, 1.2, size=a.shape)
        elif idx == 2:
            # Faint genuine texture.
            a = (
                base
                + 4.5 * np.cos(1.13 * x + 0.51 * y)
                + 3.0 * np.sin(0.71 * y - 0.21 * x)
            )
        elif idx == 3:
            # Slow subpixel translation.
            b = x - 0.5 * y - 0.26 * t
            a = base + 29 * np.sin(0.41 * b) + 12 * np.cos(0.63 * b + 0.46 * y)
        elif idx == 4:
            # A bright strip reveals a patterned background.
            a = base + 20 * np.sin(0.33 * x + 0.13 * y)
            cover = sat(19.0 - np.abs(x - 0.32 * y - np.clip(8 * rtime - 46, -46, 126)))
            a += (202.0 - a) * cover
        elif idx == 5:
            # Constant green does not rule out motion.
            b = x + y * 0.09 - 2.7 * rtime
            cover = sat(16.0 - np.abs(b))
            a = (base + 9 * np.sin(0.26 * x + 0.13 * y))[..., None] + cover[
                ..., None
            ] * np.array([74.0, 0.0, -58.0])
        elif idx == 6:
            # An abrupt lighting change on the entire patch.
            a = base + 15 * np.sin(0.14 * x + 0.07 * y) + (0.0 if t < 25 else 29.0)
        elif idx == 7:
            # Exactly phase-synchronous scene light. Not identifiable
            # from the same pixels when it is tied to the projection.
            a = base + 1.6 * np.cos(0.17 * x + 0.39 * y) + shift
        elif idx == 8:
            # Motion that really does repeat at the same phase.
            p = x - 0.19 * y - 2.6 * np.sin(u)
            a = base + 56.0 * sat(10.0 - np.abs(p))
        elif idx == 9:
            # Thin diagonal wire crossing the field.
            p = x + 0.28 * y - 1.3 * (t - 24)
            a = base + 85.0 * sat(1.15 - np.abs(p))
        elif idx == 10:
            # A camera pan starting after a still interval.
            p = x - 0.43 * y - 3.1 * max(rtime, 0.0)
            a = (
                base
                + 37 * np.sin(0.63 * p)
                + 21 * np.sin(0.19 * y - 0.23 * p)
                + 18 * np.cos(0.74 * p + 0.51 * y)
            )
        else:
            # An unjittered crosshair over a moving surface.
            a = base + 22 * np.sin(0.55 * x + 0.35 * y - 1.8 * t)
            m = sat(3.0 - np.minimum(np.abs(x0), np.abs(y0))) * sat(
                35.0 - np.maximum(np.abs(x0), np.abs(y0))
            )
            a += (224.0 - a) * m
        if a.ndim == 2:
            a = a[..., None] + np.array([15.0, 0.0, -19.0], dtype="f4")
        rgb[ih[:, None], iw, :3] = np.clip(a + 0.5, 0, 255).astype("u1")
    if anchor:
        # Texture between the cells makes the camera phase observable
        # independently of the lights. The scoring inset excludes it.
        cx = sx % 192 - 96
        cy = sy % 144 - 72
        edge = (np.abs(cx) > 86) | (np.abs(cy[:, None]) > 62)
        u = sx - jx * pw / w
        v = sy[:, None] - jy * ph / h
        z = 139 + 53 * np.sin(0.65 * u - 0.28 * v) + 41 * np.cos(0.43 * v + 0.54 * u)
        z += 19 * np.cos(0.11 * u + 0.38 * v)
        rgb[edge, :3] = np.rint(z[edge, None]).astype("u1")
    return rgb


def measure(out, ref):
    """Per-region errors in 8-bit levels after warmup. Zero for an empty fall mask."""
    if (
        out.shape != ref.shape
        or out.ndim != 4
        or out.shape[1:] != (PANEL[1], PANEL[0], 4)
        or len(out) < WARMUP + 2
    ):
        raise ValueError("unaligned or short phase sequence")
    if out.dtype != np.uint8 or ref.dtype != np.uint8:
        raise ValueError("expected RGBA8")
    v = []
    for k in range(len(REGIONS)):
        r, c = divmod(k, 4)
        y = slice(r * 144 + 20, r * 144 + 124)
        x = slice(c * 192 + 18, c * 192 + 174)
        truth = ref[WARMUP:, y, x, :3].astype("f4")
        rgb = out[WARMUP:, y, x, :3].astype("f4")
        a = luma(rgb)
        target = luma(truth)
        err = a - target
        flick = np.diff(err, axis=0)
        # A negative step picks up a departing bright foreground in the reveal cell.
        # Other cells may also have a step, for example when a light dims.
        trail = np.diff(target, axis=0) < -12.0
        rb = (rgb - truth)[..., 0] - (rgb - truth)[..., 2]
        v.append(
            [
                rms(err),
                rms(flick),
                rms(high(err)),
                rms(rb),
                rms(err[1:][trail]) if np.any(trail) else 0.0,
                np.max((flick * flick).mean((1, 2))) ** 0.5,
            ]
        )
    return np.asarray(v, dtype="f8").round(6)


def generate(size, truth=False, *, light=False, anchor=False):
    return np.stack(
        [draw(size, i, truth, light=light, anchor=anchor) for i in range(FRAMES)]
    )


def exposure(size, seed, *, drift=False, truth=False, framed=True):
    """Tilted fields under real varying light, or unwanted offsets plus noise.

    Use a different starting phase per light and size. In the noise test
    the last six cells also change slowly, identically in source and truth.
    The textured borders provide camera evidence outside each scored area.
    """
    w, h = size
    if (truth and size != PANEL) or (not truth and size not in EXTRA_SIZES):
        raise ValueError("unexpected exposure chart size")
    pw, ph = PANEL
    y, x = np.indices((h, w), dtype="f4")
    x = (x + 0.5) * (pw / w)
    y = (y + 0.5) * (ph / h)
    section = (x // 192).astype(int) + 4 * (y // 144).astype(int)
    cx, cy = x % 192 - 96, y % 144 - 72
    anchor = (np.abs(cx) > 84) | (np.abs(cy) > 60)
    rng = np.random.default_rng(seed)
    phases = rng.uniform(-np.pi, np.pi, 12)
    frames = np.full((FRAMES, h, w, 4), 255, "u1")
    for t in range(FRAMES):
        jx, jy = (0.0, 0.0) if truth else JITTER[t % 4]
        u, v = x - jx * pw / w, y - jy * ph / h
        base = 109.0 + 0.097 * (u - x + cx) + 0.07 * (v - y + cy)
        base += 1.8 * np.sin(0.2 * u + 0.13 * v + np.cos(0.31 * u))
        if drift:
            value = base + np.where(section >= 6, 3 * np.sin(t * 0.15), 0.0)
            if not truth:
                shift = (-16, 9, -3, 10)[t % 4]
                noise = np.array(NOISE)[section % 6] * rng.normal(size=(h, w))
                value += shift + noise
        else:
            level = np.array(AMPLITUDES) * np.sin(
                2 * np.pi * t / np.array(PULSES) + phases
            )
            value = base + level[section]
        if framed:
            surround = (
                125
                + 52 * np.sin(0.38 * u + 0.41 * v)
                + 39 * np.cos(0.63 * u - 0.28 * v)
                + 18 * np.sin(0.42 * v)
            )
            value[anchor] = surround[anchor]
        rgb = value[..., None] + np.array([21, 0, -7])
        frames[t, ..., :3] = np.clip(rgb + 0.5, 0, 255).astype("u1")
    return frames


def replay(chain, size, worker=None, full=False, *, light=False, extra=None):
    if extra is None:
        truth = generate(PANEL, True, light=light, anchor=light)
        source = generate(size, light=light, anchor=light)
    else:
        if light or extra not in ("pulses", "drift"):
            raise ValueError("choose one exposure chart")
        drift = extra == "drift"
        seed = 5744 + EXTRA_SIZES.index(size) + 50 * drift
        truth = exposure(PANEL, seed, drift=drift, truth=True)
        source = exposure(size, seed, drift=drift)
    labels = "".join(
        f"{i} {i % 4} {JITTER[i % 4, 0]} {JITTER[i % 4, 1]}\n" for i in range(FRAMES)
    )
    shown, packet = render(chain, source, labels, True, worker, full)

    def digest(a):
        return hashlib.sha256(a).hexdigest()

    return {
        "source": digest(source),
        "labels": digest(labels.encode()),
        "packet": packet,
        "reference": digest(truth),
        "output": digest(shown),
        "metrics": measure(shown, truth).tolist(),
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("chain", type=Path)
    g = p.add_mutually_exclusive_group()
    g.add_argument("--worker", type=Path, help="portable NPU reference")
    g.add_argument("--full", action="store_true", help="Lab 13 Full GPU control")
    kind = p.add_mutually_exclusive_group()
    kind.add_argument(
        "--lights", action="store_true", help="measure real flicker at twelve periods"
    )
    kind.add_argument(
        "--pulses",
        action="store_const",
        dest="extra",
        const="pulses",
        help="vary the period, amplitude and starting phase",
    )
    kind.add_argument(
        "--drift",
        action="store_const",
        dest="extra",
        const="drift",
        help="add noise and a slow ramp to phase-dependent brightness",
    )
    a = p.parse_args()

    def digest(file):
        with file.open("rb") as f:
            return hashlib.file_digest(f, "sha256").hexdigest()

    rows = PERIODS if a.lights else REGIONS
    if a.extra == "pulses":
        rows = list(zip(PULSES, AMPLITUDES, strict=True))
    if a.extra == "drift":
        rows = [(ramp, n) for ramp in (False, True) for n in NOISE]
    records = {
        f"{w}x{h}": replay(
            a.chain, (w, h), a.worker, a.full, light=a.lights, extra=a.extra
        )
        for w, h in (EXTRA_SIZES if a.extra else SIZES)
    }
    print(
        json.dumps(
            {
                "fields": FIELDS,
                "rows": rows,
                "chain": digest(a.chain),
                "full": a.full,
                "worker": digest(a.worker) if a.worker else None,
                "cases": records,
            },
            separators=(",", ":"),
            allow_nan=False,
        )
    )


if __name__ == "__main__":
    main()
