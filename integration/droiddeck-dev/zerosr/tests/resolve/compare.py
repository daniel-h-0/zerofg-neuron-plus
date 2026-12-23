"""Feed the real fragment shaders identical, explicit histories and compare their outputs."""

import argparse
from itertools import chain
from pathlib import Path
import struct
import subprocess

import numpy as np


RGSS = [(-2, -6), (6, -2), (-6, 2), (2, 6)]
GRID = [(-4, -4), (4, -4), (-4, 4), (4, 4)]
FORMATS = ("rgba", "bgra", "rgb10", "half")


def packed(x, fmt):
    """RGBA8 code values in, raw native bytes out. Float inputs may have finer steps."""
    if fmt == "rgba":
        return x.astype(np.uint8, copy=False)
    if fmt == "bgra":
        return x[..., [2, 1, 0, 3]].astype(np.uint8, copy=False)
    if fmt == "half":
        return (x.astype(np.float32) / 255).astype("<f2")
    scale = np.array([1023, 1023, 1023, 3], dtype=np.float32)
    v = np.rint(x * (scale / 255)).astype("<u4")
    return v[..., 0] | v[..., 1] << 10 | v[..., 2] << 20 | v[..., 3] << 30


def unpacked(raw, fmt):
    """Raw channels in RGBA order. Do not scale or round away any differences."""
    if fmt == "rgb10":
        u = np.frombuffer(raw, dtype="<u4")
        return np.stack([u & 1023, u >> 10 & 1023, u >> 20 & 1023, u >> 30], axis=1)
    xy = np.frombuffer(raw, dtype="<f2" if fmt == "half" else np.uint8).reshape(-1, 4)
    return xy[:, [2, 1, 0, 3]] if fmt == "bgra" else xy


def header(dims, *, phase=0, pattern=RGSS, side=3, strength=1, mode=1, sign=1,
           locked=True, sharp=.4, sigma=7, threshold=.008, lo=.012, hi=.032,
           cam=(.22, .38), rounds=1, repeat=False, link=False, cold=False):
    """u32 rounds/reuse bit, 112 bytes of pc_jsr, then the two camera thresholds."""
    assert 1 <= rounds <= 128
    offsets = [v / 16 for i in range(4) for v in pattern[(phase - i) % 4]]
    if link and cold:
        raise ValueError("select either a cold start or the previous motion bank")
    flags = int(repeat) << 31 | int(link) << 30 | int(cold) << 29
    return struct.pack("<I30f", rounds | flags, -1, -1, 1, 1, *dims, *offsets,
                       mode, sharp, sigma, sign, threshold, lo, hi, locked,
                       side, strength, 0, 0, *cam)


