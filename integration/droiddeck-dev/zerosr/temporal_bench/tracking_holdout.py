"""Challenge the actual tracker on unseen renders with registered ground truth.

Use the same source, projection offsets and arrival order for every build.
Keep each response with the picture that generated it. Score the corresponding
target on every frame, excluding transitions across skips from motion RMS.
Regenerate under a temporary directory. Only the audit records are retained.
"""

import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from types import SimpleNamespace

import hitches
import numpy as np
from readback import rotation

_path = sys.path.copy()
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "spatial"))
try:
    import pairs
    import qualify
finally:
    sys.path[:] = _path

OUT = (1344, 756)
SIZES = ((672, 378), (896, 504), (731, 411), (539, 303), (1213, 682), (992, 613))
CAMERAS = (
    ("town_strafe", 139321, 56),
    ("forest_pan", 139667, 41),
    ("scrub_turn", 140051, 30),
    ("mix_stopgo", 140263, 76),
)
COUNT = hitches.SHORT
EVENTS = ("centered", "clean", *hitches.SECONDARY)
OUTPUT = ("err", "flick2", "detail", "flick")


def shape(size):
    return "x".join(map(str, size))


def mapping(event, index):
    if event not in EVENTS:
        raise ValueError("unknown presentation order")
    if event in hitches.SECONDARY:
        return hitches.secondary(event, index, COUNT)
    return list(range(COUNT))


def scenarios():
    for camera in range(len(CAMERAS)):
        for j, size in enumerate(SIZES):
            for covered in (False, True):
                yield camera, size, covered, camera * len(SIZES) + j


def texture(camera, render, folder):
    scene, seed, fps = CAMERAS[camera]
    args = SimpleNamespace(render=render.resolve(), seeds={scene: seed})
    destination = folder / "tex"
    destination.mkdir()
    subprocess.run(
        [sys.executable, "-c", pairs.PATCH, str(seed), pairs.TEXTURES, destination],
        stdout=sys.stderr,
        check=True,
    )
    return args, scene, fps


def inputs(args, scene, fps, size, covered, jitter, folder, truth):
    iw, ih = size
    factor = 2 if covered else 1
    # The renderer opens the three target files even when truth=0.
    scratch = folder / "inputs"
    if not scratch.exists():
        scratch.mkdir()
        (scratch / "tex").symlink_to(
            (folder / "tex").resolve(), target_is_directory=True
        )
    qualify.render(
        args,
        scene,
        (iw * factor, ih * factor),
        scratch,
        truth=truth,
        aa=covered,
        frames=COUNT,
        jitter=jitter,
        fps=fps,
        output=OUT,
    )
    files = ["in.rgba", "labels.txt"]
    if truth:
        files.extend(("truth.rgba", "id.bin", "flow.bin"))
    for name in files:
        (scratch / name).replace(folder / name)
    return {name: hitches.sha(folder / name) for name in ("in.rgba", "labels.txt")}


def replies(folder, worker, size):
    width, height = size
    source = np.memmap(folder / "in.rgba", "u1", "r").reshape(COUNT, height, width, 4)
    luminance = folder / "y"
    with luminance.open("wb") as raw:
        for f in source:
            qualify.luma(f).tofile(raw)
    output = folder / "knots"
    with luminance.open("rb") as src, output.open("wb") as dst:
        subprocess.run(
            [worker.resolve(), str(width), str(height), *map(str, OUT), "0"],
            stdin=src,
            stdout=dst,
            cwd=folder,
            check=True,
        )
    if output.stat().st_size != source.size:
        raise ValueError("wrong number of knot replies")
    return hitches.sha(output)


def entries(event):
    yield "full", "full", False
    for key in ("r6", "r7"):
        if event == "centered" and key == "r6":
            continue
        yield key + "_gpu", key, False
        yield key + "_npu", key, True


