"""FP32 activation fake quantization for ZeroSR training. Imported only by the CUDA trainer."""

import torch
import triton
import triton.language as tl
from triton.language.extra.cuda import libdevice


@triton.jit
def _q(X, Y, M, S, O, NUM: tl.constexpr, R: tl.constexpr, B: tl.constexpr):
    i = tl.program_id(0) * B + tl.arange(0, B)
    ok = i < NUM
    x = tl.load(X + i, mask=ok, other=0.0)
    # Use the same straight-through expression and rounding boundaries as qat.rounding.
    if R > 0.0:
        z = x * (127.5 / R)
        y = z + (libdevice.rint(z) - z)
        mask = (y > -128.0) & (y < 127.0)
        yy = tl.minimum(127.0, tl.maximum(-128.0, y)) * (R / 127.5)
    else:
        gain = tl.load(S)
        bias = tl.load(O)
        z = tl.div_rn(x, gain)
        y = z + (libdevice.rint(z) - z) - bias
        mask = (y > 0.0) & (y < 255.0)
        yy = (tl.minimum(255.0, tl.maximum(0.0, y)) + bias) * gain
    tl.store(Y + i, tl.where(y != y, y, yy), mask=ok)
    tl.store(M + i, mask, mask=ok)


@triton.jit
def _dq(D, M, S, OUT, NUM: tl.constexpr, R: tl.constexpr, B: tl.constexpr):
    i = tl.program_id(0) * B + tl.arange(0, B)
    ok = i < NUM
    d = tl.load(D + i, mask=ok, other=0.0)
    mask = tl.load(M + i, mask=ok, other=0)
    if R > 0.0:
        grad = (d * (R / 127.5)) * (127.5 / R)
    else:
        gain = tl.load(S)
        grad = tl.div_rn(d * gain, gain)
    tl.store(OUT + i, tl.where(mask != 0, grad, 0.0), mask=ok)


class Quant(torch.autograd.Function):
    """Only the activation has a gradient. All scale and offset inputs are detached."""

    @staticmethod
    def forward(ctx, x, r, s, o):
        assert x.dtype == torch.float32 and (
            x.is_contiguous() or x.is_contiguous(memory_format=torch.channels_last)
        )
        y = torch.empty_like(x)
        mask = torch.empty_like(x, dtype=torch.uint8)
        ctx.r = r
        ctx.cl = x.is_contiguous(memory_format=torch.channels_last)
        ctx.save_for_backward(mask, s)
        _q[(triton.cdiv(x.numel(), 512),)](
            x, y, mask, s, o, x.numel(), r, 512, enable_fp_fusion=False
        )
        return y

    @staticmethod
    def backward(ctx, dy):
        m, s = ctx.saved_tensors
        dy = dy.contiguous(
            memory_format=torch.channels_last if ctx.cl else torch.contiguous_format
        )
        dx = torch.empty_like(dy)
        _dq[(triton.cdiv(dx.numel(), 512),)](
            dy, m, s, dx, dx.numel(), ctx.r, 512, enable_fp_fusion=False
        )
        return dx, None, None, None


def asymmetric(x, lo, hi):
    scale = (hi - lo) / 255
    bias = (lo / scale).round()
    return Quant.apply(x, 0.0, scale, bias)


def symmetric(x, r):
    return Quant.apply(x, r, None, None)


def verify(device, spans, rounding, quant):
    """Compile before capture and reject a different clamp derivative or rounding rule."""
    with torch.enable_grad(), torch.cuda.device(device):
        codes = torch.arange(-260, 261, dtype=torch.float32, device=device) * 0.5
        grad = torch.linspace(-1.0, 1.0, len(codes), device=device)
        for r in spans:
            x = (codes * (r / 127.5)).requires_grad_()
            lo = x.new_tensor(-0.2 * r)
            for old, new in (
                (
                    rounding(x * (127.5 / r)).clamp(-128, 127) * (r / 127.5),
                    symmetric(x, r),
                ),
                (quant(x, lo, r), asymmetric(x, lo, r)),
            ):
                (a,) = torch.autograd.grad(old, x, grad)
                (b,) = torch.autograd.grad(new, x, grad)
                if not torch.equal(old, new) or not torch.equal(a, b):
                    raise RuntimeError(
                        "activation or gradient mismatch with local PyTorch"
                    )
