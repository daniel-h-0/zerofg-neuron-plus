"""Keep the NPU trial's last hidden filter directions away from int8 ties.

Use the exported table, including the centering of the first convolution.
Only for the factorized, fixed-hidden trial. No change to KnotModel or QNN.
Check scale dependence of the integer directions, not the output or the head.
"""

import argparse
import hashlib
import json
import subprocess
from pathlib import Path

import htp
import numpy as np

SIDE = (6, 16, 16, 3, 3)
AXES = (1, 2, 3)


def inspect_model(m):
    """Previous gains in binary64. KnotModel stores the computed norms,
    independent of the rounded weights and any centering correction.
    """
    dims = [(6, 32, 1, 5, 5), (6, 16, 32, 3, 3), SIDE]
    for i, shape in enumerate(dims):
        t = np.asarray(m[f"w.{i}"])
        if (
            t.shape != shape
            or t.dtype != np.float32
            or not np.isfinite(t).all()
            or abs(t).max() > 100
        ):
            raise ValueError(f"unexpected hidden table {i}")
    prev = np.ones(1)
    for i in (0, 1):
        t = m[f"w.{i}"]
        if t[1:].any():
            raise ValueError("first two filters must be fixed for every sharpening")
        h = t[0] * prev[None, :, None, None]
        prev = np.sqrt(np.sum(h * h, axis=AXES))
        if prev.min() < 0.01 or prev.max() > 1024:
            raise ValueError("unexpected norm")
    return (m["w.2"].astype(np.float64), prev[None, :, None, None])


def directions(w):
    """Estimate one scalar per term and channel. Charge all residuals as error."""
    d = w[0]
    norm = np.sum(d * d, axis=AXES)
    if np.min(norm) < 1e-4:
        raise ValueError("empty channel")
    gain = np.sum(d * w, axis=(2, 3, 4)) / norm
    gain[0] = 1
    if abs(gain).max() > 4:
        raise ValueError("unexpected gain")
    one, x, y, dial, arc, tilt = gain
    # Cubic in m=(tx+ty)/2. The curve lies inside its Bernstein hull.
    end = one + x + y
    ctrl = [
        one,
        one + (x + y + 4 * (arc - tilt)) / 3,
        end - (x + y - 4 * (arc + tilt)) / 3,
        end,
    ]
    # tx-ty in [-1,1]. Include the worst dial position, then allow
    # 1e-5 per unit coefficient for constructing the binary32 terms.
    low = (
        np.min(ctrl, axis=0)
        - 0.5 * abs(x - y)
        + np.minimum(dial, 0)
        - 1.0e-5 * abs(gain).sum(0)
    )
    if np.min(low) < 0.01:
        raise ValueError("cannot bound gain away from zero")
    return gain, low


def measure(m):
    w, b = inspect_model(m)
    gain, low = directions(w)
    target = w[0] * b
    peak = np.max(abs(target), axis=AXES, keepdims=True)
    if peak.min() < 0.01:
        raise ValueError("near-zero filter")
    codes = (127 * target) / peak
    margin = 0.5 - abs(codes - np.rint(codes))
    # Round to nearest binary32 with ordinary multiply/add or FMA.
    # In the first two layers the longest sum has 288 positive terms.
    # With u=2^-24 allow 16 ppm for both square roots and both sums
    # (including the preceding multiplies). Allow 1 ppm for multiplying
    # by that gain. Five multiply-add pairs cost < 1 ppm of sum |w|.
    approx = gain[:, :, None, None, None] * w[0]
    tail = np.sum(abs(w - approx), axis=0)
    radius = (tail + 1.0e-6 * np.sum(abs(w), axis=0)) * 1.0001
    # Divide through by the common positive gain. Include the previous
    # norms and residual terms. Slack covers tiny underflowed values.
    error = 1.7e-5 * abs(target) + radius * b / low[:, None, None, None] + 1.0e-12
    highest = error.max(axis=AXES, keepdims=True)
    if (highest >= peak).any():
        raise ValueError("uncertain peak")
    # In exact arithmetic the last normalization cancels. Allow 0.00012
    # int8 levels in addition for the roundings of v/g, peak/g, peak/127
    # and the final division. A tie itself does not pass.
    budget = (127 * error + abs(codes) * highest) / (peak - highest) + 0.00012
    slack = margin - budget
    where = np.unravel_index(np.argmin(slack), slack.shape)
    return {
        "considered": int(slack.size),
        "unresolved": int((slack <= 0).sum()),
        "worst_oi_yx": list(map(int, where)),
        "min_gain_bound": float(low.min()),
        "min_margin": float(margin.min()),
        "max_budget": float(budget.max()),
        "min_slack": float(slack.min()),
        "codes_sha256": hashlib.sha256(
            np.rint(codes).astype(np.int8).transpose(2, 3, 1, 0).tobytes()
        ).hexdigest(),
    }


