"""The network, the picture beneath it and the sharpening target, as fit.py, curve.py and parity.py use them.

Shape: layers as KERNELxCHANNELS from the scene on (1 is a step on the same pixels, which reads nothing more), then the head: b4 adds to the shared
knots (knots.py), c9 to the clamped five-fetch Catmull-Rom picture. With an even first kernel the features belong to the cell between four source pixels,
and an output pixel of c9 reads one cell. Every layer's weights lean with the ratio and with the sharpness slider, which costs nothing at run time
because both are fixed until the next resize or setting.
"""
import numpy as np
import torch
from torch import nn
from htp import NPU5_SHAPE
import knots
from export import CROSS, terms
from torch.nn import functional as F

LUMA = np.array([.2126, .7152, .0722], np.float32)


def cubic(f):
    a = -.5 * f * (1 - f) ** 2; b = 1 + f * f * (1.5 * f - 2.5); d = -.5 * f * f * (1 - f)
    return torch.stack((a, b, 1 - a - b - d, d), -1)


def base(y, px, py):
    """y: B H W, px: B w, py: B h in source pixels. The five bilinear fetches of sample_catmull5, clamped to them."""
    B, H, W = y.shape; ix, iy = px.floor(), py.floor(); wx, wy = cubic(px - ix), cubic(py - iy); r = torch.arange(-1, 3)
    X = (ix[..., None].long() + r).clamp(0, W - 1); Y = (iy[..., None].long() + r).clamp(0, H - 1); b = torch.arange(B)[:, None, None]
    rows = y[b, Y].reshape(B, -1, W)                                            # B h*4 W
    t = rows.gather(2, X.reshape(B, 1, -1).expand(-1, rows.shape[1], -1)).reshape(B, py.shape[1], 4, px.shape[1], 4)
    mx, my = wx[..., 1] + wx[..., 2], wy[..., 1] + wy[..., 2]; gx = (wx[..., 1:3] / mx[..., None])[:, None]; gy = (wy[..., 1:3] / my[..., None])[:, :, None]
    row = lambda i: (t[:, :, i, :, 1:3] * gx).sum(-1)
    col = lambda j: (t[:, :, 1:3, :, j].permute(0, 1, 3, 2) * gy).sum(-1)
    five = torch.stack((row(0), row(3), col(0), col(3), row(1) * gy[..., 0] + row(2) * gy[..., 1]), -1)
    w = torch.stack((mx[:, None] * wy[..., 0:1], mx[:, None] * wy[..., 3:4], my[..., None] * wx[:, None, :, 0], my[..., None] * wx[:, None, :, 3], mx[:, None] * my[..., None]), -1)
    return ((five * w).sum(-1) / w.sum(-1)).clamp(five.amin(-1), five.amax(-1))


