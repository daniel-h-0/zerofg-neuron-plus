"""Build the independent, stationary four-phase corpus from procedural scenes."""

import argparse
import hashlib
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import torch
from camera_samples import JITTER

SCENES = 120
TRAIN = 96
P = 12
N = 240
MODES = 7
SEED = 733819


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def render(i, program):
    """Direct samples, 2 by 2 coverage and a centred 36-sample target."""
    import pairs

    if not 0 <= i < SCENES:
        raise ValueError("unknown training scene")
    seed = 117731 + 233 * i
    random = np.random.default_rng(seed)
    scene = ["town", "mix", "scrub", "forest"][i % 4]
    ow, oh = (960, 540) if i % 5 else (1280, 720)
    ratio = [
        2.0,
        1.5,
        random.uniform(1.6, 1.94),
        random.uniform(2.0, 3.1),
        random.uniform(1.05, 1.49),
        random.uniform(1.3, 2.5),
        random.uniform(1.08, 2.1),
    ][(i * 3) % 7]
    w, h = round(ow / ratio), round(oh / ratio)
    if i % 11 == 9:
        h = min(oh, round(h * random.uniform(0.71, 1.35)))
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        tex = tmp / "tex"
        tex.mkdir()
        subprocess.run(
            [
                sys.executable,
                "-c",
                pairs.PATCH,
                str(seed),
                str(pairs.TEXTURES),
                str(tex),
            ],
            cwd=tmp,
            stdout=subprocess.DEVNULL,
            check=True,
        )

        def picture(mode, s=1, frames=4):
            subprocess.run(
                [
                    program,
                    tex,
                    tmp,
                    scene,
                    "rest",
                    str(frames),
                    f"in={w * s}x{h * s}",
                    f"out={ow}x{oh}",
                    f"pattern={mode}",
                    f"seed={seed}",
                    f"truth={int(mode == 'off')}",
                    "wind=0",
                    "spp=36",
                    "snapshot=1",
                ],
                cwd=tmp,
                stdout=subprocess.DEVNULL,
                check=True,
            )
            pix = np.fromfile(tmp / "in.rgba", "u1").reshape(frames, s * h, s * w, 4)[
                ..., :3
            ]
            if mode == "off":
                return np.fromfile(tmp / "truth.rgba", "u1").reshape(oh, ow, 4)[..., :3]
            np.testing.assert_array_equal(
                np.loadtxt(tmp / "labels.txt")[:, 2:], JITTER * s
            )
            if s == 2:
                pix = (
                    (pix.astype("u2").reshape(4, h, s, w, s, 3).sum((2, 4)) + 2) // 4
                ).astype("u1")
            return pix

        truth = picture("off", 1, 1)
        raw = picture("rgss")
        aa = picture("rgss2", 2)
    return seed, raw, aa, truth


def broadcast(v):
    return v.reshape(-1, 1, 1, 1, 1)


