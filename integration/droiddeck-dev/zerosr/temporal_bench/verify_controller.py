"""Compare the actual continuous GLSL update with its training step.

This isolates the moving controller after texture reads and before the
settled four-phase display, storage quantization and output clamping.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np
import torch

HERE = Path(__file__).resolve().parent
SRC = HERE.parent / "compositor"
sys.path.insert(0, str(HERE.parent / "spatial"))
from trajectory_export import read
from trajectory_features import colour_terms
from trajectory_fit import Temporal


def shader():
    acc = (SRC / "jsr_acc.frag").read_text()
    colour = (SRC / "zsr_cell.glsl").read_text()
    code = acc[acc.index("    mediump vec3 dx ="):acc.index("    // For a settled surface")]
    constants = acc[acc.index("const float SPAN"):acc.index("\n", acc.index("const float ZERO"))]
    return """#version 450
layout(local_size_x=1) in;
layout(std430,binding=0) readonly buffer Inputs { float p[]; };
layout(std430,binding=1) writeonly buffer Results { float r[]; };
struct Params { vec4 size; vec4 st; };
""" + constants + "\n" + colour[colour.index("mediump vec4 zsr_colour("):] + (
        SRC / "zsr_temporal_weights.glsl").read_text() + """
void main() {
    int i = int(gl_GlobalInvocationID.x), j = 32*i;
    vec3 c = vec3(p[j],p[j+1],p[j+2]);
    vec3 left = vec3(p[j+3],p[j+4],p[j+5]), right = vec3(p[j+6],p[j+7],p[j+8]);
    vec3 up = vec3(p[j+9],p[j+10],p[j+11]), down = vec3(p[j+12],p[j+13],p[j+14]);
    vec3 now = vec3(dot(c,vec3(.25,.5,.25)), .5*(c.r-c.b), dot(c,vec3(-.25,.5,-.25)));
    float res = p[j+15];
    vec2 fs = vec2(p[j+16],p[j+17]), F = vec2(p[j+18],p[j+19]);
    vec2 near = min(fs,1.-fs), qs = fs*(1.-fs), fh = fract(F), qh = fh*(1.-fh);
    vec4 B = vec4(p[j+20],p[j+21],p[j+22],p[j+23]);
    float M = p[j+24], was = p[j+27];
    vec2 tint = vec2(p[j+25],p[j+26]);
    Params pc = Params(vec4(p[j+28],1.,1.,1.), vec4(0.,0.,0.,.05));
""" + code + """
    r[5*i] = luma; r[5*i+1] = hue.x; r[5*i+2] = hue.y; r[5*i+3] = curve;
    r[5*i+4] = dot(shown, vec3(1., .185, .174));
}
"""


def records(n=8192):
    rng = np.random.default_rng(93247)
    p = rng.random((n, 32), dtype=np.float32)
    # Quiet, textured, unsupported, stationary and fast moving examples.
    rgb = p[:, :15].reshape(n, 5, 3)
    rgb[:, 1:] = np.clip(rgb[:, :1] + (rgb[:, 1:] - .5) * rng.choice(
        [.002, .01, .035, .10, .75], (n, 1, 1)), 0, 1)
    lum = rgb[:, 0] @ [.25, .5, .25]
    p[:, 15] = (p[:, 15] - .5) * rng.choice([.001, .03, .24], n)
    p[:, 18:20] = (p[:, 18:20] - .5) * rng.choice([0, .08, 1, 4, 60], (n, 1))
    width = rng.choice([.004, .025, .04, .05, .1, .7], n)
    p[:, 20], p[:, 21] = np.maximum(0, lum - width/2), np.minimum(1, lum + width/2)
    p[:, 22] *= .2
    p[::4, 23] = 0.
    p[:, 24] = np.clip(lum + .2*(p[:, 24]-.5), 0, 1)
    p[:, 25:27] = (p[:, 25:27]-.5)*.25
    p[:, 27] = (p[:, 27]-.5)*.09
    p[:, 28] = rng.choice([.12, .25, .4444, .56, .97], n)
    return p


def training(p, current):
    n = p.shape[0]
    x = torch.from_numpy(p)
    src = torch.zeros(n, 30)
    taps = x[:, :15].reshape(n, 5, 3).transpose(1, 2)
    c, l, r, u, d = taps.unbind(2)
    y = x.new_tensor([.25, .5, .25])
    src[:, 0] = c @ y
    src[:, 1] = .5 * (c[:, 0] - c[:, 2])
    src[:, 2] = c[:, 1] - src[:, 0]
    fs, flow = x[:, 16:18], x[:, 18:20]
    q = fs*(1-fs)
    dx, dy = c-.5*(l+r), c-.5*(u+d)
    bend = (q[:, :1]*dx + q[:, 1:]*dy).clamp(taps.amin(2)-c, taps.amax(2)-c)
    src[:, 3], src[:, 4] = bend @ y, .5*(dx+dy) @ y
    src[:, 5], src[:, 6] = x[:, 15], q.sum(1)
    src[:, 7] = torch.minimum(fs, 1-fs).square().sum(1)
    src[:, 8:12], src[:, 12:14], src[:, 18] = x[:, 20:24], flow, x[:, 28]
    grad = .5 * torch.stack([(r-l) @ y, (d-u) @ y], 1)
    src[:, 20], src[:, 21] = grad.abs().sum(1), (grad*(fs-.5)).sum(1).abs()
    src[:, 22], src[:, 23] = ((dx-dy) @ y).abs(), (grad*flow).sum(1).abs()
    src[:, 24:29] = colour_terms(taps[..., None, None], bend[..., None, None]).reshape(n, 5)
    model = Temporal(12, 24, 8)
    model.initialize(read((SRC / "zsr_temporal_weights.glsl").read_text()))
    with torch.no_grad():
        state, y = model.step(src[:, :30 if current else 24, None, None], x[:, 24:28, None, None])
    return torch.cat([state, y[:, None]], 1).reshape(n, 5).numpy()


def main():
    torch.set_num_threads(1)
    samples = records()
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        program = path / "probe"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-Wall", "-Wextra",
                        HERE / "trajectory_probe.cpp", "-lEGL", "-lGL", "-o", program], check=True)
        src, inp = path / "update.comp", path / "input"
        src.write_text(shader())
        samples.tofile(inp)
        result = subprocess.check_output([program, src, inp])
    gpu = np.frombuffer(result, "f4").reshape(len(samples), 5)
    for current in (False, True):
        diff = np.abs(training(samples, current) - gpu)
        print("current" if current else "legacy", len(samples), "cases",
              "max per channel", diff.max(0), "display MAE", diff[:, 4].mean())
        if current and (not np.isfinite(diff).all() or diff.max() > .0001):
            raise ValueError("training step differs from the continuous GLSL controller")


if __name__ == "__main__":
    main()
