"""Fit a continuous spatial model through the display taper, optionally matching a larger net."""

import argparse
import time
from dataclasses import dataclass
from itertools import accumulate
from pathlib import Path

import knots
import numpy as np
import qat
import torch
import train
from export import CROSS, RANGE
from fit import mapped
from htp import NPU5_SHAPE, NPU5_SPANS
from torch.nn import functional as F

from patches import OUTPUT, SOURCE

# Sampling mass, target sharpness per unit slider, paired loss weight, sharpness at zero.
SOURCES = {
    "bank": (0.115, 0.87, 0.89, 0.0),
    "smooth": (0.128, 1.29, 0.37, 0.054),
    "coverage": (0.49, 0.90, 0.92, 0.0),
    "scrub": (0.103, 0.49, 1.49, 0.0),
    "strokes": (0.034, 0.36, 0.2, 0.0),
    "materials": (0.130, 0.65, 0.20, 0.025),
}


@dataclass(frozen=True)
class Recipe:
    steps: int
    batch: int
    seed: int
    rate: float
    motion: float
    absolute: float
    high: float
    detail: float
    energy: float
    match: float
    resampled: float = 0.0
    refilter: float = 0.0
    clipped: bool = False
    # Weight of the phase bank, its pair loss and its sharpness at zero.
    phase: tuple[float, float, float] | None = None
    structure: float = 0.0
    recovery: float = 0.0

    def sources(self):
        if not self.resampled:
            return SOURCES
        c = 1 - self.refilter - self.resampled
        mix = {
            "bank": (0.145 * c, 0.87, 0.98, 0.0),
            "smooth": (0.105 * c, 1.29, 0.42, 0.039),
            "coverage": (0.50 * c, 0.90, 0.96, 0.0),
            "scrub": (0.11 * c, 0.59, 1.37, 0.0),
            "strokes": (0.06 * c, 0.43, 0.30, 0.0),
            "materials": (0.08 * c, 0.69, 0.29, 0.017),
            "resampled": (self.resampled, 0.91, 0.76, 0.0),
            "refilter": (self.refilter, 0.75, 0.72, 0.0),
        }
        if self.phase:
            mass, motion, offset = self.phase
            mix = {name: (p * (1 - mass), *settings) for name, (p, *settings) in mix.items()}
            mix["reexpose"] = (mass, 0.71, motion, offset)
        return mix


RECIPES = {
    "teacher": Recipe(79500, 24, 39141, 0.00135, 1.72, 0.056, 0.32, 0.93, 0.010, 0.0),
    "npu": Recipe(61000, 22, 44139, 0.00132, 1.63, 0.053, 0.28, 0.99, 0.015, 3.3),
    "gpu": Recipe(50000, 32, 997, 0.00172, 1.75, 0.059, 0.23, 0.87, 0.009, 2.7),
    "gpu3": Recipe(62000, 30, 2883, 0.00163, 1.93, 0.057, 0.28, 0.73, 0.011, 2.15),
    "gpu-structure": Recipe(
        32720, 30, 37329, 0.00102, 2.51, 0.057, 0.28, 0.73, 0.011, 1.44,
        0.029, 0.065, clipped=True, phase=(0.186, 0.85, 0.009), structure=0.0052, recovery=0.47
    ),
    "npu5": Recipe(54600, 22, 1933, 0.00117 * 1.04, 2.04, 0.062, 0.27, 0.83, 0.011, 1.47, 0.10, 0.125),
    "npu5-display": Recipe(
        28700, 22, 1938, 0.00117 * 0.62, 1.81, 0.062, 0.27, 0.84, 0.013, 1.89, 0.129, 0.236, clipped=True
    ),
    "npu5-structure": Recipe(
        24800, 22, 55728, 0.00095, 2.42, 0.062, 0.27, 0.84, 0.013, 0.69,
        0.03, 0.058, clipped=True, phase=(0.24, 0.81, 0.016), structure=0.0053, recovery=0.36
    ),
    "npu5-curve": Recipe(
        30960, 22, 77288, 0.00083, 2.65, 0.062, 0.27, 0.84, 0.013, 0.71,
        0.06, 0.06, clipped=True, phase=(0.15, 0.60, 0.027), structure=0.0046, recovery=0.48
    ),
}