def replay(chain, scorer, stream, temp, size, event, index, old, npu, *, control=None):
    """Optional controls use the current display and its sharpening in both modes."""
    if control is not None and (
        old or npu or control not in ("matched", "full_zero", "any_zero", "neutral")
    ):
        raise ValueError("control requires the current GPU display")
    width, height = size
    rows = mapping(event, index)
    stride = width * height * 4
    source, labels, output = temp / "input", stream / "labels.txt", temp / "out"
    hitches.reorder(stream / "in.rgba", source, rows, stride, count=COUNT)
    jitter = event != "centered"
    route = "grid=full" if old or control in ("matched", "full_zero") else "grid=any"
    if npu or control == "neutral":
        knots = temp / "matched"
        if npu:
            hitches.reorder(stream / "knots", knots, rows, stride, count=COUNT)
        else:
            # Zero grid strength also disables part of the quiet-area filter.
            # A neutral worker response keeps that filter at full strength.
            with knots.open("wb") as f:
                hitches.neutral(width, height, COUNT, f)
        route = ("acc_knots=" if jitter else "knots=") + str(knots)
    strength = "0.20" if jitter or old else "0"
    result = qualify.run(
        [
            chain.resolve(),
            source,
            labels,
            output,
            "size=" + shape(size),
            "out=" + shape(OUT),
            "sharp=" + strength,
            "temporal=" + str(int(jitter)),
            route,
            *(["grid_strength=0"] if control in ("full_zero", "any_zero") else []),
            *(["grid_strength=1"] if control == "neutral" else []),
        ],
        temp,
    )
    lines = result.stderr.splitlines()
    if f"Grid dispatches or matched responses: {COUNT}" not in lines or (
        (npu or control == "neutral")
        and f"Replayed {COUNT} aligned knot frames. Timings exclude inference."
        not in lines
    ):
        raise ValueError("missing aligned corrections")
    lock = qualify.check_replay(COUNT, jitter, output, OUT[0] * OUT[1], result.stdout)
    if lock != (COUNT - 7 if jitter else 0):
        raise ValueError("incomplete tracking")
    original = labels.read_text()
    qualify.check_order(original, result.stdout, False)
    phase = ""
    if jitter:
        phase = "".join(
            str(rotation(line.split())) for line in result.stdout.splitlines()[7:]
        )
        wrong = hitches.wrong_votes(
            result.stdout, original.splitlines(), rows, count=COUNT
        )
        if wrong != mistakes(phase, rows):
            raise ValueError("inconsistent phase trace")
    timeline = temp / "rows"
    timeline.write_text("".join(str(i) + "\n" for i in rows))
    report = json.loads(
        subprocess.check_output(
            [
                scorer.resolve(),
                stream,
                output,
                f"first={hitches.FIRST}",
                "size=" + shape(OUT),
                "timeline=" + str(timeline),
                "frames=1",
            ],
            cwd=temp,
        )
    )
    values = hitches.scores(report, rows, pixels=OUT[0] * OUT[1])
    return [hitches.sha(output), phase, [values[k] for k in OUTPUT], values["tracked"]]


def mistakes(phase, rows):
    if not phase:
        return []
    return [
        i
        for i, (vote, picture) in enumerate(zip(phase, rows[7:], strict=True), 7)
        if int(vote) != (picture - i) % 4
    ]


def run(opts):
    chains = {k: getattr(opts, k) for k in ("r6", "r7", "full")}
    files = {
        k: hitches.sha(getattr(opts, k))
        for k in (*chains, "worker", "render", "scorer")
    }
    for camera in range(len(CAMERAS)):
        if opts.camera is not None and camera != opts.camera:
            continue
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp).resolve()
            args, scene, fps = texture(camera, opts.render, folder)
            test = folder / "play"
            test.mkdir()
            reference = None
            for i, size, covered, index in scenarios():
                if i != camera or (opts.size and shape(size) != opts.size):
                    continue
                for jitter in (False, True):
                    source = inputs(
                        args,
                        scene,
                        fps,
                        size,
                        covered,
                        jitter,
                        folder,
                        reference is None,
                    )
                    if reference is None:
                        reference = [
                            hitches.sha(folder / k)
                            for k in ("truth.rgba", "id.bin", "flow.bin")
                        ]
                    source["knots"] = replies(folder, opts.worker, size)
                    for event in EVENTS[1:] if jitter else EVENTS[:1]:
                        row = {
                            "camera": camera,
                            "size": size,
                            "covered": covered,
                            "index": index,
                            "event": event,
                            "reference": reference,
                            "input": source,
                            "files": files,
                            "results": {},
                        }
                        for key, which, npu in entries(event):
                            row["results"][key] = replay(
                                chains[which],
                                opts.scorer,
                                folder,
                                test,
                                size,
                                event,
                                index,
                                which == "full",
                                npu,
                            )
                        print(
                            json.dumps(row, allow_nan=False, separators=(",", ":")),
                            flush=True,
                        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for role in ("render", "scorer", "r6", "r7", "full", "worker"):
        parser.add_argument(role, type=Path)
    parser.add_argument("--camera", type=int, choices=range(len(CAMERAS)))
    parser.add_argument("--size", choices=list(map(shape, SIZES)))
    run(parser.parse_args())
