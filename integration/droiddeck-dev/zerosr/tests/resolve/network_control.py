"""Build a host-only control for measuring Grid Full with the continuous reconstruction.

Grid writes a full-size R8 residual. Continuous ZeroSR interpolates four shared
knots per source pixel. Give both corrections the same spatial reconstruction,
phase detector, history filter and display limits. Never install this test binary.
"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GRID = (
    "grid_weights.h",
    "grid_continuous.h",
    "grid_first_frag.h",
    "grid_hidden_frag.h",
    "grid_head15_comp.h",
    "grid_head20_comp.h",
    "grid_continuous_comp.h",
)


def verify_grid(src, legacy):
    """Require the same embedded weights and kernels as the named baseline."""
    digests = {}
    for name in GRID:
        data = (src / name).read_bytes()
        if not data or data != (legacy / name).read_bytes():
            raise ValueError(f"Grid control differs from the reference in {name}")
        digests[name] = hashlib.sha256(data).hexdigest()
    return digests


def change(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Expected one occurrence of {old!r} in the compositor")
    return text.replace(old, new)


def control(src):
    """Adapt the input bindings in a private copy. Keep the normal any-ratio path intact."""

    def read(name):
        return (src / name).read_text(encoding="utf-8")

    # The R8 input already has an answer for the output pixel. Preserve
    # Grid's scaling and zero point, including the zero-strength control.
    legacy = read("jitter_sr.frag")
    start = legacy.index("#ifdef JSR_SCENE")
    end = legacy.index("layout(set = 0, binding = 1)")
    bindings = legacy[start:end]
    inputs = """layout(set = 0, binding = 4) uniform sampler2D u_res;