def groups(folder, *, compact=False):
    """Each footprint in one file is a group of registered input pairs."""
    for path in sorted(folder.glob("*.npz")):
        src = mapped(path)
        for name, dtype in (("low", np.uint16), ("hi", np.uint16), ("pos", np.float32), ("q", np.float32)):
            if name not in src or src[name].dtype != dtype or src[name].ndim < 2:
                raise ValueError(f"Invalid {name} in {path}")
        count, samples = src["low"].shape[:2]
        expected = {
            "q": (count, 2),
            "low": (count, samples, 2, SOURCE, SOURCE),
            "pos": (count, samples, 2, 2),
            "hi": (count, samples, OUTPUT + 6, OUTPUT + 6),
        }
        if not samples or any(src[k].shape != shape for k, shape in expected.items()):
            raise ValueError(f"Invalid group dimensions in {path}")
        for i, (qx, qy) in enumerate(src["q"]):
            if not (0 < qx <= 1 and 0 < qy <= 1):
                raise ValueError(f"Bad footprint in {path}")
            low, target, pos = (src[k][i].reshape(samples, -1) for k in ("low", "hi", "pos"))
            if not np.isfinite(pos).all():
                raise ValueError(f"Non-finite pair in {path}")
            if compact:
                # Keep the source codes and all four float32 coordinates. Use
                # signed words for index_select and reinterpret only after the draw.
                words = np.ascontiguousarray(pos).view("u2")
                packed = np.concatenate((low, target, words), -1).view("i2")
            else:
                packed = np.concatenate((low.astype("f4") / 65535, target.astype("f4") / 65535, pos), -1)
            yield qx, qy, packed


class Pairs:
    """Choose a source, a footprint within it, then pairs at that footprint.

    Keep the tensors on one device between steps. Each minibatch shares one
    set of folded filters even when the scale and slider vary between steps.
    """

    def __init__(self, root, batch, device, sources=SOURCES, *, compact=False):
        self.batch_size = batch
        samples, ranges, weights = [], [], []
        first = 0
        for name, (mass, strength, motion, offset) in sources.items():
            before = len(ranges)
            for qx, qy, pairs in groups(root / name, compact=compact):
                ranges.append([first, len(pairs), qx, qy, strength, motion, offset])
                samples.append(pairs)
                first += len(pairs)
            count = len(ranges) - before
            if count:
                weights.extend([mass / count] * count)
        if not samples or first >= 2**24:
            raise ValueError("Expected 1 to 16777215 pairs for float32 sample indices")
        self.frames = torch.from_numpy(np.concatenate(samples)).to(device)
        self.codes = None
        if compact:
            # Match the original NumPy rounding even on a GPU which uses
            # reciprocal multiplication for division by a scalar.
            self.codes = torch.from_numpy(np.arange(65536, dtype="f4") / 65535).to(device)
        self.groups = torch.tensor(ranges, device=device, dtype=torch.float32)
        self.cdf = torch.tensor(list(accumulate(weights)), device=device) / sum(weights)
        self.axis = torch.arange(OUTPUT, device=device)
        self.radius = torch.arange(-3, 4, device=device)
        self.neighbors = torch.tensor([[0, 0], [-1, 0], [1, 0], [0, -1], [0, 1]], device=device) * (
            2 / SOURCE
        )
        kernel = torch.tensor([1.0, 2.0, 1.0], device=device)
        self.filter = (kernel[:, None] * kernel)[None, None] / 16

    def blur(self, value):
        return F.conv2d(value[:, None], self.filter)[:, 0]

    def rows(self, indices):
        selected = self.frames.index_select(0, indices)
        if self.codes is None:
            return selected
        pixels = self.codes[selected[:, :-8].int() & 65535]
        positions = selected[:, -8:].view(torch.float32)
        return torch.cat((pixels, positions), 1)

    def sample(self):
        n = self.batch_size

        def rand(*shape):
            return torch.rand(shape, device=self.frames.device)

        index = (self.cdf < rand()).sum().view(1).clamp_max(len(self.cdf) - 1)
        start, count, qx, qy, strength, motion, offset = self.groups.index_select(0, index)[0]
        # Select rows from just this group, with replacement.
        rows = self.rows(start.long() + (rand(n) * count).long())
        low, high, pos = rows.split([2 * SOURCE**2, (OUTPUT + 6) ** 2, 4], dim=1)
        low = low.reshape(n, 2, SOURCE, SOURCE)
        high = high.reshape(n, OUTPUT + 6, OUTPUT + 6)
        pos = pos.reshape(n, 2, 2)
        px = pos[..., 0, None] + self.axis * qx
        py = pos[..., 1, None] + self.axis * qy
        # All transforms apply to both observations of the same surface.
        fx, fy, transpose = rand(3) > 0.5
        low = torch.where(fx, low.flip(-1), low)
        high = torch.where(fx, high.flip(-1), high)
        px = torch.where(fx, SOURCE - 1 - px.flip(-1), px)
        low = torch.where(fy, low.flip(-2), low)
        high = torch.where(fy, high.flip(-2), high)
        py = torch.where(fy, SOURCE - 1 - py.flip(-1), py)
        low = torch.where(transpose, low.mT, low)
        high = torch.where(transpose, high.mT, high)
        px, py = torch.where(transpose, py, px), torch.where(transpose, px, py)
        qx, qy = torch.where(transpose, qy, qx), torch.where(transpose, qx, qy)
        gain = 0.55 + 0.45 * rand(n, 1, 1)
        bias = (1.0 - gain) * rand(n, 1, 1)
        flip = rand(n, 1, 1) < 0.4
        gain = torch.where(flip, -gain, gain)
        bias = torch.where(flip, 1 - bias, bias)
        low = low * gain[:, None] + bias[:, None]
        high = high * gain + bias

        slider = torch.where(rand() < 0.55, rand() ** 1.36, 0.0)
        level = slider * ((1.0 - torch.minimum(qx, qy)) * 10).clamp(0, 1)
        target = sharpen(high, qx * qy, self.radius, strength * level + offset)
        return (
            low.flatten(0, 1),
            target.repeat_interleave(2, 0),
            px.flatten(0, 1),
            py.flatten(0, 1),
            qx.clamp_min(0.25),
            qy.clamp_min(0.25),
            level,
            motion,
        )


