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


def replay(src, exe, candidate, gap, count, expected, evaluate=None):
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


def run(action, exe, path, receipt, height, gap, count, candidate, evaluate=None):
    """Produce a local receipt, or replay an existing receipt and return two scores."""
    require(44 <= candidate <= 65, "unsupported adjacent modes")
    src = window(path, height, count, gap)
    details = dict(schema=1, height=height, frames=count, gap=gap, candidate=candidate,
                   renderer=digest(exe), input_sha256=hashlib.sha256(src).hexdigest())
    if action == "record":
        require(not receipt.exists(), "choose a new receipt")
        process = subprocess.run([str(exe.resolve()), "score", "1", "1", str(gap),
                                  str(candidate-1), str(candidate)],
                                 input=src.tobytes(), stdout=subprocess.PIPE, check=True)
        scores = read_scores(process.stdout.decode("ascii"), count, gap, candidate,
                             src.shape[1]*src.shape[2])
        require(digest(exe) == details["renderer"], "renderer changed")
        with receipt.open("x", encoding="utf-8", newline="\n") as stream:
            json.dump(dict(details, scores=scores), stream, indent=2)
            stream.write("\n")
        return details

    require(action == "verify", "unknown action")
    saved = json.loads(receipt.read_text(encoding="utf-8"))
    expected = saved.pop("scores")
    require(saved == details, "source, renderer or settings differ from the receipt")
    results = list(replay(src, exe, candidate, gap, count, expected, evaluate))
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
    args = parser.parse_args()
    result = run(args.action, args.renderer, args.source, args.receipt, args.height,
                 args.gap, args.frames, args.candidate)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