layout(location = 0) in highp vec2 fragTexCoord;
layout(location = 0) out vec4 outColor;
float textureAtOutput(highp ivec2 op) {
    if (pc.grid_cfg.x < 2.5) return 0.;
    float raw = texelFetch(u_res, op, 0).r;
    return (raw * 255.0 - 128.0) * (0.46 / 127.0) * float(pc.grid_cfg.y);
}
"""
    cell = read("zsr_cell.glsl")
    colour = cell[cell.index("mediump vec4 zsr_colour(") :]
    spatial = read("zsr_out.frag")
    spatial = spatial[spatial.index("void main()") :]
    # The control uses the original Grid constants. Keep optional
    # continuous-only startup placement off in this comparison.
    spatial = spatial.replace(" + pc.shift", "")
    spatial = change(
        spatial,
        "zsr_correction(p, pc.size.zw)",
        "textureAtOutput(ivec2(gl_FragCoord.xy))",
    )
    spatial = change(spatial, "pc.size.zw", "pc.in_size")
    spatial = change(spatial, "pc.size.z /", "pc.in_size.x /")
    spatial = change(spatial, "pc.size.w /", "pc.in_size.y /")
    spatial = spatial.replace("pc.size.xy", "(vec2(1.) / pc.in_size)").replace(
        "u_scene", "u_h0"
    )
    spatial = spatial.replace("pc.out_size.w", "clamp(pc.grid_cfg.y, 0., 1.)")
    body = bindings + inputs + colour + spatial

    # Use the same sample position and R8 decode as the legacy accumulator.
    # st.y and st.z already contain the scale and signed offset for this draw.
    phase = change(
        read("jsr_acc.frag"),
        "layout(push_constant) uniform PC {",
        "#define JSR_ANY 1\nlayout(push_constant) uniform PC {",
    )
    phase = change(phase, '#include "zsr_cell.glsl"', colour)
    phase = change(
        phase,
        "zsr_correction(s, pc.size.xy) * pc.st.y",
        "texture(u_res, us).r * pc.st.y + pc.st.z",
    )

    # The comparison must also enable the same phase and history decisions
    # for the legacy input. Leave descriptor selection and decoding alone.
    header = read("jsr_acc.h")
    header = change(header, "pc.cfg[3] = (float)(any != NULL);", "pc.cfg[3] = 1.f;")
    header = change(
        header, "if (any)\n            pc.st[2]", "if (1)\n            pc.st[2]"
    )
    header = change(header, "if (any && jsr_source_cycle(", "if (jsr_source_cycle(")
    return header, {
        "jitter_spatial.frag": legacy[:start] + body,
        "jitter_scene.frag": legacy[:start] + "#define JSR_SCENE 1\n" + body,
        "jsr_acc.frag": phase,
    }


def direct_head(text):
    """Read the same 4×4 neighbourhood without the shared tile."""
    start = text.index("shared mediump")
    text = text[:start] + text[text.index("void main()", start) :]
    start = text.index("    // Cooperative")
    text = text[:start] + text[text.index("    ivec2 cell =", start) :]
    text = change(
        text,
        "mediump vec4 f0 = sh_f0[by + dy][bx + dx];",
        "ivec2 q = clamp(tile_base + ivec2(bx + dx, by + dy), ivec2(0), in_max);\n"
        "            mediump vec4 f0 = texelFetch(u_f0, q, 0);",
    )
    return change(text, "sh_f1[by + dy][bx + dx];", "texelFetch(u_f1, q, 0);")


def grid15_control(src, grid15, tools, shaders):
    """Modify only a private replay tree. Both controls leave Grid20 alone."""
    if grid15 == "stock":
        return
    if grid15 in ("split", "split-direct"):
        hook = src / "jitter_sr_hook.h"
        hook.write_text(change(hook.read_text(), "if (!jsr_grid15_split())", "if (0)"))
        if grid15 == "split":
            return
    if grid15 not in ("direct", "split-direct"):
        raise ValueError("unknown Grid15 dispatch")
    import check

    name = "grid_head15.comp"
    binary = src / "stock.spv"
    subprocess.run([tools / "glslc", "-O", src / name, "-o", binary], check=True)
    if (src / "grid_head15_comp.h").read_text() != check.header(
        name, binary.read_bytes()
    ):
        raise ValueError(
            "stock Grid15 source and compiler do not reproduce the release"
        )
    shaders[name] = direct_head((src / name).read_text())


def build(cpp, legacy, tools, output, *, grid15="stock", full_tree=None):
    import check

    tree = full_tree or ROOT
    source = tree / "compositor"
    hashes = verify_grid(ROOT / "compositor", legacy)
    if full_tree:
        verify_grid(source, legacy)
        header, shaders = None, {}
    else:
        header, shaders = control(source)
    if output.exists():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        src = folder / "compositor"
        for part in ("compositor", "temporal_bench", "npu_sr"):
            shutil.copytree(tree / part, folder / part)
        if (tree / "layer/jitter_shm.h").is_file():
            (folder / "layer").mkdir()
            shutil.copyfile(tree / "layer/jitter_shm.h", folder / "layer/jitter_shm.h")
        if header is not None:
            (src / "jsr_acc.h").write_text(header)
        grid15_control(src, grid15, tools, shaders)
        for name, text in shaders.items():
            path = src / name
            binary = folder / (name + ".spv")
            path.write_text(text)
            subprocess.run([tools / "glslc", "-O", path, "-o", binary], check=True)
            subprocess.run(
                [tools / "spirv-val", "--target-env", "vulkan1.0", binary], check=True
            )
            (src / (name.replace(".", "_") + ".h")).write_text(
                check.header(name, binary.read_bytes())
            )
        subprocess.run(
            ["sh", folder / "temporal_bench/build_chain.sh", cpp, output],
            check=True,
            env={**os.environ, "LIVE_REPLAY": "0"},
        )
    for name, value in hashes.items():
        print(value, name)
    print(hashlib.sha256(output.read_bytes()).hexdigest(), output.name)


def null_check(binary, size, mode, source):
    """Replay a render with both network strengths set to zero, including startup."""
    if not re.fullmatch(r"[1-9]\d{0,3}x[1-9]\d{0,3}", size) or mode not in (
        "raw",
        "rgss",
    ):
        raise ValueError("Expected WIDTHxHEIGHT and raw or rgss")
    width, height = map(int, size.split("x"))
    labels, rgba = source.resolve() / "labels.txt", source.resolve() / "in.rgba"
    rows = [line.split()[:2] for line in labels.read_text().splitlines()]
    n = len(rows)
    if n < 15 or rgba.stat().st_size != width * height * 4 * n:
        raise ValueError("Expected at least 15 complete input frames")
    jitter = int(mode == "rgss")
    results = []
    for route in ("full", "any"):
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / "out.rgba"
            args = [
                binary.resolve(),
                rgba,
                labels,
                output,
                f"size={size}",
                "out=1920x1080",
                f"temporal={jitter}",
                "sharp=0.20" if jitter else "sharp=0",
                f"grid={route}",
                "grid_strength=0",
            ]
            run = subprocess.run(
                args, cwd=temp, capture_output=True, text=True, check=True
            )
            trace = [line.split() for line in run.stdout.splitlines()]
            if (
                f"Grid dispatches or matched responses: {n}"
                not in run.stderr.splitlines()
                or re.search(r"Validation Error|VUID-|ERROR", run.stderr)
                or [r[:2] for r in trace] != rows
                or any(len(r) not in (5, 8) for r in trace)
                or output.stat().st_size != 1920 * 1080 * 4 * n
            ):
                raise ValueError(
                    f"Invalid {route} replay at {size} {mode}: {run.stderr[-800:]}"
                )
            # Column five is GPU time. Keep all phase decisions and labels.
            with output.open("rb") as pixels:
                results.append(
                    (
                        hashlib.file_digest(pixels, "sha256").hexdigest(),
                        [r[:4] + r[5:] for r in trace],
                    )
                )
    if results[0] != results[1]:
        raise ValueError(
            f"Zero-strength pixels or phase decisions differ at {size} {mode}"
        )
    print(results[0][0], size, mode, n, "zero-strength frames agree")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpp", type=Path, help="patched app/src/main/cpp")
    parser.add_argument("legacy", type=Path, help="reference compositor headers")
    parser.add_argument("tools", type=Path, help="NDK shader-tools directory")
    parser.add_argument("output", type=Path, help="new host replay executable")
    parser.add_argument(
        "--grid15",
        choices=("stock", "split", "direct", "split-direct"),
        default="stock",
        help="1.5x Full head for repeatability checks on the host",
    )
    parser.add_argument(
        "--full-tree",
        type=Path,
        help="replay the original display using this Lab tree and its replay harness",
    )
    parser.add_argument(
        "--probe",
        nargs=3,
        action="append",
        default=[],
        metavar=("WIDTHxHEIGHT", "MODE", "DIR"),
        help="compare zero-strength raw or rgss on in.rgba and labels.txt",
    )
    args = parser.parse_args()
    if args.full_tree and args.probe:
        parser.error("zero-strength comparison requires the matched reconstruction")
    build(
        args.cpp,
        args.legacy,
        args.tools,
        args.output,
        grid15=args.grid15,
        full_tree=args.full_tree,
    )
    for dims, sampling, directory in args.probe:
        null_check(args.output, dims, sampling, Path(directory))
