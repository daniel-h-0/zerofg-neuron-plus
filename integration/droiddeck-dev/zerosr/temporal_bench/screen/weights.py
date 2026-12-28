"""Write the shader weights for the embedded 36 to 24 to 8 to 1 model."""

import argparse
from pathlib import Path

import numpy as np


def emit(v):
    return ",".join(f"{i:.9e}" for i in v)


def export(path):
    lines = ["vec4 leaky(vec4 z) {return max(z,z*.0625);}", "float infer(vec4 x[9]) {"]
    with np.load(path, allow_pickle=False) as z:
        shapes = {
            f"{2 * i}.{kind}": shape
            for i, (inputs, outputs) in enumerate(((36, 24), (24, 8), (8, 1)))
            for kind, shape in [("weight", (outputs, inputs)), ("bias", (outputs,))]
        }
        if set(z.files) != set(shapes) or any(
            z[k].shape != v or z[k].dtype != np.float32 or not np.isfinite(z[k]).all()
            for k, v in shapes.items()
        ):
            raise ValueError("unexpected screen model data")
        last = "x"
        for j in range(3):
            w = z[str(2 * j) + ".weight"]
            b = z[str(2 * j) + ".bias"]
            layers = "abf"[j]
            if j == 2:
                lines.append(
                    f"    return {b[0]:.9e}"
                    + "".join(
                        f" + dot(vec4({emit(w[0, k : k + 4])}),{last}[{k // 4}])"
                        for k in range(0, w.shape[1], 4)
                    )
                    + ";"
                )
                continue
            assert w.shape[0] % 4 == 0 and w.shape[1] % 4 == 0
            lines.append(f"    vec4 {layers}[{w.shape[0] // 4}];")
            for i in range(0, w.shape[0], 4):
                lines.append(f"    {layers}[{i // 4}]=leaky(vec4({emit(b[i : i + 4])})")
                for k in range(0, w.shape[1], 4):
                    lines.append(
                        f"        + mat4({emit(w[i : i + 4, k : k + 4].T.flatten())})*{last}[{k // 4}]"
                    )
                lines[-1] += ");"
            last = layers
    return "\n".join(lines + ["}", ""])


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("weights", type=Path)
    p.add_argument("output", type=Path)
    a = p.parse_args()
    text = export(a.weights)
    with a.output.open("x") as stream:
        stream.write(text)
