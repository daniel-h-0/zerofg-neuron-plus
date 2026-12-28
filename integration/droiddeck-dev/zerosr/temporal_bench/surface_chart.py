"""Artificial surfaces for ZeroSR. Luma is YCoCg Y on the 0..255 scale.

Rows contain phase-dependent flat shading, independent grain, weak
periodic detail and high-contrast detail. Reference coordinates are
centres on the output grid. The recorded jitter moves the image by +j
source pixels. Average the target over one output pixel analytically.
"""

import numpy as np
from camera_samples import JITTER

FRAMES = 23
ROWS = ("phase", "grain", "weak", "strong")
SIZES = ((512, 288), (454, 255), (384, 216), (614, 346), (580, 327), (690, 386))
PANEL = (768, 432)
FIELDS = ("rms", "high", "change", "tint", "gain", "extra")
SEED = 261273


def field(size, output, phase=None):
    w, h = size
    if phase is not None and phase not in range(-1, 4):
        raise ValueError("invalid sample phase")
    if min(w, h) < 12 or max(w / output[0], h / output[1]) > 1:
        raise ValueError("input outside chart")
    ow, oh = output
    reference = phase is None
    ax, ay = (0.0, 0.0) if reference or phase == -1 else JITTER[phase]
    x = (np.arange(w, dtype="f4") + 0.5 - ax) * (ow / w)
    y = (np.arange(h, dtype="f4") + 0.5 - ay) * (oh / h)
    rgb = np.empty((h, w, 3), "f4")
    # Different apparent brightness sequences. No input-dependent choices.
    lights = np.asarray([[-3, 3, -3, 3], [-8, 2, 8, -2], [-5, 13, -13, 5], [15, -8, -15, 8]], "f4")
    for r in range(4):
        (iy,) = np.where((4 * y / oh).astype(int).clip(0, 3) == r)
        cy = y[iy, None] - (r + 0.5) * oh / 4
        for k in range(4):
            (ix,) = np.where((4 * x / ow).astype(int).clip(0, 3) == k)
            cx = x[ix] - (k + 0.5) * ow / 4
            val = (
                [80.0, 135.0, 160.0, 120.0][k] + (0.035 + 0.017 * k) * cx + (0.008 - 0.03 * k) * cy
            )
            if r == 0:
                if not reference and phase != -1:
                    val = val + lights[k, phase]
                # Smooth gradient in shadow, with a moving light offset.
                val = val + 8.0 * np.sin(0.037 * cx - 0.012 * cy)
            if r >= 2:
                limit = [3.0, 6.0, 11.0, 20.0][k] if r == 2 else [23.0, 36.0, 52.0, 62.0][k]
                for t, (u, v, a) in enumerate(
                    (
                        (0.071, 0.023, 1.0),
                        (0.049, -0.113, 0.55),
                        (0.157, 0.081, 0.48),
                        (0.242, -0.104, 0.3),
                        (0.121, 0.283, 0.21),
                    )
                ):
                    u, v = ((u, v), (-v, u), (u, -v), (-v, -u))[k]
                    ap = float(np.sinc(u) * np.sinc(v)) if reference else 1.0
                    val = val + limit * a * ap * np.sin(
                        (np.pi * 2) * (cx * u + cy * v) + t * 0.915 + k
                    )
            rgb[np.ix_(iy, ix)] = val[..., None] + np.array(
                [[8.0, -4.0, 0.0], [-3.0, 2.0, -1.0], [-11.0, 0.0, 11.0], [0.0, 0.0, 0.0]][k], "f4"
            )
    return rgb.clip(0, 255)


