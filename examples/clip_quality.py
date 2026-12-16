"""Check short frame-generation sequences against the scalar footage scorer.

Record an input and renderer hash along with exact per-frame scores. Verify by
rendering the spaced endpoints again, this time through the generate command.
The reference stays outside that command. See clip_quality.md for examples.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import subprocess

import numpy as np


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def sequence(source, generated, factor, n):
    """Interleave pair-major synthesis with the real endpoints and truncate."""
    require(factor in (2, 3, 4) and factor < n <= len(source), "invalid span")
    pairs = (n-2)//factor+1
    require(pairs*factor < len(source), "missing last endpoint")
    require(source.dtype == generated.dtype == np.uint8 and
            generated.shape == (pairs, factor-1, *source.shape[1:]), "wrong number or type of frames")
    # A window can end on its final real endpoint or partway through a pair.
    out = np.empty((n, *source.shape[1:]), dtype=np.uint8)
    out[::factor] = source[:n:factor]
    for phase in range(1, factor):
        target = out[phase::factor]
        target[:] = generated[:len(target), phase-1]
    require(np.array_equal(out[::factor], source[:n:factor]), "changed real frames")
    return out


def render(exe, source, mode, factor, n):
    pairs = (n-2)//factor+1
    original = source[:pairs*factor+1:factor]
    require(len(original) == pairs+1, "endpoint count")
    result = subprocess.run([str(exe.resolve()), "generate", str(factor), str(mode)],
                            input=original.tobytes(), stdout=subprocess.PIPE, check=True)
    return np.frombuffer(result.stdout, dtype=np.uint8).reshape(pairs, factor-1, *source.shape[1:])


def metric_input(source, out, factor):
    rgb = np.ascontiguousarray(out[..., :3])
    ref = np.ascontiguousarray(source[:len(out), ..., :3])
    require(rgb.dtype == ref.dtype == np.uint8 and rgb.shape == ref.shape and
            np.array_equal(rgb[::factor], ref[::factor]), "unaligned real frames")
    err = np.abs(rgb.astype(np.int16)-ref)[np.arange(len(rgb)) % factor != 0]
    return ref, rgb, float(err.mean()), float(100*(err.max(axis=-1) >= 64).mean())


def schedule(count, gap):
    """Times of real endpoint pairs and the generated slots that will be shown."""
    return [(i - i % gap, i % gap) for i in range(count) if i % gap]


def read_scores(text, count, gap, candidate, pixels):
    """Validate the exact two-mode schedule emitted by footage score 1 1 GAP."""
    rows = iter(csv.DictReader(text.splitlines()))
    result = []
    for start in range(0, count-1, gap):
        first = len(result)
        for mode in (candidate-1, candidate):
            for phase in range(1, gap):
                row = next(rows, None)
                key = (start, gap, phase, mode)
                require(row and tuple(int(row[k]) for k in ("frame", "gap", "phase", "mode")) == key,
                        ("missing or misplaced score", key))
                error, severe, changed = (int(row[k]) for k in ("abs", "large", "changed"))
                require(0 <= severe <= pixels and severe*64 <= error <= pixels*765 and
                        0 <= changed <= pixels, ("invalid pixel totals", key))
                if start+phase >= count:
                    continue
                if mode == candidate-1:
                    require(changed == 0, ("nonzero baseline", key))
                    result.append(dict(frame=start, gap=gap, phase=phase))
                entry = result[first+phase-1]
                require((entry["frame"], entry["phase"]) == (start, phase), "pair ordering")
                entry[f"abs{mode}"] = error
                entry[f"large{mode}"] = severe
                if mode == candidate:
                    entry["changed"] = changed
    require(next(rows, None) is None, "extra score rows")
    return result


def grid_metrics(ref, rgb, gap):
    """Sum jumps of signed luma error and measure the worst raw 32 px square.

    Each jump belongs to the later coordinate modulo 32, along the axis
    of the difference. Luma is R+2G+B in integer units. Normalize each
    sum by 16 times its own edge count. Temporal edges include every real
    frame. The spatial sums and RGB patches cover generated images only.
    """
    n, h, w, c = ref.shape
    require(ref.shape == rgb.shape and c == 3 and ref.dtype == rgb.dtype == np.uint8 and
            min(h, w) >= 32 and not (h % 8 or w % 8) and gap in (2, 3, 4) and n > 1,
            "unexpected grid input")
    require(np.array_equal(ref[::gap], rgb[::gap]), "real frames changed")
    # Place windows every 16 pixels plus a final full window against
    # each far edge. Both supported picture heights are multiples of 8.
    ys = list(range(0, h//8-4, 2)) + [h//8-4]
    xs = list(range(0, w//8-4, 2)) + [w//8-4]
    bins = np.zeros(32, dtype=np.int64)
    temporal = 0
    worst = -1
    prev = np.zeros((h, w), dtype=np.int16)
    for t in range(1, n):
        if t % gap == 0:
            temporal += int(np.square(prev, dtype=np.int32).sum(dtype=np.int64))
            prev.fill(0)
            continue
        d = rgb[t].astype(np.int16)-ref[t]
        y = d[..., 0]+2*d[..., 1]+d[..., 2]
        temporal += int(np.square(y-prev, dtype=np.int32).sum(dtype=np.int64))
        prev = y
        for axis in (0, 1):
            delta = np.diff(y, axis=axis)
            energy = np.square(delta, dtype=np.int32).sum(axis=1-axis, dtype=np.int64)
            aligned = np.zeros((len(energy)+32)//32*32, dtype=np.int64)
            aligned[1:len(energy)+1] = energy
            bins += aligned.reshape(-1, 32).sum(axis=0)
        cells = np.abs(d).reshape(h//8, 8, w//8, 8, 3).sum(axis=(1, 3, 4), dtype=np.int64)
        # Integral image over the small cell grid.
        s = np.zeros((h//8+1, w//8+1), dtype=np.int64)
        s[1:, 1:] = cells.cumsum(axis=0).cumsum(axis=1)
        sums = s[4:, 4:]-s[4:, :-4]-s[:-4, 4:]+s[:-4, :-4]
        s = sums[ys, :][:, xs]
        i, j = divmod(int(s.argmax()), len(xs))
        if s[i, j] > worst:
            worst = int(s[i, j])
            frame, row, col = t, 8*ys[i], 8*xs[j]
    return dict(temporal=temporal, patch_abs=worst, patch_t=frame, patch_x=col, patch_y=row,
                **{f"grid{k}": int(z) for k, z in enumerate(bins)})


def grid_summary(raw, height, width, frames, gap):
    """Convert the integer sums to RMS error jumps and mean patch error."""
    generated = frames - 1 - (frames - 1) // gap
    rms = []
    for k in range(32):
        # The first edge ends at 1. Bin zero starts at 32, not 0.
        columns = len(range(k or 32, width, 32))
        rows = len(range(k or 32, height, 32))
        edges = generated * (height * columns + width * rows)
        rms.append((raw[f"grid{k}"] / (16 * edges)) ** .5 if edges else None)
    return dict(grid_rms=rms, temporal_rms=(raw["temporal"] / (16 * (frames-1)*height*width)) ** .5,
                patch_mae=raw["patch_abs"] / (3 * 32 * 32))


def trace_digest(details, trace):
    """Bind a full scorer trace to its renderer, input and window."""
    payload = json.dumps([details, trace], sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(payload.encode("ascii")).hexdigest()


def unpack(receipt):
    """Read either the original compact receipt or an extended one."""
    saved = json.loads(receipt.read_text(encoding="utf-8"))
    scores = saved.pop("scores")
    trace = saved.pop("trace", None)
    if trace is not None:
        require(saved.pop("trace_sha256", None) == trace_digest(saved, trace), "trace checksum")
        h = saved["height"]
        require(read_scores(trace, saved["frames"], saved["gap"], saved["candidate"],
                            h * (h*16//9)) == scores, "trace and scores differ")
    return saved, scores, trace


def replay(src, exe, candidate, gap, count, expected, evaluate=None, grid=False):
    """Compare the same temporal interval including every real frame."""
    require(gap in (2, 3, 4) and gap < count <= len(src), "invalid window")
    require(src.dtype == np.uint8 and src.ndim == 4 and src.shape[-1] == 4, "expected RGBA8")
    frames = np.arange(count)
    generated = frames[frames % gap != 0]
    rows = expected
    require(all(r["gap"] == gap for r in rows) and
            [(r["frame"], r["phase"]) for r in rows] == schedule(count, gap), "frame schedule")
    outputs = []
    for mode in (candidate-1, candidate):
        supply = render(exe, src, mode, gap, count)
        seq = sequence(src, supply, gap, count)
        del supply
        ref, rgb, mae, b64 = metric_input(src, seq, gap)
        del seq
        for t, r in zip(generated, rows, strict=True):
            delta = np.abs(rgb[t].astype(np.int16)-ref[t])
            require(int(delta.sum()) == r[f"abs{mode}"] and
                    int((delta.max(axis=2) >= 64).sum()) == r[f"large{mode}"],
                    ("different synthesis", gap, t, mode))
        outputs.append((rgb, mae, b64))
    changes = np.any(outputs[0][0] != outputs[1][0], axis=-1).sum(axis=(1, 2))
    require(not changes[::gap].any() and
            changes[generated].tolist() == [r["changed"] for r in rows],
            "different changed frames")
    base = dict(gap=gap, frames=count, generated=len(rows), changed=int(np.count_nonzero(changes)),
                pixels=int(changes.sum()), reference=hashlib.sha256(ref).hexdigest())
    for side, (rgb, mae, b64) in enumerate(outputs):
        values = [""]*7
        if evaluate and base["changed"]:
            (variant, values), = evaluate(ref, rgb)
            require(variant == 5, "expected CGVQM 5")
            values = [float(x) for x in values]
            require(np.isfinite(values).all(), "nonfinite metric")
        metrics = dict(zip(("qmean", "qmin", "worst32", "mean32", "left", "middle", "right"),
                           values, strict=True))
        if grid:
            raw = grid_metrics(ref, rgb, gap)
            metrics.update(raw)
            metrics.update(grid_summary(raw, *ref.shape[1:3], count, gap))
        yield dict(base, mode=candidate-1+side, rgb=mae, b64=b64,
                   sha256=hashlib.sha256(rgb).hexdigest(), **metrics)


def window(path, height, count, gap):
    """Read just the needed prefix, including the closing real endpoint."""
    require(height in (720, 1080) and gap in (2, 3, 4) and gap < count <= 37, "invalid geometry")
    needed = ((count-2)//gap+1)*gap+1
    size = height*(height*16//9)*4
    require(path.stat().st_size % size == 0, "partial input frame")
    data = np.fromfile(path, dtype=np.uint8, count=needed*size)
    require(data.size == needed*size, f"need {needed} complete input frames")
    return data.reshape(needed, height, height*16//9, 4)


def run(action, exe, path, receipt, height, gap, count, candidate, evaluate=None, grid=False, trace=False):
    """Produce a local receipt, or replay an existing receipt and return two scores."""
    require(44 <= candidate <= 68, "unsupported adjacent modes")
    require(not trace or action == "record", "--trace is only for record")
    require(not grid or action == "verify", "--grid is only for verify")
    src = window(path, height, count, gap)
    details = dict(schema=1, height=height, frames=count, gap=gap, candidate=candidate,
                   renderer=digest(exe), input_sha256=hashlib.sha256(src).hexdigest())
    if action == "record":
        require(not receipt.exists(), "choose a new receipt")
        process = subprocess.run([str(exe.resolve()), "score", "1", "1", str(gap),
                                  str(candidate-1), str(candidate)],
                                 input=src.tobytes(), stdout=subprocess.PIPE, check=True)
        text = process.stdout.decode("ascii")
        scores = read_scores(text, count, gap, candidate, src.shape[1]*src.shape[2])
        record = dict(details, scores=scores)
        if trace:
            record.update(trace=text, trace_sha256=trace_digest(details, text))
        require(digest(exe) == details["renderer"], "renderer changed")
        with receipt.open("x", encoding="utf-8", newline="\n") as stream:
            json.dump(record, stream, indent=2)
            stream.write("\n")
        return details

    require(action == "verify", "unknown action")
    saved, expected, _ = unpack(receipt)
    require(saved == details, "source, renderer or settings differ from the receipt")
    results = list(replay(src, exe, candidate, gap, count, expected, evaluate, grid))
    require(digest(exe) == details["renderer"], "renderer changed")
    return dict(details, results=results)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("record", "verify"))
    parser.add_argument("renderer", type=Path)
    parser.add_argument("source", type=Path, help="tightly packed RGBA8, 16:9")
    parser.add_argument("receipt", type=Path)
    parser.add_argument("--height", type=int, choices=(720, 1080), default=720)
    parser.add_argument("--gap", type=int, choices=(2, 3, 4), required=True)
    parser.add_argument("--frames", type=int, required=True, help="displayed window, up to 37 frames")
    parser.add_argument("--candidate", type=int, default=64, help="compare N-1 with N")
    parser.add_argument("--trace", action="store_true", help="record the full score CSV for clip_chain.py")
    parser.add_argument("--grid", action="store_true", help="verify spatial and temporal error jumps and 32 px patches")
    args = parser.parse_args()
    result = run(args.action, args.renderer, args.source, args.receipt, args.height,
                 args.gap, args.frames, args.candidate, grid=args.grid, trace=args.trace)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
