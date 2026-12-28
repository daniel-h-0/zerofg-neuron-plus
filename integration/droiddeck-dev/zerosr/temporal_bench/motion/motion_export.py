"""Export dense coefficients in GLSL column order and check their arithmetic."""

import argparse
import re
from pathlib import Path

import numpy as np


def layers(path):
    with np.load(path, allow_pickle=False) as f:
        values = [(f[f"{i}.weight"], f[f"{i}.bias"]) for i in (0, 2, 4)]
    if any(w.ndim != 2 or b.ndim != 1 for w, b in values):
        raise ValueError("expected one matrix and bias vector per layer")
    previous = values[0][0].shape[1]
    outputs = len(values[-1][1])
    if (previous, outputs) != (52, 32) and (previous not in (20, 24, 28) or outputs not in (8, 12)):
        raise ValueError("unexpected controller shape")
    for w, b in values:
        if w.shape != (len(b), previous) or b.ndim != 1 or not len(b) or len(b) % 4:
            raise ValueError("shape mismatch")
        if not np.isfinite(w).all() or not np.isfinite(b).all():
            raise ValueError("non-finite coefficient")
        previous = len(b)
    return values


def vector(values):
    return "vec4(" + ", ".join(f"{x:.8f}" for x in values) + ")"


def emit(values):
    inputs = values[0][0].shape[1] // 4
    outputs = values[-1][0].shape[0] // 4
    args = [f"mediump vec4 a{i}" for i in range(inputs)] + [f"mediump vec4 s{i}" for i in range(outputs)]
    code = []
    if inputs >= 6:
        code.append("#define ZSR_RIDGE 1")
    if inputs >= 7:
        code.append("#define ZSR_TEXTURE 1")
    if outputs >= 3:
        code.append("#define ZSR_EXTRA 1")
    code.append("float zsr_learn(" + ", ".join(args) + ") {")
    for i in range(inputs):
        code.append(f"    a{i}=clamp(a{i},0.,2.)*.875;")
    for n, (w, b) in enumerate(values):
        src, dst = "abc"[n], "bcd"[n]
        for j in range(0, len(b), 4):
            var = f"{dst}{j // 4}"
            rhs = vector(b[j : j + 4])
            for k in range(0, w.shape[1], 4):
                columns = w[j : j + 4, k : k + 4].T
                # The phase predictor accumulates the four columns directly.
                # Keep the compact predictor's original matrix arithmetic.
                if inputs == 13:
                    for c, axis in zip(columns, "xyzw"):
                        rhs += f"\n        + {vector(c)} * {src}{k // 4}.{axis}"
                else:
                    rhs += "\n        + mat4(" + ", ".join(vector(c) for c in columns) + f")*{src}{k // 4}"
            code.append(f"    mediump vec4 {var}={rhs};")
            if n < 2:
                code.append(f"    {var}=max({var},.12*{var});")
    dots = " + ".join(f"dot(clamp(s{j},-.75,.75),clamp(d{j},-.91,.91))" for j in range(outputs))
    code.append("    return clamp(" + dots + ",-.61,.61);")
    return "\n".join([*code, "}", ""])


def verify(values, shader):
    """Read back the actual exported decimal constants in their column order."""
    rng = np.random.default_rng(5186)
    x = rng.uniform(-1, 3, (8192, values[0][0].shape[1])).astype("f4")
    basis = rng.uniform(-1, 1, (len(x), len(values[-1][1]))).astype("f4")
    a = b = x.clip(0, 2) * 0.875
    constants = iter(
        np.array([np.fromstring(s, sep=",", dtype="f4") for s in re.findall(r"vec4\(([-.0-9, ]+)\)", shader)])
    )
    phase = x.shape[1] == 52
    if phase:
        channels = iter(re.findall(r" \* ([abc]\d+\.[xyzw])", shader))
    for i, (w, offset) in enumerate(values):
        a = a @ w.T + offset
        blocks = []
        for j in range(0, len(offset), 4):
            y = next(constants).copy()[None, :].repeat(len(b), 0)
            for k in range(0, b.shape[1], 4):
                columns = np.stack([next(constants) for _ in range(4)])
                if phase:
                    for n, axis in enumerate("xyzw"):
                        if next(channels, None) != f"{'abc'[i]}{k // 4}.{axis}":
                            raise ValueError("unexpected phase column order")
                        y += b[:, k + n, None] * columns[n]
                else:
                    y += b[:, k : k + 4] @ columns
            blocks.append(y)
        b = np.column_stack(blocks)
        if i < 2:
            a = np.maximum(a, 0.12 * a)
            b = np.maximum(b, 0.12 * b)
    if phase and next(channels, None) is not None:
        raise ValueError("unused phase columns")
    if next(constants, None) is not None:
        raise ValueError("unused constants")

    def residual(weights):
        return (weights.clip(-0.91, 0.91) * basis.clip(-0.75, 0.75)).sum(1).clip(-0.61, 0.61)

    delta = np.abs(residual(a) - residual(b))
    if not np.isfinite(delta).all() or delta.max() > 2e-5:
        raise ValueError(f"weights differ by {delta.max()}")
    return float(delta.max())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", type=Path)
    parser.add_argument("glsl", type=Path)
    args = parser.parse_args()
    values = layers(args.model)
    text = emit(values)
    error = verify(values, text)
    if values[0][0].shape[1] == 52:
        # Positions and texture coordinates stay full precision.
        kernel = Path(__file__).with_name("phase_kernel.glsl").read_text()
        text += kernel.replace("ZSR_PHASE ", "mediump ")
    args.glsl.write_text(text)
    print(f"checked 8192 estimates, maximum absolute export error {error:.8g}")