def sharpen(high, area, radius, amount):
    mid = high[:, 3:-3, 3:-3]
    kernel = torch.softmax(-0.5 * radius.square() * (area / 0.36), 0)
    smooth = F.conv2d(high[:, None], (kernel[:, None] * kernel)[None, None])[:, 0]
    nearby = high[:, None, 2:-2, 2:-2]
    upper = F.max_pool2d(nearby, 3, 1)[:, 0]
    lower = -F.max_pool2d(-nearby, 3, 1)[:, 0]
    pad = 0.15 * (upper - lower)
    target = mid + amount * 1.15 * (mid - smooth)
    return target.clamp(lower - pad, upper + pad).clamp(0, 1)


def correction(model, y, px, py, qx, qy, level, spans=None):
    terms = torch.stack((1 + level * 0, 1 - qx * qx, 1 - qy * qy, level))
    step = float(RANGE) / 127
    if spans:
        z = qat.project(model, y, terms, spans, zero_hidden=model.shape == NPU5_SHAPE)
        z = qat.rounding(z / step).clamp(-128, 127) * step
    else:
        z = knots.project(model, y, terms)
        byte = torch.floor(z / step + 0.5).clamp(-127, 127)
        z = z + (byte * step - z).detach()
    return knots.interpolate(knots.taper(z, qx, qy), px, py)


def structure_error(predicted, truth, kernel, factor):
    """Compare local variations, giving a low-contrast patch a voice too."""
    def variance(x):
        def average(t):
            return F.avg_pool2d(t[:, None], kernel, stride=3)

        return (average(x * x) - average(x).square()).clamp_min(0.0)

    energy = variance(predicted) + variance(truth)
    return (variance(predicted - truth) / (energy + (0.03 * factor) ** 2)).mean()


