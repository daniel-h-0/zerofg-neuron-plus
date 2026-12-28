"""Differentiable spatial reference for the two shader passes."""
import torch
from torch.nn import functional as F


def _samples(y, px, py, offsets):
    """Translate the five bilinear taps together, in every channel."""
    batch, channels, h, w = y.shape
    x = (px[:, None, :] + .5) * (2 / w) - 1
    v = (py[:, :, None] + .5) * (2 / h) - 1
    grid = torch.stack(torch.broadcast_tensors(x, v), -1)
    if offsets is None:
        offsets = y.new_tensor([[0., 0.], [-2/w, 0.], [2/w, 0.], [0., -2/h], [0., 2/h]])
    locations = (grid[:, None] + offsets[None, :, None, None]).flatten(1, 2)
    taps = F.grid_sample(y, locations, mode="bilinear", padding_mode="border", align_corners=False)
    return taps.reshape(batch, channels, 5, py.shape[1], px.shape[1])


def _resolve(y, px, py, taps, correction, quiet=None):
    batch, h, w = y.shape
    c, left, right, up, down = taps.unbind(1)
    f, g = (px - px.floor())[:, None], (py - py.floor())[:, :, None]
    v = c + f*(1-f)*(c - .5*(left + right)) + g*(1-g)*(c - .5*(up + down))
    lo, hi = taps.amin(1), taps.amax(1)
    v = v.clamp(lo, hi)
    if quiet is not None:
        v = torch.lerp(v, c, quiet)
    if correction is None:
        return v

    # The four original samples can provide support for a thin stroke
    # that falls between texel centres. Fade each at its outer edge.
    rows = torch.arange(batch, device=y.device)[:, None, None]
    for i in (0, 1):
        ix = (px.floor().long() + i).clamp(0, w-1)[:, None]
        for j in (0, 1):
            iy = (py.floor().long() + j).clamp(0, h-1)[:, :, None]
            weight = torch.minimum(f if i else 1-f, g if j else 1-g)
            corner = torch.lerp(c, y[rows, iy, ix], (weight*4).clamp_max(1.))
            lo, hi = torch.minimum(lo, corner), torch.maximum(hi, corner)
    return (v + correction).clamp(lo - 5/255, hi + 5/255)


def base(y, px, py, correction=None, *, offsets=None):
    """One moving bilinear centre and four neighbours. All five translate together.

    Using a full-cell clamp with taps that enter and leave abruptly can move an
    edge even when the reconstruction weights are continuous.
    """
    taps = _samples(y[:, None], px, py, offsets)[:, 0]
    return _resolve(y, px, py, taps, correction)


def _guide(taps):
    """Return the chromatic slope and normalised luma energy from zsr_colour."""
    diff = taps[:, :, 1:] - taps[:, :, :1]
    axis = taps.new_tensor([.2126, .7152, .0722])[None, :, None, None]
    changes = (diff * axis[:, :, None]).sum(1, keepdim=True)
    cov = (diff * changes).sum(2)
    energy = (cov * axis).sum(1, keepdim=True)
    slope = (cov - energy) / (energy + .002)
    return slope, energy[:, 0] / (energy[:, 0] + .002)


def colour_delta(taps, correction):
    """RGB change for a luma correction after contrast gating."""
    slope, _ = _guide(taps)
    return .82 * (correction[:, None] * slope).clamp(-.05, .05)


def ramp_gain(taps, correction, energy):
    """Match zsr_ramp_gain on B×C×5×H×W taps, including one-channel validation."""
    centre, left, right, up, down = taps.unbind(2)
    curve = (centre - .5 * (left + right)).abs() + (centre - .5 * (up + down)).abs()

    def smooth(lo, hi, value):
        x = ((value - lo) / (hi - lo)).clamp(0, 1)
        return x.square() * (3 - 2*x)

    stroke = smooth(2.25 / 255, 4.0 / 255, correction.abs())
    turn = smooth(0.25 / 255, 0.4 / 255, curve.amax(1))
    return torch.maximum(1 - smooth(.002, .014, energy), torch.maximum(stroke, turn))