class Replay:
    def __init__(self, exe, gpu, dims, fmt, control, variant, *, rolling=False):
        self.dims = dims
        self.fmt = fmt
        self.proc = subprocess.Popen(
            [str(exe), *(["--rolling"] if rolling else []),
             *(str(k) for k in (gpu, *dims, fmt, control, variant))],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
        )

    def __enter__(self):
        return self

    def __exit__(self, kind, exc, tb):
        self.proc.stdin.close()
        self.proc.stdout.close()
        code = self.proc.wait()
        if kind is None and code:
            raise RuntimeError(f"renderer exited with {code}")

    def test(self, frames, residual, rounds=1, **kw):
        w, h, ow, oh = self.dims
        assert frames.shape == (8, h, w, 4) and residual.shape == (oh, ow)
        assert residual.dtype == np.uint8
        controls = header(self.dims, rounds=rounds, **kw)
        self.proc.stdin.write(controls)
        self.proc.stdin.write(packed(frames, self.fmt).tobytes())
        self.proc.stdin.write(residual.tobytes())
        self.proc.stdin.flush()
        cells = ((w + 1) // 2) * ((h + 1) // 2)
        pixels = ow * oh
        bpp = 8 if self.fmt == "half" else 4
        timings = np.frombuffer(self.proc.stdout.read(rounds * 16), dtype="<f8").reshape(rounds, 2)
        reply = self.proc.stdout.read(2 * (cells + 1 + pixels) * bpp)
        data = unpacked(reply, self.fmt).reshape(2, cells + 1 + pixels, 4)
        motion = data[:, :cells].reshape(2, (h + 1) // 2, (w + 1) // 2, 4)
        gate = data[:, cells]
        outputs = data[:, cells + 1:].reshape(2, oh, ow, 4)
        return motion, gate, outputs, timings


def check_motion(frames, fmt, actual):
    """Independent 2x2 summary. Source and target format conversion happen on both sides."""
    _, h, w, _ = frames.shape
    values = unpacked(packed(frames, fmt).tobytes(), fmt).reshape(frames.shape)
    f = values[..., :3].astype(np.float32)
    # Pad the last cell exactly as CLAMP_TO_EDGE does for odd inputs.
    f = np.pad(f, ((0, 0), (0, h % 2), (0, w % 2), (0, 0)), mode="edge")
    f = f.reshape(8, (h + 1) // 2, 2, (w + 1) // 2, 2, 3)
    same = np.abs(f[:4] - f[4:]).max(axis=(0, 2, 4, 5))
    cross = np.abs(f[0] - f[1:4]).max(axis=(0, 2, 4, 5))
    peak = f[0].max(axis=(1, 3))
    contrast = (peak - f[0].min(axis=(1, 3))).max(axis=-1)
    brightness = peak.max(axis=-1)
    if fmt == "rgb10":
        brightness = brightness / 341  # Two-bit alpha.
    ref = np.stack([same, cross, contrast, brightness], axis=-1)
    if fmt == "half":
        # Render targets may round half-floats differently. A/B bytes must still agree.
        ref = ref.astype("<f2")
        valid = np.abs(ref.astype("f") - actual) <= np.spacing(ref)
    elif fmt == "rgb10":
        # Alpha conversion varies across drivers. Accept either adjacent code there.
        valid = (ref == actual)
        valid[..., 3] = np.abs(ref[..., 3] - actual[..., 3]) < 1
    else:
        valid = ref == actual
    if not np.all(valid):
        y, x, c = np.argwhere(~valid)[0]
        raise ValueError(f"motion ({x}, {y}) channel {c} was {actual[y, x, c]}, expected {ref[y, x, c]}")


def check_halo(frames, output):
    """State tint on flat gray isolates the four axial neighbors of a motion cell."""
    _, h, w, _ = frames.shape
    oh, ow = output.shape[:2]
    hits = np.zeros(((h + 1) // 2, (w + 1) // 2), bool)
    y, x = np.where(frames[0, ..., 0] != frames[4, ..., 0])
    hits[y // 2, x // 2] = True
    dilated = hits.copy()
    dilated[:, 1:] |= hits[:, :-1]
    dilated[:, :-1] |= hits[:, 1:]
    dilated[1:] |= hits[:-1]
    dilated[:-1] |= hits[1:]
    # round() may choose either source texel at exact half-pixel ties.
    u, v = (np.arange(ow) + .5) * w / ow, (np.arange(oh) + .5) * h / oh
    valid = (np.abs(u - np.rint(u)) > 1e-5) & (np.abs(v - np.rint(v)) > 1e-5)[:, None]
    expected = dilated[v.astype(int)[:, None] // 2, u.astype(int) // 2]
    moving = output[..., 0] > output[..., 1]
    resting = output[..., 0] < output[..., 1]
    if not np.all(np.where(expected, moving, resting)[valid]):
        raise ValueError("incorrect motion dilation or state tint")


def cases(w, h, ow, oh, fmt):
    rng = np.random.default_rng(5043)
    noise = rng.integers(0, 256, size=(8, h, w, 4), dtype=np.uint8)
    noise[..., 3] = 255
    res = rng.integers(5, 252, size=(oh, ow), dtype=np.uint8)
    still = noise.copy()
    still[:] = noise[0]
    repeat = noise.copy()
    repeat[4:] = repeat[:4]
    yield "uniform", np.full_like(still, 64), np.full_like(res, 128), {}
    yield "stationary", still, res, {}
    yield "unlocked", noise, res, dict(locked=False)
    yield "pan", noise, res, {}
    yield "camera_disabled", noise, res, dict(cam=(2, 2.1))
    yield "repeat_phase", repeat, res, {}
    # A fixed center next to a phase-responsive line tests the distinction between
    # screen-space content and the space surrounding subpixel geometry.
    y, x = np.ogrid[:h, :w]
    line = np.full_like(still, 255)
    for k in range(4):
        jx, jy = RGSS[k]
        hit = (16 * x - jx + 2 * (16 * y - jy)) % 239 < 17
        line[k, ..., :3] = np.where(hit[..., None], [31, 22, 13], [174, 190, 216])
    line[4:] = line[:4]
    line[:, h // 2, w // 3 : 2 * w // 3, :3] = [249, 243, 235]
    for phase in range(4):
        yield f"thin{phase}", line[(phase - np.arange(8)) % 4], res, dict(phase=phase)
    gray = np.full_like(still, 255)
    gray[:, ..., :3] = np.array([32, 130, 90, 220] * 2)[:, None, None, None]
    gray[4, [0, 0, h // 2, -1, -1], [0, -1, w // 2, 0, -1], :3] = 255
    yield "halo", gray, res, dict(cam=(2, 2.1), mode=3, side=0)
    for channel in range(4):
        # A trailing edge may affect any one of the four same-phase differences.
        trail = repeat.copy()
        trail[4+channel] = noise[4+channel]
        yield f"trail{channel}", trail, res, dict(phase=channel, cam=(2, 2.1))
    varied = noise.copy()
    varied[:, :, :w//2] = repeat[:, :, :w//2]
    varied[:, :h//2, 1::2] = still[:, :h//2, 1::2]
    yield "partial", varied, res, dict(mode=2, pattern=GRID, side=4)
    yield "statemap", varied, res, dict(mode=3, phase=3, sign=-1)
    yield "no_grid", varied, res, dict(side=0, pattern=GRID, phase=2)
    for level, threshold in enumerate((.001, .004, .008, .012, .04)):
        # Small RGB steps across the smoothstep and sharp gate boundaries.
        step = 1 if fmt in ("rgba", "bgra") else .25
        low = rng.integers(16, 192, size=(1, h, w, 4), dtype=np.uint8).astype(np.float32)
        delta = rng.integers(0, int(10 / step), size=(4, h, w, 4), dtype=np.uint8)
        for key, scale in enumerate((.5, 1.25, 2.0, 4.0)):
            f = np.tile(low, (8, 1, 1, 1))
            f[:4] += delta * (step * scale)
            f[4:] = f[:4]
            f[:, :, ::4] = low[:, :, ::4]
            f[:, 1::2, 3::4] = noise[:, 1::2, 3::4]
            f[..., 3] = 255
            yield f"edge{level}_{key}", f, res, dict(threshold=threshold, mode=1 + key % 3, phase=key)


def rolling_cases(w, h, ow, oh, fmt):
    """Compare eight full inputs to the prior map carried between actual submissions."""
    rng = np.random.default_rng(816329)
    cycle = rng.integers(8, 247, (4, h, w, 4), dtype="u1")
    raw = cycle[np.arange(75) % 4].copy()
    raw[:, :h//3] = raw[0, :h//3]
    middle = raw[:, h//3:2*h//3]
    middle += rng.integers(0, 7, middle.shape, dtype="u1")
    raw[11:15, 0, 0, 0] = 0
    raw[25:30, -1, -1, 1] = 254
    moving = raw[30:45, 3:-3, :w//2]
    moving[:] = rng.integers(0, 256, moving.shape, dtype="u1")
    raw[57:73, h//3, ::2, 0] = np.arange(57, 73)[:, None] * 3
    # Force unlocks, an intentional repeat and a skipped range.
    steps = [*range(7, 35), 34, *range(35, 39), *range(44, 75)]
    prior = None
    for i, frame in enumerate(steps):
        locked = i not in (11, 16, 40, 41)
        window = frame - np.arange(8)
        src = raw[window]
        if fmt == "half":
            drift = window[:, None, None, None] * .1038
            src = np.clip(src + drift, 0., 255.).astype("f")
        linked = prior is not None and locked and frame == prior + 1
        prior = frame if locked else None
        res = rng.integers(0, 225, (oh, ow), dtype="u1")
        yield f"walk{i}", src, res, dict(
            side=(0, 3, 4)[i % 3], phase=frame, locked=locked,
            cam=(.22, .38) if i % 2 else (2, 2.1),
            link=linked, cold=locked and not linked)


def camera_support(dims, motion, fmt, threshold):
    """Only phase-stable, high-contrast cells may change on the fast path."""
    w, h, ow, oh = dims
    scale = {"rgba": 255, "bgra": 255, "rgb10": 1023, "half": 1}[fmt]
    r, g, b = (motion[..., :3].astype("f8") / scale).transpose(2, 0, 1)
    support = (b - 2 * g - r >= .10 - 1.e-5) & (g >= 1.25 * max(threshold, .001) - 1.e-5)
    padded = np.pad(b, 1, mode="edge")
    surround = np.minimum.reduce([padded[1:-1, :-2], padded[1:-1, 2:],
                                  padded[:-2, 1:-1], padded[2:, 1:-1]])
    support &= (np.maximum(g, r) <= .07 + 1.e-5) & (surround <= .17 + 1.e-5)
    # round() may select either adjacent pixel on a tie.
    x = (np.arange(ow) + .5) * w / ow
    y = (np.arange(oh) + .5) * h / oh
    return np.logical_or.reduce([
        support[(y + dy).astype(int)[:, None] // 2, (x + dx).astype(int) // 2]
        for dy in (-1.e-5, 1.e-5) for dx in (-1.e-5, 1.e-5)])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("exe", type=Path)
    ap.add_argument("control", type=Path)
    ap.add_argument("variant", type=Path)
    ap.add_argument("--gpu", type=int, default=0)
    ap.add_argument("--format", choices=FORMATS, action="append")
    path = ap.add_mutually_exclusive_group()
    path.add_argument("--detail", action="store_true", help="check intentional temporal changes")
    path.add_argument("--spatial", action="store_true", help="force all cases through the unlocked path")
    path.add_argument("--rolling", action="store_true", help="exercise real consecutive motion banks")
    opts = ap.parse_args()
    count = pixels = failed = 0
    changed = camera_changed = 0
    for fmt in opts.format or FORMATS:
        for dims in ((64, 48, 96, 72), (63, 49, 126, 98)):
            samples = cases(*dims, fmt)
            if opts.rolling:
                samples = chain(samples, rolling_cases(*dims, fmt))
            with Replay(opts.exe, opts.gpu, dims, fmt, opts.control, opts.variant,
                        rolling=opts.rolling) as runner:
                phases = []
                for label, frames, res, kw in samples:
                    if opts.spatial:
                        kw["locked"] = False
                    motion, gate, out, _ = runner.test(frames, res, **kw)
                    if kw.get("locked", True):
                        check_motion(frames, fmt, motion[1])
                    if not opts.spatial and label == "halo":
                        check_halo(frames, out[1])
                    if label in ("halo", "uniform", "camera_disabled") and gate[1, 0] != 0:
                        raise ValueError(f"{label} camera gate is active")
                    if not opts.spatial and label == "pan" and gate[1, 0] == 0:
                        raise ValueError("camera gate did not trigger")
                    count += 1
                    pixels += dims[2] * dims[3]
                    exact = (motion, gate, out)
                    if opts.detail:
                        if label.startswith("thin"):
                            phases.append(out[..., :3].astype("f"))
                        camera = gate[1, 0] >= .995 * {"rgba": 255, "bgra": 255, "rgb10": 1023, "half": 1}[fmt]
                        eligible = kw.get("locked", True) and label not in ("unlocked", "uniform", "stationary", "halo")
                        if eligible and camera:
                            support = camera_support(dims, motion[1], fmt, kw.get("threshold", .008))
                            exact = (motion, gate, out[:, ~support])
                            camera_changed += int(np.count_nonzero(out[0] != out[1]))
                        elif eligible:
                            exact = (motion, gate)
                            changed += int(np.count_nonzero(out[0] != out[1]))
                        if eligible and kw.get("mode") == 2:
                            exact += (out[:, :, :dims[2] // 2 - 2],)
                    if any(pair[0].tobytes() != pair[1].tobytes() for pair in exact):
                        err = np.abs(out[0].astype("f") - out[1].astype("f"))
                        print(fmt, dims, label, "motion", np.count_nonzero(motion[0] != motion[1]),
                              "different output channels", np.count_nonzero(err),
                              "maximum", err.max(), "gate", gate.tolist())
                        failed += 1
                if opts.detail:
                    # Include the return from the final phase to phase zero.
                    delta = np.asarray(phases) - np.roll(phases, 1, axis=0)
                    energy = np.mean(delta * delta, axis=(0, 2, 3, 4), dtype=np.float64)
                    if not energy[1] < energy[0]:
                        raise ValueError(f"{fmt} {dims} line is no steadier with detail enabled")
    if opts.detail:
        print(f"{changed:,} changed channels in cases allowing temporal reconstruction")
        print(f"{camera_changed:,} changed channels on eligible camera cells")
    outcome = "invariant failures" if opts.detail else "mismatches"
    print(f"{count} cases, {pixels:,} pixels, {failed} {outcome}")
    if failed:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