def adjust(m, pad=0.014):
    """Keep the rounded directions and both the peak and L2 norm in real
    arithmetic. Share a tiny norm correction over taps far from ties.
    The decimal export and final build must still be checked independently.
    """
    if not 0.002 <= pad <= 0.05:
        raise ValueError("choose between 0.002 and 0.05 int8 levels")
    w, b = inspect_model(m)
    gain, _ = directions(w)
    if not np.allclose(
        w, gain[:, :, None, None, None] * w[0], rtol=1.0e-6, atol=1.0e-8
    ):
        raise ValueError("third table was not trained with common directions")
    v = w[0] * b
    peak = np.max(abs(v), axis=AXES, keepdims=True)
    q = 127 * v / peak
    exact = np.rint(q)
    r = exact + np.clip(q - exact, pad - 0.5, 0.5 - pad)
    keep = (np.abs(r - exact) < 0.32) & (np.abs(r) < 125)
    room = np.sum((r * keep) ** 2, axis=AXES, keepdims=True)
    if not np.all(room > 1):
        raise ValueError("insufficient room to restore norm")
    offset = np.sum(q * q - r * r, axis=AXES, keepdims=True)
    r = np.where(keep, r * np.sqrt(1 + offset / room), r)
    if np.any(np.rint(r) != exact) or np.max(abs(r - exact)) > 0.5 - pad + 1.0e-9:
        raise ValueError("would change nominal codes or violate margin")
    fresh = r * (peak / 127) / b
    # Reconstruct only the last hidden table. The head remains as trained.
    changed = (gain[:, :, None, None, None] * fresh).astype(np.float32)
    result = dict(m)
    result["w.2"] = changed
    before = measure(m)
    after = measure(result)
    if after["unresolved"] or before["codes_sha256"] != after["codes_sha256"]:
        raise ValueError("insufficient rounding margin")
    actual = b * changed[0]
    report = {
        "before": before,
        "after": after,
        "pad": pad,
        "nudged": int(np.sum(abs(q - exact) > 0.5 - pad)),
        "max_nudge": float(np.max(abs(q - 127 * actual / peak))),
        "relative_norm": float(
            np.max(
                abs(np.sqrt(np.sum(actual**2, axis=AXES) / np.sum(v**2, axis=AXES)) - 1)
            )
        ),
        "relative_peak": float(
            np.max(abs(np.max(abs(actual), axis=AXES, keepdims=True) / peak - 1))
        ),
    }
    return result, report


