"""Build one isolated R8 display trial for the offscreen host replay."""

import argparse
import hashlib
import importlib.util
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import trajectory_export as t

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / "compositor"
FRAGMENT = "jsr_acc.frag"
WEIGHTS = "zsr_temporal_weights.glsl"
HEADS = {
    "d39": (3, 13),
    "c91": (7, 13),
    "d104": (8, 13),
    "s168": (8, 21),
    "b168": (8, 21),
    "p168": (8, 21),
}


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"expected one shader statement matching {old!r}")
    return text.replace(old, new)


def lanes(header, blocks):
    """Emit display coefficients while the three blocks of activations are live."""
    args = ", ".join("out mediump vec4 " + name for name in blocks)
    header = once(header, "out mediump vec4 p)", f"out mediump vec4 p, {args})")
    init = "".join(
        f"    {name} = {t.vec(rows[:, -1])};\n" for name, rows in blocks.items()
    )
    header = once(header, "    p = vec4(", init + "    p = vec4(")
    # Preserve the measured statement order within each group of four.
    # The first lane follows p and the other three follow o.
    lines = header.splitlines()
    j = 0
    out = []
    for line in lines:
        out.append(line)
        key = f"h{j // 4 * 4}.{t.LANES[j % 4]}"
        after = "o" if j % 4 else "p"
        if line.startswith(f"    {after} +=") and line.endswith(f" * {key};"):
            for name, rows in blocks.items():
                out.append(f"    {name} += {t.vec(rows[:, j])} * {key};")
            j += 1
    if j != 12:
        raise ValueError("wrong number of activations")
    return "\n".join(out) + "\n"


def residual(header, frag, rows):
    """Eight signed features, gated by motion. Preserve the original adjust lanes."""
    blocks = {"rd0": rows[:4], "rd1": rows[4:]}
    header = lanes(header, blocks)
    frag = once(frag, "    mediump vec4 adjust;", "    mediump vec4 adjust, rd0, rd1;")
    frag = once(frag, "), adjust);", "), adjust, rd0, rd1);")
    signals = """    mediump float rdD = now.x + bend + res - shown.x;
    mediump float rdP = (prev - shown.x) * support;
    mediump float rdQ = hp * support;
"""
    gate = "detail * smoothstep(.054, .310410256, f2)"
    if rows.shape[1] == 21:
        signals += """    mediump vec2 rdPhase = fs - vec2(.5);
    mediump vec4 rdA = vec4((area - .39)*2.,a-.45,support-.6,(dot(rdPhase,rdPhase)-.146)*2.5);
    mediump vec4 rdB = min(abs(vec4(rdP,res,rdQ,rdP+rdD))/(.038+range), vec4(1.5));
"""
        for j in range(8):
            cue = ("rdA" if j < 4 else "rdB") + "." + t.LANES[j % 4]
            for name, weights in blocks.items():
                signals += f"    {name} += {t.vec(weights[:, 12 + j])} * {cue};\n"
        gate += " * smoothstep(.010,.043333333,range)"
    signals += """    mediump float rdY = dot(clamp(rd0, -1., 1.),vec4(.70*res, .60*rdD, .55*bend, .62*rdP));
    rdY += dot(clamp(rd1,-1.,1.),vec4(.50*rdQ, .64*(b-shown.x), .42*was*support, .29*lap));
"""
    shown = "    shown.x = mix(shown.x, now.x + bend + res, direct) + available * clamp(edgeGain, -.035, .035);"
    return header, once(
        frag,
        shown,
        signals + shown + "\n    shown.x += " + gate + " * clamp(rdY,-.041,.041);",
    )


def extend(header, frag, rows):
    header = lanes(header, {"ex": rows})
    frag = once(frag, "    mediump vec4 adjust;", "    mediump vec4 adjust, extra;")
    frag = once(frag, "), adjust);", "), adjust, extra);")
    direct = "    shown.x = mix(shown.x, now.x + bend + res, direct) + available * clamp(edgeGain, -.035, .035);"
    display = (
        """    mediump float shown0 = shown.x;
"""
        + direct
        + """
    mediump vec4 adj = clamp(extra, -1., 1.);
    mediump float second = adj.x * (.50 * res) + adj.y * (.48 * bend) + adj.z * (.24 * lap);
    second += adj.w * ((prev - shown0) * .48) * support;
    shown.x += detail * smoothstep(.025, .275, f2) * clamp(second, -.035, .035);"""
    )
    return header, once(frag, direct, display)