def rgb(image, px, py, correction, *, area, strength=1.):
    """Display a shared-knot correction with its decode strength already applied.

    Training on luma still uses base(). The display alone can consult RGB
    edge evidence. Supply input pixels per output pixel explicitly, since
    patches need not span the full image. Preserve cubic at zero strength.
    """
    taps = _samples(image, px, py, None)
    slope, energy = _guide(taps)
    u = ((energy + 6 * correction.abs() - .035) / (.39 - .035)).clamp(0, 1)
    detail = u.square() * (3 - 2*u)
    t = min(1., max(0., (area - .50) / (.94 - .50)))
    detail = detail + (1 - detail) * (t*t*(3 - 2*t))
    shift = (correction * detail * ramp_gain(taps, correction, energy))[:, None]
    delta = shift + .82 * (shift * slope).clamp(-.05, .05)
    quiet = (1 - detail) * min(1., max(0., strength))
    return torch.stack([
        _resolve(image[:, c], px, py, taps[:, c], delta[:, c], quiet) for c in range(3)
    ], 1)


def interpolate(z, px, py):
    """Tensor-product interpolation at t=0, 1/2, 1. The right and bottom knots belong to neighbours."""
    batch, channels, h, w = z.shape
    x, y = px.clamp(0, w - 1), py.clamp(0, h - 1)
    ix, iy = x.long(), y.long()
    row = (torch.arange(batch, device=z.device)[:, None] * h + iy) * w
    i = row[:, :, None] + ix[:, None]
    dx = (ix < w - 1).long()[:, None]
    dy = (iy < h - 1).long()[:, :, None] * w
    tex = z.permute(0, 2, 3, 1).reshape(-1, channels)
    a, b, c, d = tex[i], tex[i+dx], tex[i+dy], tex[i+dx+dy]

    return quadratic(a, b, c, d, x.frac()[:, None], y.frac()[:, :, None])


def quadratic(a, b, c, d, fx, fy):
    """Quadratic tensor product, including positions that vary with both pixel axes."""
    def basis(f):
        mid = 4*f*(1-f)
        return 1-f-.5*mid, mid, f-.5*mid

    l, m, r = basis(fx)
    u, v, t = basis(fy)
    return (u * (l*a[..., 0] + m*a[..., 1] + r*b[..., 0]) +
            v * (l*a[..., 2] + m*a[..., 3] + r*b[..., 2]) +
            t * (l*c[..., 0] + m*c[..., 1] + r*d[..., 0]))


def project(net, y, scale):
    """Return the correction lattice before packing or sampling."""
    weights, head = net.kernels(scale)
    z = y[:, None].contiguous(memory_format=torch.channels_last)
    for w, slope in zip(weights, net.slope):
        left, right = (w.shape[-1] - 1) // 2, w.shape[-1] // 2
        if right:
            z = F.pad(z, (left, right, left, right), "replicate")
        z = F.prelu(F.conv2d(z, w), slope)
    z = F.conv2d(z, head[:, :, None, None])
    return z


def taper(z, x, v):
    # A captured CUDA training step keeps its current scale on device.
    tensor = torch.is_tensor(x)
    larger = torch.maximum(x, v) if tensor else max(x, v)
    t = larger + .5*(x+v) - 1.
    t = t.clamp_min(0.) if tensor else max(0., t)
    terms = [(1-t)**3, 1-.5*t, 1-.5*t, 1-.25*t]
    gain = torch.stack(terms) if tensor else z.new_tensor(terms)
    return z * gain[None, :, None, None]


def predict(net, y, px, py, qx, qy, sharp, *, quantize=True, training=False):
    from export import RANGE

    # Extrapolate positions, not weights. Fade the extra sharpening to
    # zero in the last 10% of render scale before a native presentation.
    level = sharp if training else sharp * min(1., 10. * (1. - min(qx, qy)))
    scale = y.new_tensor([1., 1. - max(qx, .25)**2, 1. - max(qy, .25)**2, level])
    z = project(net, y, scale)
    if quantize:
        step = float(RANGE) / 127.
        byte = torch.floor(z / step + .5).clamp(-127, 127)
        z = z + (byte * step - z).detach()
    if not training:
        # The display taper is applied to the unpacked correction.
        x, v = max(.25, qx), max(.25, qy)
        z = taper(z, x, v)
    return interpolate(z, px, py)