def objective(net, teacher, data, recipe, spans):
    low, truth, px, py, qx, qy, level, motion = data.sample()
    factor = 1.0
    if spans:
        # Share contrast and exposure between the views in each pair.
        depth, rate, floor = (1.12, 0.40, 0.155) if recipe.clipped else (0.99, 0.36, 0.24)
        contrast = 10 ** (
            -torch.rand((), device=low.device) * depth * (torch.rand((), device=low.device) < rate)
        )
        bias = (1.0 - contrast) * torch.rand((), device=low.device)
        low = (low * contrast + bias).mul(255.0).round().div(255.0)
        truth = truth * contrast + bias
        factor = contrast.clamp_min(floor)
    base = knots.base(low, px, py, offsets=data.neighbors)
    delta = correction(net, low, px, py, qx, qy, level, spans)
    reconstructed = knots.base(low, px, py, delta, offsets=data.neighbors) if recipe.clipped else base + delta
    error = (reconstructed - truth) / factor
    base_error = (base - truth) / factor
    high = error[:, 1:-1, 1:-1] - data.blur(error)
    signal = (truth[:, 1:-1, 1:-1] - data.blur(truth)) / factor
    drift = data.blur(error[::2] - error[1::2])
    initial = data.blur(base_error[::2] - base_error[1::2])
    # Only pay for recovered contrast when it lines up with reference detail.
    energy = signal.square().mean((-1, -2), keepdim=True)
    weight = (0.022 / (0.012 + energy.sqrt())).clamp(0.4, 1.36)
    if recipe.clipped:
        weight = (0.024 / (0.009 + energy.sqrt())).clamp(0.42, 1.95)
    aligned = signal * (signal + high)
    shortfall = (1.0 - aligned.mean((-1, -2), keepdim=True) / (0.88 * energy + 1e-6)).clamp(0, 1).detach()
    loss = ((error.square() + recipe.absolute * error.abs()) * weight).mean()
    if recipe.clipped:
        loss += 0.095 * motion * (high[::2] - high[1::2]).square().mean()
    loss += motion * (recipe.motion * drift.square() + 0.034 * drift.abs()).mean()
    loss += (
        (
            recipe.high * high.square()
            + 0.023 * high.abs()
            - recipe.detail * (0.34 + shortfall) * high * signal
        )
        * weight
    ).mean()
    missing = (high + signal).abs() - signal.abs()
    loss += recipe.energy * F.avg_pool2d(missing[:, None], 6, stride=6).abs().mean()
    if recipe.structure:
        # Favour structure most when there are fewer source samples. Pay
        # for extra high-frequency contrast only along the true signal.
        footprint = (1.0 - qx * qy).clamp(0.0, 1.0)
        local = 0.58 * structure_error(reconstructed, truth, 4, factor)
        local += 0.42 * structure_error(reconstructed, truth, 8, factor)
        loss += recipe.structure * (0.4 + 0.9 * footprint) * local
        loss -= recipe.recovery * footprint * ((0.34 + shortfall) * high * signal * weight).mean()
    if teacher is not None:
        # Both branches see the very same jitter, exposure, scale and slider.
        with torch.no_grad():
            teacher_spans = NPU5_SPANS if teacher.shape == NPU5_SHAPE else None
            ideal = correction(teacher, low, px, py, qx, qy, level, teacher_spans)
        prior = (delta - ideal) / factor
        penalty = prior.square() + 0.008 * prior.abs() if recipe.clipped else prior.square()
        loss += recipe.match * (penalty * weight).mean()
    return loss, torch.stack(
        [
            error.square().mean(),
            base_error.square().mean(),
            drift.square().mean(),
            initial.square().mean(),
            aligned.mean(),
            energy.mean(),
        ]
    )


def initialize_gpu(source):
    """Retain the fitted filters while allowing more independent features."""
    if str(source["shape"]) != "4x32,1x8,b4":
        raise ValueError("Expected the first continuous 4x32,1x8,b4 checkpoint")
    rng = np.random.default_rng(6592)
    w = source["w.0"].astype("f8")
    w -= w.mean((-2, -1), keepdims=True)
    extra = rng.integers(0, 32, size=16)
    added = w[:, extra] + rng.normal(0, 0.052, (4, 16, 1, 4, 4))
    mix = np.pad(source["w.1"], [(0, 0), (0, 8), (0, 16), (0, 0), (0, 0)])
    mix[:, 8:] = rng.normal(0, 0.14, (4, 8, 48, 1, 1))
    return {
        "shape": "4x48,1x16,b4",
        "w.0": np.concatenate((w, added), axis=1).astype("f4"),
        "slope.0": np.r_[source["slope.0"], source["slope.0"][extra]],
        "w.1": mix,
        "slope.1": np.r_[source["slope.1"], np.full(8, 0.32)].astype("f4"),
        "last": np.pad(source["last"], [(0, 0), (0, 0), (0, 8)]),
    }


