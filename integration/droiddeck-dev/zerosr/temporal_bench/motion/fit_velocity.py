"""Refit the small velocity residual used by the post-motion comparison.

The only input to the model at inference is the 16-colour-and-motion descriptor.
Targets, masks, and edge weights enter the synthetic training loss alone.
"""

import argparse
import hashlib
import json
import re
from pathlib import Path

import numpy as np
import torch as t
from torch import nn

import motion_plan
import velocity_examples
import velocity_grid
from motion_plan import setup
from velocity_examples import COUNT, KEYS, digest

STREAMS = {
    "coverage.r8",
    "flow.bin",
    "in.rgba",
    "instance.u32",
    "labels.txt",
    "out.rgba",
    "state",
    "truth.rgba",
}


def require_hashes(values, expected):
    if (
        not isinstance(values, dict)
        or values.keys() != expected
        or not all(isinstance(v, str) and re.fullmatch("[0-9a-f]{64}", v) for v in values.values())
    ):
        raise ValueError("bad motion file inventory")


def arrays(folder, i, identity):
    path = folder / f"motion-{i:03}.npz"
    record = json.loads(path.with_suffix(".json").read_text())
    cfg, _ = setup(i)
    if (
        type(record["index"]) is not int
        or record["index"] != i
        or record["spec"] != cfg
        or record["programs"] != identity
        or record["sha"] != digest(path)
    ):
        raise ValueError(f"changed motion packet at {i}")
    require_hashes(record["files"], STREAMS)
    n = record["count"]
    if type(n) is not int or not 1 <= n <= 8 * 640:
        raise ValueError("bad sample count")
    with np.load(path, allow_pickle=False) as f:
        if sorted(f.files) != sorted(KEYS):
            raise ValueError("unexpected velocity inputs")
        values = {key: f[key] for key in f.files}
        for k, d in zip(KEYS, ((4, 24), (4, 5, 2), (4,), (2,), ()), strict=True):
            if (
                values[k].shape != (n, *d)
                or values[k].dtype != np.dtype("<f2")
                or not np.isfinite(values[k]).all()
            ):
                raise ValueError("bad velocity tensor")
        w = values["weights"].astype("f")
        if (w < 0).any() or (w.sum(1) > 1).any() or (np.abs(values["x"]) > 1).any():
            raise ValueError("invalid velocity feature or mass")
        if (values["edge"] < 0).any() or (values["edge"] > 255).any():
            raise ValueError("invalid edge strength")
        return values, record


def load(root):
    expected = {f"motion-{i:03}.{ext}" for i in range(COUNT) for ext in ("json", "npz")}
    if {p.name for p in root.glob("motion-*")} != expected:
        raise ValueError("incomplete or mixed velocity samples")
    sample_id = json.loads((root / "motion-000.json").read_text())["programs"]
    require_hashes(sample_id, {"grid", "sampling", "chain", "render"})
    for key, mod in (("grid", velocity_grid), ("sampling", velocity_examples)):
        if sample_id[key] != digest(Path(mod.__file__)):
            raise ValueError("changed velocity extractor")
    rows = [[], []]
    h = hashlib.sha256()
    manifest = hashlib.sha256()
    for i in range(COUNT):
        values, meta = arrays(root, i, sample_id)
        h.update(bytes.fromhex(meta["sha"]))
        manifest.update(bytes.fromhex(digest(root / f"motion-{i:03}.json")))
        rows[int(meta["spec"]["validation"])].append(values)
    if not all(rows):
        raise ValueError("empty training or validation set")
    return (
        [
            {k: t.from_numpy(np.concatenate([d[k] for d in entries]).astype("f")) for k in KEYS}
            for entries in rows
        ],
        h.hexdigest(),
        sample_id,
        manifest.hexdigest(),
    )


def encode(data):
    return data["x"][:, :, :16].contiguous(), data["vectors"][:, :, :4, :].contiguous()


def predict(model, x, v, weights):
    coeff = model(x)
    out = (coeff.unsqueeze(-1) * v).sum(2)
    # Each vector's contribution is shorter than 2/3 of an input pixel.
    return (
        weights.unsqueeze(-1) * out / (1.0 + (out * out).sum(-1, keepdim=True) * 2.25).sqrt()
    ).sum(1)