def samples(count, seed):
    """Probe both axes from 1 pixel up to native, even outside the display profiles."""
    if count < 1:
        raise ValueError("positive sample count required")
    rng = np.random.default_rng(seed)
    output = rng.integers([16, 16], [8193, 8193], size=(count, 2))
    common = np.array([[1920, 1080], [1280, 720], [2560, 1440], [3840, 2160]])
    output[::3] = common[rng.integers(4, size=len(output[::3]))]
    size = rng.integers(1, output + 1)
    size[1::7] = output[1::7]
    size[2::7, 0] = output[2::7, 0]
    size[3::7, 1] = output[3::7, 1]
    part = output[4::7]
    size[4::7] = part - rng.integers(0, part // 9 + 1)
    part = output[5::7]
    size[5::7] = rng.integers(2, 9, (len(part), 1)) * part // 8
    sharp = rng.integers(0, 101, size=count)
    sharp[::6], sharp[1::6], sharp[2::6] = 0, 10, 100
    return np.column_stack([size, output, sharp]).astype("<i8")


def probe(exe, header, data):
    """Compare every row, independently, to a single 960 x 540 preparation."""
    import kernel_steps

    fingerprint = hashlib.sha256(exe.read_bytes()).hexdigest()
    kernel_steps.verify(exe, header)
    sizes = (800, 4608, 2304, 64)
    stride = sum(sizes)
    first = None
    changes = np.zeros(4, dtype=np.int64)
    totals = np.zeros(4, dtype=np.int64)
    examples = [None] * 4
    for i in range(0, len(data), 1024):
        batch = data[i : i + 1024]
        text = "960 540 1920 1080 0 1\n" + "".join(
            " ".join(map(str, row)) + " 0\n" for row in batch
        )
        buf = subprocess.check_output([exe, "--codes"], input=text.encode("ascii"))
        if len(buf) != stride * (len(batch) + 1):
            raise ValueError("incorrect weight count")
        if first is None:
            first = buf[:stride]
        if first != buf[:stride]:
            raise ValueError("unstable reference preparation")
        rows = np.frombuffer(buf, dtype=np.int8).reshape(-1, stride)
        if rows.min() < -127 or rows[:, :800].reshape(-1, 25, 32).sum(axis=1).any():
            raise ValueError("invalid int8 weights or first-layer offset")
        offset = 0
        for j, length in enumerate(sizes):
            block = rows[:, offset : offset + length]
            delta = np.count_nonzero(block[1:] != block[:1], axis=1)
            changes[j] += np.count_nonzero(delta)
            totals[j] += delta.sum()
            if examples[j] is None and delta.any():
                examples[j] = batch[np.flatnonzero(delta)[0]].tolist()
            offset += length
    if not first or fingerprint != hashlib.sha256(exe.read_bytes()).hexdigest():
        raise ValueError("empty sample or changed probe")
    return {
        "probe": fingerprint,
        "anchor": [
            hashlib.sha256(first[i : i + length]).hexdigest()
            for i, length in zip([0, *np.cumsum(sizes)[:-1]], sizes, strict=True)
        ],
        "different_cases": changes.tolist(),
        "different_codes": totals.tolist(),
        "first": examples,
    }


def compare(header, programs, count, seed):
    initial = hashlib.sha256(header.read_bytes()).hexdigest()
    row = measure(htp.read(header))
    row["header"] = initial
    if programs:
        data = samples(count, seed)
        row["sampling"] = {
            "count": count,
            "seed": seed,
            "sha256": hashlib.sha256(data.tobytes()).hexdigest(),
        }
        rows = row["builds"] = [probe(exe, header, data) for exe in programs]
        row["stable"] = all(
            x["anchor"][:3] == rows[0]["anchor"][:3]
            and x["anchor"][2] == row["codes_sha256"]
            and not any(x["different_cases"][:3])
            for x in rows
        )
    if initial != hashlib.sha256(header.read_bytes()).hexdigest():
        raise ValueError("header changed during measurement")
    return row


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("header", type=Path)
    p.add_argument("--output", type=Path)
    p.add_argument(
        "--probe",
        type=Path,
        action="append",
        help="kernel_steps executable, repeat for multiple builds",
    )
    p.add_argument("--count", type=int, default=32768)
    p.add_argument("--seed", type=int, default=1786432)
    a = p.parse_args()
    row = compare(a.header, [f.resolve() for f in a.probe or []], a.count, a.seed)
    line = json.dumps(row, indent=2, allow_nan=False)
    if a.output:
        with a.output.open("x") as f:
            f.write(line + "\n")
    print(line)
    if row["unresolved"] or not row.get("stable", True):
        raise SystemExit(1)
