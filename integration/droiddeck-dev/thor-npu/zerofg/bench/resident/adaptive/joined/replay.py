"""Resolve actual phase-offset inputs on Vulkan, then score real and generated pictures."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

import numpy as np

PHASE = Path(__file__).resolve().parents[5] / "ideas/neural_upscale/comparison/phase"
sys.path.insert(0, str(PHASE))
from evaluate import RGSS, WIRES, HUD, Trial, check, read, record, rms, sha
from fixtures import masks1080, overlays, paint, reference, world

H, W = 1080, 1920


def interpolate(exe, mode, frames):
    check(2 <= len(frames) <= 513 and frames.shape[1:] == (H, W, 4)
          and frames.dtype == np.uint8 and frames.flags.c_contiguous, "expected packed 1080p RGBA8")
    run = subprocess.run([exe, str(mode)], input=memoryview(frames).cast("B"),
                         stdout=subprocess.PIPE, timeout=180, check=True)
    check(len(run.stdout) == (len(frames)-1)*H*W*4, "wrong midpoint count")
    result = np.frombuffer(run.stdout, "u1").reshape(-1, H, W, 4)
    check(np.all(result[..., 3] == 255), "bad midpoint alpha")
    return result


def errors(a, m, b, ta, tm, tb):
    """One display interval A, generated midpoint, B. Arrays are signed RGB."""
    da, dm, db = a-ta, m-tm, b-tb
    blend = ((a+b+1)//2)-tm
    def any_rgb(x):
        return x[..., 0] | x[..., 1] | x[..., 2]

    severe = any_rgb(np.abs(dm) >= 64)
    baseline = any_rgb(np.abs(blend) >= 64)
    return dict(real_mae=float(np.abs(db).mean()), mid_mae=float(np.abs(dm).mean()),
                blend_mae=float(np.abs(blend).mean()), hold_mae=float(np.abs(a-tm).mean()),
                real_jump=rms(db-da), display_jump=float(np.hypot(rms(dm-da), rms(db-dm))/np.sqrt(2)),
                new_severe=int((severe & ~baseline).sum()), fixed_severe=int((baseline & ~severe).sum()),
                severe=int(severe.sum()), changed_pct=float(100*any_rgb(dm != blend).mean()))


def grade(endpoints, generated, targets, groups, regions):
    check(len(targets) == 2*len(groups)+1 and len(generated) == len(groups)
          and len(endpoints) == len(groups)+1, "misaligned references")
    result = {}
    for label, (box, mask) in regions.items():
        def crop(frame):
            rgb = frame[box][..., :3]
            return (rgb if mask is None else rgb[mask]).astype("i2")

        rows = []
        a, ta = crop(endpoints[0]), crop(targets[0])
        for k, mid in enumerate(generated):
            b, tm, tb = crop(endpoints[k+1]), crop(targets[2*k+1]), crop(targets[2*k+2])
            rows.append(errors(a, crop(mid), b, ta, tm, tb))
            a, ta = b, tb
        result[label] = dict(pixels=int(a.size//3), pairs=rows)
    return result


def positions(direction):
    # Seven warmup images, then one complete four-phase cycle per speed.
    return [0.0]*12 + [direction*.75*i for i in range(1, 5)] + [
        direction*(3 + 4.25*i) for i in range(1, 5)]


def ledger(first, count, case):
    check(case in ("spatial", "blind", "hybrid", "late"), "unknown phase case")
    return [record(i+int(case == "late"), draws=int(case in ("hybrid", "late")))
            for i in range(first, first+count)]


def analytic_regions(glyphs):
    # Keep the same fence region with or without optional compass and counter ink.
    fence = np.ones((1056-824, 912-48), bool)
    fence[856-824:926-824] = False
    fence[952-824:1028-824] = False
    regions = dict(masks1080(glyphs), cable=(np.s_[32:1032, 1016:1880], None),
                   fence=(np.s_[824:1056, 48:912], fence))
    for label, (mask, _, _) in zip(("solid", "translucent", "compass", "counter"), overlays(1080, glyphs)):
        box, expanded = regions[label]
        # Split by the native shape before applying opacity. Leave the soft fringe
        # out of both subregions, while retaining it in the original score.
        for suffix, part in (("ink", mask >= .8), ("halo", expanded & (mask <= .08))):
            if part.any():
                regions[label+"_"+suffix] = (box, part)
    return regions


def analytic_targets(direction, glyphs):
    pos = positions(direction)
    coords = [a+(b-a)*t for a, b in zip(pos[7:], pos[8:]) for t in (0, .5)] + [pos[-1]]
    refs = {x: reference(x, glyphs) for x in dict.fromkeys(coords)}
    return [refs[x] for x in coords], ["still"]*4+["slow"]*4+["pan"]*4


def run(args):
    trials = {"current": Trial(args.resolve, args.vertex, args.scratch)}
    if args.cross:
        trials["cross"] = Trial(args.cross, args.vertex, args.scratch)
    report = dict(vertex=sha(args.vertex), renderer=sha(args.renderer), modes=args.modes,
                  resolves={k: sha(v.exe) for k, v in trials.items()}, height=args.height, core=args.core,
                  glyphs=bool(args.glyphs), scenes={})

    def compare(name, first, inputs, targets, groups, regions):
        n = len(groups)+8
        truth = hashlib.sha256()
        for image in targets:
            truth.update(image)
        report["scenes"][name] = {"groups": groups, "truth_sha256": truth.hexdigest()}
        for variant, trial in trials.items():
            for case in ("spatial", "blind", "hybrid", "late"):
                if variant != "current" and case in ("spatial", "blind"):
                    continue
                rows = ledger(first, n, case)

                def score(resolved, trace):
                    expected = np.arange(n) >= 7 if rows[0][-1] else np.zeros(n, bool)
                    check(np.array_equal(trace[:, 1] == 8, expected), "wrong phase admission")
                    real = resolved[7:]
                    out = {}
                    for mode in args.modes:
                        mids = interpolate(args.renderer, mode, real)
                        out[str(mode)] = dict(sha256=hashlib.sha256(mids).hexdigest(),
                                              scores=grade(real, mids, targets, groups, regions))
                        del mids
                    return {"midpoints": out}

                trial.run(name+"-"+case, args.height, args.core, inputs[case == "spatial"], rows, score)

    if args.renders:
        h = args.height
        inputs = {off: read(args.renders/f"clip_still_{h}_{pattern}"/"input.rgba", 24, h)[:12]
                  for off, pattern in ((True, "off"), (False, "rgss4"))}
        check(all(np.array_equal(x[:4], x[4:8]) and np.array_equal(x[:4], x[8:])
                  for x in inputs.values()), "expected repeatable static cycle")
        check(not np.array_equal(inputs[False][0], inputs[False][1]), "missing phase response")
        target = read(args.renders/"truth_still_1080.rgba", 1)[0]
        compare("render", 1, inputs, [target]*9, ["still"]*4, {"wire": (WIRES, None), "hud": (HUD, None)})

    h = args.height
    masks = overlays(h, args.glyphs)
    boxes = analytic_regions(args.glyphs)
    for direction in ([1, -1] if args.reverse else [1]):
        pos = positions(direction)
        inputs = {}
        for off in (True, False):
            seq = np.empty((len(pos), h, h*16//9, 4), "u1")
            for i, x in enumerate(pos):
                seq[i] = world(h, (0, 0) if off else RGSS[i%4], x)
                paint(seq[i], masks)
            inputs[off] = seq
        # Never pass a reference or overlay mask to either renderer.
        targets, groups = analytic_targets(direction, args.glyphs)
        compare("forward" if direction == 1 else "reverse", 0, inputs, targets, groups, boxes)
        del targets, inputs, seq

    check(len({t.device for t in trials.values()}) == 1, "GPU changed across variants")
    check(report["renderer"] == sha(args.renderer) and report["vertex"] == sha(args.vertex)
          and all(sha(t.exe) == report["resolves"][k] for k, t in trials.items()), "binary changed during run")
    report.update(device=trials["current"].device, results={k: t.results for k, t in trials.items()})
    for key, row in report["results"]["current"].items():
        if key.endswith("-hybrid"):
            for case in ("blind", "late"):
                control = report["results"]["current"][key.removesuffix("hybrid")+case]
                check(row["input_sha256"] == control["input_sha256"], "control changed input pixels")
        if args.cross and key in report["results"]["cross"]:
            alt = report["results"]["cross"][key]
            check(row["input_sha256"] == alt["input_sha256"] and row["rows"] == alt["rows"]
                  and all(a[:4] == b[:4] for a, b in zip(row["trace"], alt["trace"])),
                  "variant changed inputs, phases or camera decisions")
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ("resolve", "vertex", "renderer", "out"):
        p.add_argument(arg, type=Path)
    p.add_argument("--height", type=int, choices=(540, 720), default=720)
    p.add_argument("--core", choices=("lite", "off"), default="lite")
    p.add_argument("--modes", choices=("69", "70", "70-edge"), nargs="+", default=["70"])
    p.add_argument("--reverse", action="store_true")
    for arg in ("cross", "renders", "glyphs", "scratch"):
        p.add_argument("--"+arg, type=Path)
    args = p.parse_args()
    check(not args.out.exists() and len(set(args.modes)) == len(args.modes), "fresh output and unique modes required")
    args.renderer = args.renderer.resolve()
    data = run(args)
    with args.out.open("x", encoding="utf8") as f:
        json.dump(data, f, indent=2, allow_nan=False)


if __name__ == "__main__":
    main()