def fit(data, steps=1800):
    hidden = 12
    t.manual_seed(247704)
    x, v = encode(data)
    model = nn.Sequential(nn.Linear(x.size(2), hidden), nn.ReLU(), nn.Linear(hidden, v.size(2)))
    nn.init.zeros_(model[-1].bias)
    with t.no_grad():
        model[-1].weight.mul_(0.02)
    opt = t.optim.AdamW(model.parameters(), lr=0.007, weight_decay=0.01)
    y = data["goal"]
    weight = (0.25 + 0.75 * (data["edge"] / 40.0).clamp(0.0, 1.0)) * (
        1.0 - 0.35 * (y.norm(dim=1) > 2.0)
    )

    def loss(q):
        s = (q * q).sum(-1)
        return 0.54 * t.log1p(4.0 * s) + 0.46 * (1.0 - 1.0 / (1.0 + 6.0 * s))

    for i in range(steps):
        if i == int(steps * 0.73):
            opt.param_groups[0]["lr"] = 0.00225
        idx = t.randint(0, x.size(0), (1536,))
        pred = predict(model, x[idx], v[idx], data["weights"][idx])
        objective = weight[idx] * (loss(pred - y[idx]) + 0.065 * (pred * pred).sum(-1))
        opt.zero_grad(set_to_none=True)
        objective.mean().backward()
        opt.step()
    return model.eval()


def block(model):
    # Preserve the literal order of the packed GLSL in the trial.
    w, b, u, d = (p.detach().numpy() for p in model.parameters())

    def vec(a):
        return "vec4(" + ", ".join(format(float(x), ".9f") for x in a) + ")"

    size = w.shape[1] // 4
    # Each block forms four activation channels.
    terms = []
    outrows = u.shape[0]
    for i in range(0, len(b), 4):
        terms.append("    vec4 z" + str(i) + " = max(vec4(0.), " + vec(b[i : i + 4]) + "\n")
        for j in range(size):
            for c in range(4):
                a = w[i : i + 4, j * 4 + c]
                terms.append(
                    "        + "
                    + vec(a)
                    + " * x"
                    + str(j)
                    + "."
                    + "xyzw"[c]
                    + ("\n" if j != size - 1 or c != 3 else ");\n")
                )
    for j in range(outrows):
        terms.append(
            "    float w"
            + str(j)
            + " = "
            + format(float(d[j]), ".9f")
            + " +\n        "
            + " +\n        ".join(
                "dot(z" + str(i) + ", " + vec(u[j, i : i + 4]) + ")" for i in range(0, len(b), 4)
            )
            + ";\n"
        )
    code = "".join(terms)
    return code


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("data", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument(
        "--match", type=Path, help="require the generated coefficients in this jsr_decide.frag"
    )
    ap.add_argument("--reference", type=Path, help="require exact sample and fit provenance")
    args = ap.parse_args()
    t.set_num_threads(1)
    t.set_num_interop_threads(1)
    (training, validation), sha, identity, captures = load(args.data)
    model = fit(training)
    code = block(model)
    if args.match and args.match.read_text().count(code) != 1:
        raise ValueError("shader and fitted rows disagree")
    x, v = encode(validation)
    with t.inference_mode():
        delta = predict(model, x, v, validation["weights"])
        target = validation["goal"]
        losses = [
            float((target - change).norm(dim=1).clamp(max=1.0).mean())
            for change in (0.0, 0.5 * delta, delta)
        ]
    args.output.mkdir()
    params = args.output / "weights.npz"
    np.savez(params, **{k: v.detach().numpy() for k, v in model.state_dict().items()})
    glsl = args.output / "coefficients.glsl"
    glsl.write_text(code)
    summary = {
        "train": len(training["x"]),
        "validation": len(validation["x"]),
        "samples": sha,
        "captures": captures,
        "programs": identity,
        "plan": digest(Path(motion_plan.__file__)),
        "fit": digest(Path(__file__)),
        "params": digest(params),
        "glsl": digest(glsl),
        "mean_capped_input_error": losses,
        "torch": t.__version__,
        "numpy": np.__version__,
    }
    if args.reference and summary != json.loads(args.reference.read_text()):
        raise ValueError("velocity replay differs from the pinned fit")
    (args.output / "report.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(summary, sort_keys=True))


if __name__ == "__main__":
    main()