def deepen_gpu(source):
    """Add a nearly linear pointwise layer without changing the input footprint."""
    if str(source["shape"]) != "4x48,1x16,b4":
        raise ValueError("Expected the wide two-layer GPU checkpoint")
    weights = np.zeros((4, 16, 16, 1, 1), dtype="f4")
    weights[0, :, :, 0, 0] = np.eye(16)
    return {
        **source,
        "shape": "4x48,1x16,1x16,b4",
        "w.2": weights,
        "slope.2": np.full(16, 0.93, dtype="f4"),
    }


def extend_scale(source):
    """Add two scale coefficients without changing the initial prediction."""
    result = dict(source)
    for name in ("w.0", "w.1", "w.2", "last"):
        a = result[name]
        if len(a) != 4:
            raise ValueError("Expected a four-term checkpoint")
        result[name] = np.concatenate([a, np.zeros_like(a[:2])])
    return result


def extend_gpu(source):
    """Trade four channels for four outer samples. Start both extra terms at zero."""
    if str(source["shape"]) != "4x48,1x16,1x16,b4":
        raise ValueError("Expected the three-layer GPU checkpoint")
    result = extend_scale(source)
    result["shape"] = CROSS
    result["w.0"] = result["w.0"][:, :44]
    result["slope.0"] = result["slope.0"][:44]
    result["w.1"] = result["w.1"][:, :, :44]
    result["rim"] = np.zeros((6, 44, 4), dtype=np.float32)
    return result


def initialize_htp(source, depth):
    """Double the hidden width, zeroing all new inputs to existing filters."""
    if str(source["shape"]) != "3x16,3x16,3x16,b4":
        raise ValueError("Expected the first continuous three-layer 16-channel HTP checkpoint")
    rng = np.random.default_rng(1824)
    result = {"shape": "3x32," * depth + "b4", "last": np.pad(source["last"], [(0, 0), (0, 0), (0, 16)])}
    for i in range(depth):
        weights = np.zeros((4, 32, 32 if i else 1, 3, 3), dtype="f4")
        if i < 3:
            weights[:, :16, :16] = source[f"w.{i}"]
            weights[0, 16:] = rng.normal(0, 0.27 if i == 0 else 0.065, weights[0, 16:].shape)
            slope = np.r_[source[f"slope.{i}"], np.full(16, 0.21)]
        else:
            # Additional layers of the teacher start close to identity.
            weights[0] = rng.normal(0, 0.001, weights[0].shape)
            weights[0, :, :, 1, 1] += np.eye(32)
            slope = np.full(32, 0.99)
        result[f"w.{i}"] = weights
        result[f"slope.{i}"] = slope.astype("f4")
    return result


def widen_luma(source):
    """Expand the field of view and first layer only. Preserve the final two 16-channel outputs."""
    if str(source["shape"]) != "3x16,3x16,3x16,b4":
        raise ValueError("Expected the three-layer 16-channel HTP checkpoint")
    rng = np.random.default_rng(86222)
    w = source["w.0"].astype("f8")
    w -= w.mean((2, 3, 4), keepdims=True)
    first = np.zeros((4, 32, 1, 5, 5), "f4")
    first[:, :16, :, 1:4, 1:4] = w
    first += rng.normal(0, 0.00005, first.shape)
    first[0, 16:] = rng.normal(0, 0.61 / 5, first[0, 16:].shape)
    return {
        **source,
        "shape": NPU5_SHAPE,
        "w.0": first,
        "slope.0": np.append(source["slope.0"], np.full(16, 0.12)).astype("f4"),
        "w.1": np.pad(source["w.1"], [(0, 0), (0, 0), (0, 16), (0, 0), (0, 0)]),
    }


def load(data, device):
    model = train.Net(str(data["shape"]), scale_terms=len(data["last"]))
    if not all(np.isfinite(data[k]).all() for k in model.state_dict()):
        raise ValueError("Non-finite checkpoint")
    model.load_state_dict({k: torch.from_numpy(data[k]) for k in model.state_dict()})
    return model.to(device)