class Net(nn.Module):
    def __init__(self, shape, *, scale_terms=None):
        super().__init__(); *layers, head = shape.split(','); self.shape, self.head = shape, head; ks, outs = zip(*(map(int, l.split('x')) for l in layers)); ins = (1, *outs[:-1]); C = self.C = outs[-1]
        if head not in ('b4', 'c9'): raise ValueError(f'unknown head {head}')
        count = terms(shape) if scale_terms is None else scale_terms
        if count != terms(shape) and (shape != NPU5_SHAPE or count != 6):
            raise ValueError(f"Unexpected {count} scale terms for {shape}")
        self.w = nn.ParameterList(
            nn.Parameter(torch.cat([torch.randn(1, o, i, s, s) * (1.2 / (s * i ** .5)),
                                    torch.zeros(count - 1, o, i, s, s)]))
            for i, o, s in zip(ins, outs, ks)
        )
        with torch.no_grad():
            for w in self.w[1:]:                                                # a deep network starts as a shallow one: each layer hands the last one on
                n, r = min(w.shape[1:3]), w.shape[-1] // 2; w[0].mul_(.1); w[0, range(n), range(n), r, r] += 1
        self.slope = nn.ParameterList(nn.Parameter(torch.full((o,), .2)) for o in outs)
        self.last = nn.Parameter(torch.zeros(count, 4 if head == 'b4' else 9, C))
        if shape == CROSS:
            # One bilinear sample centred on each outer edge of the 6x6
            # support. The shader samples in left, right, top, bottom order.
            self.rim = nn.Parameter(torch.zeros(count, outs[0], 4))
            support = torch.zeros(4, 6, 6)
            support[0, 2:4, 0] = support[1, 2:4, 5] = .5
            support[2, 0, 2:4] = support[3, 5, 2:4] = .5
            self.register_buffer("support", support.flatten(1), persistent=False)

    def under(self, y, px, py):
        if self.head == 'b4': return knots.base(y, px, py)
        return base(y, px, py)

    def reconstruct(self, y, px, py, correction):
        if self.head == 'b4':
            return knots.base(y, px, py, correction)
        return self.under(y, px, py) + correction

    def kernels(self, s):
        """s: 4 terms (1, 1-qx^2, 1-qy^2, sharpness) -> the folded weights. One ratio and sharpness for a whole batch."""
        if self.last.shape[0] == 6:
            avg = .5 * (s[1] + s[2])
            bow = 4. * avg * (1. - avg)
            s = torch.cat([s, torch.stack([bow, bow * (2. * avg - 1.)])])
        ws = [(w * s[:, None, None, None, None]).sum(0) for w in self.w]
        ws[0] = ws[0] - ws[0].mean((1, 2, 3), keepdim=True)
        if self.shape == CROSS:
            sides = (self.rim * s[:, None, None]).sum(0)
            inner = ws[0] - (sides.sum(-1) / 16)[:, None, None, None]
            ws[0] = F.pad(inner, (1, 1, 1, 1)) + (sides @ self.support).view(-1, 1, 6, 6)
        return ws, (self.last * s[:, None, None]).sum(0)

    def forward(self, y, px, py, qx, qy, sharp=0.):
        if self.head == 'b4':
            return knots.predict(self, y, px, py, qx, qy, sharp)
        s = torch.stack((torch.ones(()), 1 - torch.as_tensor(max(qx, .25)) ** 2, 1 - torch.as_tensor(max(qy, .25)) ** 2, torch.as_tensor(sharp))).float(); ws, last = self.kernels(s); z = y[:, None]
        for i, w in enumerate(ws):
            r = w.shape[-1] // 2; l = r - (w.shape[-1] % 2 == 0); z = F.conv2d(F.pad(z, (l, r, l, r), 'replicate'), w)
            a = self.slope[i][None, :, None, None]; z = F.relu(z) - a * F.relu(-z)
        B, C, H, W = z.shape
        # the cell between four source pixels, one read
        px, py = px.clamp(0, W - 1), py.clamp(0, H - 1); ix, iy = px.floor().clamp(max=W - 2), py.floor().clamp(max=H - 2); f, g = px - ix - .5, py - iy - .5; b = torch.arange(B)[:, None]
        t = z.permute(0, 2, 3, 1)[b, iy.long()]; t = t.gather(2, ix.long()[:, None, :, None].expand(-1, t.shape[1], -1, C)); m = lambda v: torch.stack((torch.ones_like(v), v, v * v), -1)
        return torch.einsum('bhxc,bha,bxe,aec->bhx', t, m(g), m(f), last.reshape(3, 3, C))


RIM = 3


def sharpen(t, s, q):
    """The picture that slider position s asks for: the truth with the detail raised that a source of q times its size can carry, so the blur is as wide as
    0.6 source pixels. It may pass the range of its neighbours by 15 %: that is what makes an edge look crisp, and no more is what keeps it free of halos.
    t has a border of RIM pixels."""
    c = t[:, RIM:-RIM, RIM:-RIM]
    if not s: return c
    k = torch.exp(-.5 * (torch.arange(-RIM, RIM + 1) * q / .6) ** 2); k = k / k.sum(); w = F.conv2d(t[:, None], (k[:, None] * k)[None, None])[:, 0]; n = t[:, None, RIM - 1:1 - RIM, RIM - 1:1 - RIM]
    hi, lo = F.max_pool2d(n, 3, 1)[:, 0], -F.max_pool2d(-n, 3, 1)[:, 0]; r = .15 * (hi - lo)
    return torch.minimum(torch.maximum(c + 1.3 * s * (c - w), lo - r), hi + r).clamp(0, 1)