def generate(size, output, jitter=True, seed=SEED):
    """Uniform RGB8 quantisation at the input. Independent grain each draw."""
    w, h = size
    base = [field(size, output, p) for p in range(4)] if jitter else [field(size, output, -1)]
    rng = np.random.default_rng(seed)
    frames = np.empty((FRAMES, h, w, 4), "u1")
    labels = []
    frames[..., 3] = 255
    for i, f in enumerate(frames):
        a = base[i % len(base)].copy()
        grain = a[h // 4 : h // 2]
        amp = 1.0 + (4 * np.arange(w) // w).astype("f4")
        grain += (
            rng.standard_normal((*grain.shape[:2], 1), "f4")
            + 0.4 * rng.standard_normal(grain.shape, "f4")
        ) * amp[None, :, None]
        f[..., :3] = np.clip(a + 0.5, 0, 255).astype("u1")
        x, y = JITTER[i % 4] if jitter else (0, 0)
        labels.append(f"{i} {i % 4} {x} {y}\n")
    return frames, "".join(labels)


def luma(rgb):
    return 0.25 * rgb[..., 0] + 0.50 * rgb[..., 1] + 0.25 * rgb[..., 2]


def high(x):
    return x[..., 1:-1, 1:-1] - 0.25 * (
        x[..., :-2, 1:-1] + x[..., 2:, 1:-1] + x[..., 1:-1, :-2] + x[..., 1:-1, 2:]
    )


def rms(x):
    return float(np.sqrt(np.mean(x * x, dtype="f8")))


def score(display, reference, inset=15):
    """Rows x levels x fields. Regress against true detail, not output power."""
    if (
        display.ndim != 4
        or display.shape[0] != 8
        or display.shape[1:3] != reference.shape[:2]
        or display.shape[-1] < 3
    ):
        raise ValueError("shape")
    h, w = reference.shape[:2]
    if w % 4 or h % 4 or inset < 0 or min(w, h) // 4 - 2 * inset < 8:
        raise ValueError("patch too small")
    rows = []
    for r in range(4):
        for c in range(4):
            i = slice(h * r // 4 + inset, h * (r + 1) // 4 - inset)
            j = slice(w * c // 4 + inset, w * (c + 1) // 4 - inset)
            ref = luma(reference[i, j].astype("f4"))
            rgb = display[:, i, j, :3].astype("f4")
            y = luma(rgb)
            err = y - ref
            # Screen for a spatial pattern independently from an offset.
            hp = high(y)
            g = high(ref)
            energy = (g * g).mean()
            if r >= 2 and not energy > 0:
                raise ValueError("missing reference detail")
            gain = float((hp * g).mean() / energy) if r >= 2 else 0.0
            noise = hp - g * gain if r >= 2 else high(err)
            row = [
                rms(err),
                rms(high(err)),
                rms(np.diff(y, axis=0)),
                rms(high(rgb[..., 0] - rgb[..., 2])),
                gain,
                rms(noise),
            ]
            rows.append([round(v, 7) for v in row])
    return np.asarray(rows).reshape(4, 4, len(FIELDS))


def render(chain, frames, labels, temporal, worker=None, full=False, *, history=None):
    """Replay a chart and check every phase, dispatch and int8 response."""
    import hashlib
    import subprocess
    import sys
    import tempfile
    from pathlib import Path

    paths = sys.path.copy()
    here = Path(__file__).resolve().parent
    sys.path[:0] = [str(here.parent / "spatial"), str(here)]
    try:
        import qualify as q
        from camera_burst import validate_trace
    finally:
        sys.path[:] = paths

    if history is not None and not temporal:
        raise ValueError("history requires a jitter sequence")
    if worker and full:
        raise ValueError("Lab 13 Full is the GPU control")
    count, height, width, channels = frames.shape
    if channels != 4 or frames.dtype != np.uint8 or count != len(labels.splitlines()) or count < 8:
        raise ValueError("expected a labelled sequence of RGBA8 inputs")
    ow, oh = PANEL
    response = None
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        source, ledger, output, packet = [root / x for x in ("rgba", "labels", "shown", "knots")]
        frames.tofile(source)
        ledger.write_text(labels)
        command = [
            chain.resolve(),
            source,
            ledger,
            output,
            f"size={width}x{height}",
            f"out={ow}x{oh}",
            f"temporal={int(temporal)}",
            "sharp=0.2" if temporal or full else "sharp=0",
        ]
        if worker:
            with packet.open("wb") as replies:
                subprocess.run(
                    [worker.resolve(), str(width), str(height), str(ow), str(oh), "0"],
                    input=np.stack([q.luma(pic) for pic in frames]).tobytes(),
                    stdout=replies,
                    cwd=root,
                    check=True,
                )
            if packet.stat().st_size != count * width * height * 4:
                raise ValueError("expected four int8 knots per input pixel")
            with packet.open("rb") as fp:
                response = hashlib.file_digest(fp, "sha256").hexdigest()
            command.append(("acc_knots=" if temporal else "knots=") + str(packet))
        else:
            command.append("grid=full" if full else "grid=any")
        if history is not None:
            command.append(f"history={history.resolve()}")
        r = q.run(command, root)
        if history is not None and history.stat().st_size != (count - 7) * ow * oh * 4:
            raise ValueError("wrong history length")
        if "Validation Error" in r.stderr or "VUID-" in r.stderr:
            raise ValueError(r.stderr)
        q.check_order(labels, r.stdout, temporal)
        lock = q.check_replay(count, temporal, output, ow * oh, r.stdout)
        validate_trace(r.stdout, labels, temporal)
        if (
            lock != (count - 7 if temporal else 0)
            or f"Grid dispatches or matched responses: {count}" not in r.stderr.splitlines()
        ):
            raise ValueError("incomplete chart replay")
        if worker and f"Replayed {count} aligned knot frames." not in r.stderr:
            raise ValueError("unmatched replies")
        return np.fromfile(output, "u1").reshape(count, oh, ow, 4), response


def replay(chain, size, temporal, worker=None, full=False):
    """Score one host replay. A supplied worker produces all matching int8 replies."""
    frames, labels = generate(size, PANEL, temporal)
    shown, _ = render(chain, frames, labels, temporal, worker, full)
    return score(shown[-8:], field(PANEL, PANEL))


if __name__ == "__main__":
    import argparse
    import json
    from pathlib import Path

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("chain", type=Path)
    p.add_argument("--temporal", action="store_true")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--full", action="store_true", help="use the Lab 13 Full control")
    g.add_argument("--worker", type=Path, help="portable NPU reference")
    options = p.parse_args()
    print(
        json.dumps(
            {
                f"{w}x{h}": replay(
                    options.chain, (w, h), options.temporal, options.worker, options.full
                ).tolist()
                for w, h in SIZES
            },
            allow_nan=False,
        )
    )
