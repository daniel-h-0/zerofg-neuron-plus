"""Fit a bounded, display-only residual from the recorded ZeroSR inputs."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
import torch
from torch import nn

from motion_plan import CASES, KINDS, PHASE_WIDTH, ROWS, WIDTH, setup

FEATURES = {
    "small": tuple(range(20)),
    "ridge": (*range(20), *range(32, 36)),
    "texture": (*range(20), *range(32, 36), *range(40, 44)),
}


def dataset(folder, limit, *, phase=False, skip=()):
    if not set(skip).issubset(KINDS):
        raise ValueError("unknown training family")
    columns = 3 * PHASE_WIDTH + 8 if phase else ROWS
    if not 0 < limit <= CASES:
        raise ValueError("invalid example count")
    programs = set()
    identity = hashlib.sha256()
    splits = [[], []]
    for i in range(limit):
        path = folder / f"rows-{i:03}.npy"
        record = json.loads(path.with_suffix(".json").read_bytes())
        with path.open("rb") as f:
            sha = hashlib.file_digest(f, "sha256").hexdigest()
        expected, _ = setup(i)
        if sha != record["sha"] or record["spec"] != expected:
            raise ValueError(f"sample mismatch at {i}")
        identity.update(bytes.fromhex(sha))
        deps = record["programs"]
        if set(deps) != {"render", "chain"} or any(
            not isinstance(x, str) or len(x) != 64 or any(c not in "0123456789abcdef" for c in x)
            for x in deps.values()
        ):
            raise ValueError(f"invalid program hashes at {i}")
        programs.add(tuple(sorted(deps.items())))
        array = np.load(path, mmap_mode="r", allow_pickle=False)
        if array.shape != (record["rows"], columns) or array.dtype != np.dtype("<f2"):
            raise ValueError(f"bad sample shape or precision at {i}")
        if len(array):
            if not np.isfinite(array).all() or not np.all(array[:, 31] == 1):
                raise ValueError(f"non-finite or inactive examples at {i}")
            if not np.isin(array[:, -5:-3], (0.0, 1.0)).all():
                raise ValueError(f"invalid neighbour masks at {i}")
            if expected["validation"] or expected["kind"] not in skip:
                splits[int(expected["validation"])].append(array)
    if len(programs) != 1 or not all(splits):
        raise ValueError("need both splits from one capture build")
    return tuple(np.concatenate(a) for a in splits), identity.hexdigest(), dict(programs.pop())


class Model(nn.Module):
    def __init__(self, variant="ridge", hidden=(12, 8), outputs=8):
        super().__init__()
        self.phase = variant == "sample"
        if (outputs not in ((32,) if self.phase else (8, 12)) or len(hidden) != 2
                or any(n <= 0 or n % 4 for n in hidden)):
            raise ValueError("wrong coefficient count or non-vec4 hidden layer")
        self.inputs = 52 if self.phase else len(FEATURES[variant])
        self.outputs = outputs
        self.net = nn.Sequential(
            nn.Linear(self.inputs, hidden[0]),
            nn.LeakyReLU(0.12),
            nn.Linear(hidden[0], hidden[1]),
            nn.LeakyReLU(0.12),
            nn.Linear(hidden[1], outputs),
        )
        with torch.no_grad():
            self.net[-1].weight.mul_(0.06)
            self.net[-1].bias.zero_()

    def forward(self, x):
        # Keep this order in sync with the shader and motion_export.py.
        cols = [x[..., :20]]
        if self.inputs >= 24:
            cols.append(x[..., 32:36])
        if self.inputs >= 28:
            cols.append(x[..., 40:44])
        terms = x[..., 20:28]
        if self.phase:
            cols.extend(x[..., k:k+4] for k in range(44, 68, 4))
            terms = torch.cat([terms, x[..., 36:40], x[..., 68:88]], -1)
        elif self.outputs == 12:
            terms = torch.cat([terms, x[..., 36:40]], -1)
        f = torch.cat(cols, -1).clamp(0.0, 2.0) * 0.875
        weights = self.net(f)
        value = (weights.clamp(-0.91, 0.91) * terms.clamp(-0.75, 0.75)).sum(-1).clamp(-0.61, 0.61)
        delta = (value * x[..., 28]).clamp(-0.155, 0.155)
        return delta, weights


def unpack(batch):
    rows = batch.float()
    if rows.ndim != 2 or rows.shape[1] not in (ROWS, 3 * PHASE_WIDTH + 8):
        raise ValueError("unknown capture width")
    taps = rows[:, :-8].reshape(len(batch), 3, -1)
    return taps, rows[:, -8:]


def loss(net, batch, time, edge):
    taps, ref = unpack(batch)
    correction, weights = net(taps)
    # A triplet follows the same point to the previous frame, then one
    # pixel sideways in the current frame. The two masks are independent.
    error = (taps[..., 29] + correction - ref[:, :3]) * 255.0
    point = error[:, 0]
    flicker = (point - error[:, 1]) * ref[:, 3]
    gradient = (point - error[:, 2]) * ref[:, 4]

    def penalty(a, tail):
        return (a.square() + 0.64).sqrt() + tail * a.square()

    image = penalty(point, 0.011)
    motion = time * penalty(flicker, 0.006)
    detail = edge * penalty(gradient, 0.009)
    effort = 0.0026 * (correction[:, 0] * 255.0).square()
    return (image + motion + detail + effort).mean() + 0.012 * weights.square().mean()


@torch.no_grad()
def metrics(net, dataset):
    table = []
    for chunk in dataset.split(48000):
        x, ref = unpack(chunk.to(next(net.parameters()).device))
        c, _ = net(x)
        values = [ref[:, 3], ref[:, 4]]
        for y in (x[..., 29], x[..., 29] + c):
            e = (y - ref[:, :3]) * 255.0
            a = e[:, 0].abs()
            temporal = (e[:, 0] - e[:, 1]).abs() * ref[:, 3]
            edge = (e[:, 0] - e[:, 2]).abs() * ref[:, 4]
            values += [a, a.square(), (a >= 20).float(), temporal, edge]
        table.append(torch.stack(values, 1).sum(0))
    totals = torch.stack(table).sum(0).double().cpu().numpy()
    result = {}
    for arm, i in [("before", 2), ("after", 7)]:
        result[arm] = dict(
            zip(
                ("mae", "mse", "severe20", "temporal", "gradient"),
                (totals[i : i + 5] / np.array([len(dataset)] * 3 + list(np.maximum(1, totals[:2])))).tolist(),
            )
        )
    return result


def fit(args):
    torch.set_num_threads(1)
    torch.manual_seed(args.seed)
    torch.use_deterministic_algorithms(True)
    torch.backends.cuda.matmul.allow_tf32 = False
    phase = args.variant == "sample"
    arrays, identity, programs = dataset(args.samples, args.count, phase=phase, skip=args.skip)
    count = len(arrays[0])
    # The phase dataset is several GiB. Send one batch at a time.
    train, valid = (torch.from_numpy(a) for a in arrays)
    del arrays
    net = Model(args.variant, args.hidden, args.outputs).to(args.device)
    print(f"{args.variant} {count} training, {len(valid)} validation, {identity}", flush=True)
    optimizer = torch.optim.AdamW(net.parameters(), lr=0.006, weight_decay=0.002)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, T_max=args.steps, eta_min=0.00025)
    for i in range(args.steps):
        idx = torch.randint(0, count, (args.batch,), device=args.device)
        cost = loss(net, train.index_select(0, idx.cpu()).to(args.device), args.temporal, args.edge)
        optimizer.zero_grad(set_to_none=True)
        cost.backward()
        nn.utils.clip_grad_norm_(net.parameters(), 0.7, error_if_nonfinite=True)
        optimizer.step()
        scheduler.step()
        if (i + 1) % max(1, args.steps // 5) == 0:
            print(i + 1, float(cost.detach()), flush=True)
    result = metrics(net, valid)
    print(json.dumps(result))
    weights = {k: v.detach().cpu().numpy() for k, v in net.net.state_dict().items()}
    report = {k: v for k, v in vars(args).items() if k not in ("samples", "output")}
    if not args.skip:
        del report["skip"]
    report.update(metrics=result, samples=identity, programs=programs, torch=str(torch.__version__))
    with args.output.open("xb") as f:
        np.savez(f, **weights, report=json.dumps(report, sort_keys=True))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--device", default="cpu", choices=("cpu", "cuda"))
    parser.add_argument("--variant", default="ridge", choices=(*FEATURES, "sample"))
    parser.add_argument("--skip", nargs="+", default=[], choices=sorted(set(KINDS)),
                        help="Omit training families only, keep every validation example")
    parser.add_argument("--hidden", nargs=2, type=int, default=(12, 8))
    parser.add_argument("--outputs", type=int, default=8, choices=(8, 12, 32))
    parser.add_argument("--temporal", type=float, default=0.20)
    parser.add_argument("--edge", type=float, default=0.52)
    parser.add_argument("--steps", type=int, default=12000)
    parser.add_argument("--batch", type=int, default=4096)
    parser.add_argument("--seed", type=int, default=5186)
    parser.add_argument("--count", type=int, default=CASES)
    args = parser.parse_args()
    if (args.variant == "sample") != (args.outputs == 32):
        parser.error("the sample variant requires 32 outputs and vice versa")
    if not (
        0 < args.count <= CASES and min(args.batch, args.steps) > 0 and args.temporal >= 0 and args.edge >= 0
    ):
        parser.error("invalid training schedule")
    fit(args)
