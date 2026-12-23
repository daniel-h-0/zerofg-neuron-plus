"""Run all four cyclic label assignments through SR and FG without changing pixels."""
import argparse
import json
import hashlib
from pathlib import Path
import re

import numpy as np
from replay import Trial, RGSS, WIRES, HUD, record, sha, grade, read, check, interpolate, rms
from identity import identity


def probe(inputs, start, pattern):
    """What would two admitted groups report? No effect on phase admission or pixels."""
    n, h, w, channels = inputs.shape
    check(n >= 10 and h >= 135 and w >= 240 and channels == 4, "incomplete phase probe")
    i, j = (h-135)//2, (w-240)//2
    rgb = inputs[:10, i:i+135, j:j+240, :3].astype("f")
    y = .299*rgb[..., 0]+.587*rgb[..., 1]+.114*rgb[..., 2]
    offsets = np.array([record(t, pattern)[2:4] for t in range(4)])/16.
    groups, votes = [], []
    for head in (0, 5):
        evidence = identity.observe(y[head:head+5])
        gain = identity.scalar_gain(evidence, start+head, offsets)
        decision = identity.decide(evidence, start+head, offsets)
        votes.append(decision)
        groups.append(dict(gain=gain, vote=decision.vote, order=decision.order, reason=decision.reason))
    return dict(groups=groups, confirmed=identity.confirm(*votes))


def capture(folder):
    notes = (folder/"meta.txt").read_text(encoding="ascii").splitlines()[:4]
    images, first = [], None
    for i, line in enumerate(notes):
        m = re.search(r"locked=1 .*?fidx=(\d+) pid=(\d+) j=\(([-.\d]+),([-.\d]+)\)", line)
        check(m is not None and f"idx={i:02d} " in line, "missing capture phase")
        t = int(m[1])
        if first is None:
            first = t
        check(t == first+i and int(m[2]) == t%4 and (float(m[3])*16, float(m[4])*16) == RGSS[t%4],
              "unexpected RGSS order")
        images.append(read(folder/f"in_{i:02d}.rgba", 1, 720)[0])
    check(len(images) == 4, "missing capture")
    return np.stack(images), first


def study(t, name, inputs, start, pattern, renderer, truth=None):
    h = inputs.shape[1]

    def score(a, trace):
        check(np.all(trace[7:, 1] == 8), "missing lock")
        real = a[7:]
        mid = interpolate(renderer, "70", real)
        result = dict(mid_sha256=hashlib.sha256(mid).hexdigest(),
                      probe=probe(inputs, start+lag, pattern))
        if truth is not None:
            result["regions"] = grade(real, mid, [truth]*9, ["hold"]*4,
                                      {"wire": (WIRES, None), "hud": (HUD, None)})
        else:
            # No independent reference for the capture. Score variation only.
            errors = []
            for i, m in enumerate(mid):
                d = m[..., :3].astype("i2")
                for k in (i, i+1):
                    residual = d-real[k, ..., :3]
                    errors.append((rms(residual), int(np.abs(residual).max())))
            result.update(display_jump=float(np.sqrt(np.square([x for x, _ in errors]).mean())),
                          display_peak=max(y for _, y in errors))
        return result

    for lag in range(4):
        t.run(f"{name}-{lag}", h, "lite", inputs,
              [record(start+i+lag, pattern=pattern) for i in range(12)], score)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ("resolve", "vertex", "renderer", "out"):
        p.add_argument(arg, type=Path)
    p.add_argument("--renders", type=Path)
    p.add_argument("--gloom", type=Path)
    p.add_argument("--scratch", type=Path)
    args = p.parse_args()
    check(not args.out.exists() and (args.gloom or args.renders), "need fresh output and an input")
    pins = [sha(f) for f in (args.resolve, args.vertex, args.renderer)]
    t = Trial(args.resolve, args.vertex, args.scratch)
    if args.gloom:
        frames, first = capture(args.gloom)
        study(t, "gloom-loop", np.tile(frames, (3, 1, 1, 1)), first, 1, args.renderer.resolve())
    if args.renders:
        truth = read(args.renders/"truth_still_1080.rgba", 1)[0]
        for h in (540, 720):
            for name, pattern in (("rgss4", 1), ("grid2x2", 5)):
                frames = read(args.renders/f"clip_still_{h}_{name}"/"input.rgba", 24, h)[:12]
                check(np.array_equal(frames[:8], frames[4:]), "expected repeated quartet")
                study(t, f"{h}-{name}", frames, 1, pattern, args.renderer.resolve(), truth)
    check(pins == [sha(f) for f in (args.resolve, args.vertex, args.renderer)], "binary changed during run")
    with args.out.open("x", encoding="utf8") as f:
        json.dump(dict(device=t.device, vertex=pins[1], renderer=pins[2],
                       resolve=pins[0], results=t.results), f, indent=2, allow_nan=False)


if __name__ == "__main__":
    main()