def pins(sources):
    return {k: hashlib.sha256(v.encode()).hexdigest() for k, v in sources.items()}


def generate(name, record=None):
    """Check every source byte. The original state outputs remain unchanged."""
    if name not in ("r8", *HEADS):
        raise ValueError("unknown readout")
    if record is None:
        record = json.loads((HERE / "readout.json").read_bytes())
    base = {k: (SOURCE / k).read_text(encoding="utf-8") for k in (FRAGMENT, WEIGHTS)}
    if record["version"] != 1 or record["r8"] != pins(base):
        raise ValueError("different R8 source")
    if name == "r8":
        return base
    profile = record["programs"][name]
    delta = np.array(profile["delta"], np.float32)
    if delta.shape != HEADS[name] or not np.isfinite(delta).all():
        raise ValueError("invalid readout")
    if len(delta) == 8:
        text, frag = residual(base[WEIGHTS], base[FRAGMENT], delta)
    else:
        net = t.read(base[WEIGHTS])
        net["mix.2.weight"][4:7] += delta[:3, :12]
        net["mix.2.bias"][4:7] += delta[:3, 12]
        text, frag = t.glsl(net), base[FRAGMENT]
        if name == "c91":
            text, frag = extend(text, frag, delta[3:])
    result = {FRAGMENT: frag, WEIGHTS: text}
    if pins(result) != profile["source"]:
        raise ValueError("readout differs from measured program")
    return result


def compiler():
    spec = importlib.util.spec_from_file_location(
        "resolve", HERE.parent / "tests/resolve/check.py"
    )
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def build(program, folder, tools):
    resolve = compiler()
    shaders = {}
    for key in ("any", "show_any"):
        name = f"jsr_acc_{key}.frag"
        src, defs = resolve.ACC_VARIANTS[name]
        binary = folder / (name + ".spv")
        subprocess.run(
            [
                tools / "glslc",
                "-O",
                *["-D" + k + "=1" for k in defs],
                folder / src,
                "-o",
                binary,
            ],
            check=True,
        )
        subprocess.run(
            [tools / "spirv-val", "--target-env", "vulkan1.0", binary], check=True
        )
        code = binary.read_bytes()
        data = resolve.header(name, code).encode()
        dst = folder / f"jsr_acc_{key}_frag.h"
        if program == "r8" and data != (SOURCE / dst.name).read_bytes():
            raise ValueError(
                "R8 bytecode differs. Check the compiler and source revision."
            )
        dst.write_bytes(data)
        shaders[key] = hashlib.sha256(code).hexdigest()
    return shaders


def stage(target, output, tools):
    """Only write new host inputs under output. Leave other embedded profiles alone."""
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    variant = generate(target)
    with tempfile.TemporaryDirectory(dir=output.parent) as d:
        root = Path(d)
        folder = root / "compositor"
        folder.mkdir()
        for pattern in ("*.h", "*.glsl"):
            for path in SOURCE.glob(pattern):
                shutil.copyfile(path, folder / path.name)
        for profile in dict.fromkeys(("r8", target)):
            files = generate("r8") if profile == "r8" else variant
            for k, data in files.items():
                (folder / k).write_bytes(data.encode())
            checks = build(profile, folder, tools)
        (root / "temporal_bench").mkdir()
        for name in ("build_chain.sh", "chain_replay.c", "live_replay.h"):
            shutil.copyfile(HERE / name, root / "temporal_bench" / name)
        for name in ("npu_sr/zsr_npu_proto.h", "layer/jitter_shm.h"):
            (root / name).parent.mkdir()
            shutil.copyfile(HERE.parent / name, root / name)
        output.mkdir()
        for path in root.iterdir():
            path.rename(output / path.name)
    return checks


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("profile", choices=("r8", *HEADS))
    p.add_argument("output", type=Path, help="new scratch directory")
    p.add_argument(
        "--tools", type=Path, required=True, help="matching shader tools directory"
    )
    args = p.parse_args()
    print(json.dumps(stage(args.profile, args.output, args.tools), sort_keys=True))