def fit(a):
    torch.set_num_threads(1)
    recipe = RECIPES[a.recipe]
    torch.manual_seed(recipe.seed)
    pairs = Pairs(a.data, a.batch or recipe.batch, a.device, recipe.sources(), compact=a.compact)
    with np.load(a.start) as source:
        if a.recipe == "gpu":
            initial = initialize_gpu(source)
        elif a.recipe == "gpu3":
            initial = deepen_gpu(source)
        elif a.recipe == "gpu-structure":
            initial = extend_gpu(source)
        elif a.recipe == "npu5":
            initial = widen_luma(source)
        elif a.recipe in ("npu5-display", "npu5-structure", "npu5-curve"):
            if str(source["shape"]) != NPU5_SHAPE:
                raise ValueError(f"Expected {NPU5_SHAPE}")
            initial = extend_scale(source) if a.recipe == "npu5-curve" else dict(source)
        else:
            initial = initialize_htp(source, 5 if a.recipe == "teacher" else 3)
    net = load(initial, a.device)
    spans = {
        "npu": (0.49, 0.39, 0.36),
        "npu5": (0.425, 0.296, 0.24),
        "npu5-display": NPU5_SPANS,
        "npu5-structure": NPU5_SPANS,
        "npu5-curve": NPU5_SPANS,
    }.get(a.recipe)
    teacher = None
    if a.teacher:
        with np.load(a.teacher) as source:
            required = "3x32," * 5 + "b4" if a.recipe in ("npu", "npu5") else "3x16," * 3 + "b4"
            if a.recipe == "gpu-structure":
                required = NPU5_SHAPE
            if str(source["shape"]) != required:
                raise ValueError(f"Expected teacher shape {required}")
            teacher = load(source, a.device).requires_grad_(False)
    cuda = a.device == "cuda"
    opt = torch.optim.AdamW(net.parameters(), lr=recipe.rate, fused=cuda, weight_decay=0.0001)

    def gradient():
        opt.zero_grad(set_to_none=True)
        loss, stats = objective(net, teacher, pairs, recipe, spans)
        (loss * 20).backward()
        return stats.detach()

    if cuda:
        # The captured work fills the same gradient buffers on every step.
        # Clipping, the changing learning rate and the optimizer stay outside.
        stream = torch.cuda.Stream()
        stream.wait_stream(torch.cuda.current_stream())
        with qat.training_activations(a.device, spans):
            with torch.cuda.stream(stream):
                for _ in range(4):
                    gradient()
            torch.cuda.current_stream().wait_stream(stream)
            graph = torch.cuda.CUDAGraph()
            with torch.cuda.graph(graph):
                stats = gradient()

    steps = a.steps or recipe.steps
    totals = torch.zeros(6, device=a.device)
    print(net.shape, len(pairs.frames), "pairs", a.device, flush=True)
    start = time.monotonic()
    for i in range(1, steps + 1):
        if cuda:
            graph.replay()
        else:
            stats = gradient()
        rate = recipe.rate * min(1, i / 115 + 0.1) * (0.5 + 0.5 * np.cos(np.pi * i / steps)) + 1e-5
        opt.param_groups[0]["lr"] = rate
        torch.nn.utils.clip_grad_norm_(net.parameters(), 0.5)
        opt.step()
        with torch.no_grad():
            net.last[0, 0].zero_()
        totals += stats
        if i % 1000 == 0 or i in (1, 50, steps):
            values = totals.cpu().numpy()
            if not np.isfinite(values).all():
                raise ValueError(f"Non-finite loss at step {i}")
            gains = (1 - np.sqrt(values[:4:2] / np.maximum(values[1:4:2], 1e-12))) * 100
            print(
                i,
                round(time.monotonic() - start, 2),
                *np.round(gains, 3),
                round(float(values[4] / max(values[5], 1e-12)), 4),
                flush=True,
            )
            totals.zero_()

    state = {k: v.detach().cpu().numpy() for k, v in net.state_dict().items()}
    if not all(np.isfinite(t).all() for t in state.values()):
        raise ValueError("Non-finite model")
    with a.out.open("xb") as f:
        np.savez(f, shape=net.shape, **state)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recipe", choices=RECIPES)
    for name in ("data", "start", "out"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--teacher", type=Path, help="frozen b4 checkpoint for student runs")
    parser.add_argument("--device", choices=("cpu", "cuda"), default="cuda")
    parser.add_argument("--steps", type=int)
    parser.add_argument("--batch", type=int)
    parser.add_argument("--compact", action="store_true", help="expand 16-bit samples only after selection")
    a = parser.parse_args()
    if bool(a.teacher) != (a.recipe != "teacher"):
        parser.error("Supply --teacher for every recipe except the teacher fit")
    if any(p is not None and p <= 0 for p in (a.batch, a.steps)):
        parser.error("Expected a positive step and batch count")
    if a.out.exists():
        parser.error("Choose a new output file")
    fit(a)


if __name__ == "__main__":
    main()
