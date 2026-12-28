"""Model int8 HTP activation and kernel rounding during the fine tuning pass."""

import os
import warnings
from contextlib import contextmanager
from contextvars import ContextVar

import torch
from torch.nn import functional as F
import knots
from htp import NPU5_SPANS


_activation = ContextVar("zerosr_training_activation", default=None)


@contextmanager
def training_activations(device, spans):
    """Select and verify CUDA kernels once, outside CUDA graph capture."""
    mode = os.getenv("ZEROSR_FUSED_QAT", "auto")
    if mode not in ("auto", "0", "1"):
        raise ValueError("ZEROSR_FUSED_QAT must be auto, 0, or 1")
    backend = None
    enabled = mode == "1" or (mode == "auto" and spans == NPU5_SPANS)
    if enabled and spans is not None and torch.device(device).type == "cuda":
        try:
            import qat_cuda

            qat_cuda.verify(device, spans, rounding, quant)
            backend = qat_cuda
        except Exception as err:
            # Optional Triton versions and their compilers have distinct error
            # hierarchies. Only preflight may fall back, never a training step.
            if mode == "1" or isinstance(err, torch.cuda.OutOfMemoryError):
                raise
            warnings.warn(f"ZeroSR using PyTorch quantization ({err})", stacklevel=2)
        if backend is not None:
            print("ZeroSR fused QAT activations", flush=True)
    token = _activation.set(backend)
    try:
        yield
    finally:
        _activation.reset(token)


def _dense(x):
    return x.dtype == torch.float32 and x.is_cuda and (
        x.is_contiguous() or x.is_contiguous(memory_format=torch.channels_last)
    )


def rounding(x):
    return x + (x.round()-x).detach()


def kernel(w, first):
    scale = w.detach().abs().amax((1, 2, 3), keepdim=True).clamp_min(1.e-7)/127
    v = w.detach()/scale
    q = v.round()
    if first:
        # A centred 5x5 filter can need more than four unit corrections.
        # Correct the cheapest entries first, breaking ties in kernel order
        # as in KnotModel. After a unit correction an entry's cost increases
        # by one, so no entry needs to be visited twice.
        total = q.sum((1, 2, 3))
        direction = total.sign()[:, None, None, None]
        saving = (direction * (q - v)).masked_fill(direction * q <= -127, -100.)
        order = saving.flatten(1).argsort(dim=1, descending=True, stable=True)
        fix = torch.arange(order.shape[1], device=w.device) < total.abs()[:, None]
        mask = torch.zeros_like(order, dtype=q.dtype).scatter_(1, order, fix.to(q.dtype))
        q = q - direction * mask.view_as(q)
    return w + (q*scale-w).detach()


def quant(x, lo, hi):
    s = (hi-lo)/255
    o = torch.as_tensor(lo/s).round()
    return ((rounding(x/s)-o).clamp(0,255)+o)*s


def mirror(z, radius):
    """Inclusive symmetric padding, as in the QNN luma input."""
    if radius == 0:
        return z
    z = torch.cat([z[:, :, :radius, :].flip(2), z, z[:, :, -radius:, :].flip(2)], 2)
    return torch.cat([z[:, :, :, :radius].flip(3), z, z[:, :, :, -radius:].flip(3)], 3)


def project(net, y, scale, spans, *, zero_hidden=False):
    """Quantize the trunk and head before encoding the correction lattice.

    Pass zero_hidden=True for HTP borders. The first training recipes
    replicated all planes and rely on the original default.
    """
    backend = _activation.get()
    weights, head = net.kernels(scale)
    z = (y[:, None]*255).round().div(255).contiguous(memory_format=torch.channels_last)
    gains = 1.
    for i, (w, slope, r) in enumerate(zip(weights, net.slope, spans, strict=True)):
        w = w*gains
        n = w.detach().square().sum((1,2,3)).clamp_min(1.e-12).sqrt()
        w = kernel(w/n[:, None,None,None], i == 0)
        gains = n[None,:,None,None]
        radius = w.shape[-1] // 2
        if not i:
            z = F.conv2d(mirror(z, radius), w)
        elif zero_hidden:
            z = F.conv2d(z, w, padding=radius)
        else:
            z = F.conv2d(F.pad(z, (radius,) * 4, "replicate"), w)
        if backend is not None and _dense(z):
            z = backend.symmetric(z, r)
        else:
            z = (rounding(z*(127.5/r)).clamp(-128,127))*(r/127.5)
        s = quant(slope,slope.detach().min().clamp_max(0),slope.detach().max().clamp_min(1.e-7))
        z = F.prelu(z, s)
        lo = -r*s.detach().max().clamp_min(0)
        if backend is not None and _dense(z) and lo.dtype == torch.float32:
            z = backend.asymmetric(z, lo, r)
        else:
            z = quant(z, lo, r)
    z = F.conv2d(z, kernel(head[:,:,None,None]*gains, False))
    return z


def predict(net, y, px, py, qx, qy, sharp, spans):
    from export import RANGE
    scale = y.new_tensor([1., 1. - max(qx, .25)**2, 1. - max(qy, .25)**2, sharp])
    z = project(net, y, scale, spans)
    step = float(RANGE)/127.
    return knots.interpolate(rounding(z/step).clamp(-128,127)*step, px, py)