def patches(seed, raw, aa, truth, *, count=N, device="cuda"):
    """Return seven sets of registered patches for one seed.

    The 15 channels are four bilinear lumas, four placed lumas, four
    placement weights, input area per output pixel, relative target and
    absolute target. Subtract the bilinear mean before the FP16 conversion.
    """
    h, w = raw.shape[1:3]
    oh, ow = truth.shape[:2]
    if (
        raw.shape != (4, h, w, 3)
        or aa.shape != raw.shape
        or truth.shape != (oh, ow, 3)
        or min(h, w) < 24
        or min(ow, oh) <= 20 + P
        or count < 1
        or max(w / ow, h / oh) > 1
        or min(w / ow, h / oh) < 0.25
    ):
        raise ValueError(
            "expected four raw and four covered RGB pictures at 1 to 4 times enlargement"
        )
    s = h / oh * w / ow
    gen = torch.Generator(device=device).manual_seed(SEED * 1000000 + seed)
    n = MODES * count

    def tensor(u):
        return torch.as_tensor(u, device=device, dtype=torch.float32)

    def grey(img):
        return tensor(img) @ tensor([0.25, 0.5, 0.25])

    raw = grey(raw)
    aa = grey(aa)
    truth = grey(truth)
    blur = (
        aa * 4 + aa.roll(1, -1) + aa.roll(-1, -1) + aa.roll(-1, -2) + aa.roll(1, -2)
    ) / 8.0

    # Raw, coverage, low contrast, noisy textures, noisy planes,
    # phase-dependent shading and faint periodic textures.
    def rnd(*shape):
        return torch.rand(*shape, generator=gen, device=device)

    def normal(*shape):
        return torch.randn(*shape, generator=gen, device=device)

    mode = torch.arange(MODES, device=device).repeat_interleave(count)
    x = torch.randint(10, ow - 10 - P, (n,), generator=gen, device=device)[
        :, None, None
    ] + torch.arange(P, device=device)
    y = (
        torch.randint(10, oh - 10 - P, (n,), generator=gen, device=device)[
            :, None, None
        ]
        + torch.arange(P, device=device)[:, None]
    )
    target = truth[y, x]
    # Use the same sample centres and normalized 2-D weights as placed() in jsr_acc.
    j = tensor(JITTER)
    u = (x[:, None] + 0.5) * (w / ow) - 0.5 + j[None, :, None, None, 0]
    v = (y[:, None] + 0.5) * (h / oh) - 0.5 + j[None, :, None, None, 1]
    i = u.floor().long()
    r = v.floor().long()
    g = torch.arange(4, device=device)[None, :, None, None]

    def weight(p):
        return p.pow(4).lerp(p.square(), 0.10 + 0.79 * s)

    def loc(t):
        d = weight(t)
        l = d + weight(1.0 - t)
        return d / l, l

    du = u - i
    dv = v - r
    tx, lx = loc(du)
    ty, ly = loc(dv)
    strength = lx * ly
    k = strength / strength.sum(1, keepdim=True)
    ix = i[:, :, :, :, None] + torch.tensor([0, 1, 0, 1], device=device)
    iy = r[:, :, :, :, None] + torch.tensor([0, 0, 1, 1], device=device)
    t = g[..., None]
    # Quantise after adding noise, so adjacent pixels use exactly the same source.
    low = torch.cat([raw, aa, blur])
    choice = torch.randint(0, 3, (n,), generator=gen, device=device)
    ch = broadcast(torch.where(mode < 3, mode, choice))
    taps = low[t + 4 * ch, iy, ix]
    source_x = (
        ix.float() + 0.5 - broadcast(j[:, 0].repeat(n)).reshape(n, 4, 1, 1, 1)
    ) * (ow / w) - 0.5
    source_y = (
        iy.float() + 0.5 - broadcast(j[:, 1].repeat(n)).reshape(n, 4, 1, 1, 1)
    ) * (oh / h) - 0.5
    cx = x[:, 0, 0] + P * 0.5
    cy = y[:, 0, 0] + P * 0.5
    # Smooth uncorrelated and weak structured surfaces.
    theta = rnd(n, 1, 1) * math.pi * 2
    ax = theta.cos()
    ay = theta.sin()
    slope = normal(n, 1, 1) * 1.6
    bias = 70.0 + 110.0 * rnd(n, 1, 1)
    phi = rnd(n, 1, 1) * math.pi * 2
    amp = torch.where(
        mode[:, None, None] == 6, 1.5 + 18.0 * rnd(n, 1, 1), 0.2 + 2.0 * rnd(n, 1, 1)
    )
    freq = torch.where(
        mode[:, None, None] == 6,
        0.036 + 0.28 * rnd(n, 1, 1),
        0.002 + 0.041 * rnd(n, 1, 1),
    )

    def waves(x1, y1, native=False):
        def expand(q):
            return broadcast(q) if not native else q.reshape(n, 1, 1)

        d = (x1 - expand(cx)) * expand(ax) + (y1 - expand(cy)) * expand(ay)
        c = (y1 - expand(cy)) * expand(ax) - (x1 - expand(cx)) * expand(ay)
        v = expand(amp) * torch.sin(2.0 * math.pi * expand(freq) * d + expand(phi))
        w = (
            0.55
            * expand(amp)
            * torch.sin(2.0 * math.pi * expand(freq * 0.72) * c + expand(phi * 0.8))
        )
        if native:
            v *= torch.sinc(freq * ax) * torch.sinc(freq * ay)
            w *= torch.sinc(freq * 0.72 * ax) * torch.sinc(freq * 0.72 * ay)
        return expand(bias) + expand(slope) * c + v + w

    synth = mode >= 4
    taps = torch.where(broadcast(synth), waves(source_x, source_y), taps)
    target = torch.where(synth[:, None, None], waves(x, y, True), target)
    # Subdued materials add coverage of weak, genuine detail.
    scale = torch.where(mode == 2, 0.12 + 0.85 * rnd(n), 1.0)
    predmean = target.mean((1, 2))
    target = (target - predmean[:, None, None]) * scale[:, None, None] + predmean[
        :, None, None
    ]
    taps = (taps - broadcast(predmean)) * broadcast(scale) + broadcast(predmean)
    flicker = torch.where(mode == 5, 3.0 + rnd(n) * 16.0, 0.0)
    illum = normal(n, 4)
    illum = (illum - illum.mean(1, keepdim=True)) / illum.std(
        1, keepdim=True
    ).clamp_min(0.12)
    taps += broadcast(flicker) * illum[:, :, None, None, None]
    grain = torch.where(
        (mode == 4) | (mode == 3),
        0.5 + 4.7 * rnd(n),
        torch.where(mode == 5, 0.2 + 1.7 * rnd(n), 0.0),
    )
    # Independent pixel noise. Use one random table per patch and phase.
    noise = normal(n, 4, 20, 20)
    taps = (
        taps
        + broadcast(grain)
        * noise[
            torch.arange(n, device=device)[:, None, None, None, None],
            t,
            iy % 20,
            ix % 20,
        ]
    ).clamp(0.0, 255.0)
    taps = torch.where(broadcast(mode >= 2), taps.round(), taps)

    def sample(dx, dy):
        dx, dy = (dx * 256).round() / 256, (dy * 256).round() / 256
        return (
            taps[..., 0]
            .lerp(taps[..., 1], dx)
            .lerp(taps[..., 2].lerp(taps[..., 3], dx), dy)
        )

    linear = sample(du, dv)
    placed = sample(tx, ty)
    # Centre locally before storing FP16. Avoid quantisation of the DC term.
    dc = linear.mean(1, keepdim=True)
    fields = torch.cat(
        (
            linear - dc,
            placed - dc,
            k,
            torch.full_like(dc, s),
            target[:, None] - dc,
            target[:, None],
        ),
        1,
    )
    return fields.permute(0, 2, 3, 1).contiguous().half().view(MODES, count, P, P, 15)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("renderer", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--device", default="cuda")
    parser.add_argument("--first", type=int, default=0)
    parser.add_argument("--end", type=int, default=SCENES)
    args = parser.parse_args()
    if not 0 <= args.first < args.end <= SCENES:
        parser.error("invalid scene range")
    torch.set_num_threads(1)
    program = args.renderer.resolve(strict=True)
    folder = args.directory
    folder.mkdir(exist_ok=True, parents=True)
    import pairs

    manifest = {
        "renderer": sha(program),
        "textures": sha(pairs.TEXTURES),
        "generator": sha(Path(__file__)),
        "device": args.device,
    }
    metadata = folder / "source.json"
    if metadata.exists() and json.loads(metadata.read_text()) != manifest:
        raise ValueError("use a fresh directory for different inputs")
    metadata.write_text(json.dumps(manifest, indent=2) + "\n")
    for i in range(args.first, args.end):
        target = folder / f"{i:03}.npy"
        seed, raw, aa, truth = render(i, program)
        x = patches(seed, raw, aa, truth, device=args.device)
        if not torch.isfinite(x).all():
            raise ValueError(f"invalid data for seed {seed}")
        with tempfile.NamedTemporaryFile(dir=folder, delete=False) as f:
            np.save(f, x.cpu().numpy())
        Path(f.name).replace(target)
        print(i, seed, sha(target), flush=True)


if __name__ == "__main__":
    main()
