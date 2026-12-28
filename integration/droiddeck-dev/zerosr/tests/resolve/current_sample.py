"""Host comparison only. Draw the current spatial estimate on a locked projection.

Keep normal phase detection, the moving/overlay test and the history attachment.
Change only the display attachment. This is not an installable profile.
"""

import argparse
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def display(spatial, temporal, *, centered=False):
    """Reuse the one-frame shader at the input position used by jsr_acc."""
    start = "    highp vec2 p ="
    stop = "    col = vec4(shown, 1);"
    if spatial.count(start) != 1 or temporal.count(stop) != 1:
        raise ValueError("unexpected display implementation")
    body = spatial[spatial.index(start) :].strip()
    if not body.endswith("}"):
        raise ValueError("missing spatial shader tail")
    # Drop the alternate missed-packet branch before mapping constants.
    body, hits = re.subn(
        r"#ifdef ZSR_MISSED\n.*?\n#endif", "", body[:-1], flags=re.DOTALL
    )
    if hits != 1:
        raise ValueError("unexpected missed correction path")
    body, hits = re.subn(r"#ifndef ZSR_MISSED\n([^#]*)\n#endif", r"\1", body)
    if hits != 2 or "ZSR_MISSED" in body:
        raise ValueError("unexpected full-coverage path")
    # The spatial fallback can now receive a separate phase offset.
    # This host control already applies the locked phase just before uv.
    # Strip only that known offset, so older sources give the same draw
    # and an unfamiliar sampling expression still fails validation.
    if "pc.shift" in body:
        old = "highp vec2 p = gl_FragCoord.xy * (pc.size.zw / pc.out_size.xy) - .5"
        if not body.startswith(old + " + pc.shift;") or "highp vec2 shift;" not in spatial:
            raise ValueError("unexpected spatial offset")
        body = body.replace(old + " + pc.shift;", old + ";", 1)
    # The two passes have different push constant layouts. This test uses
    # a full-strength correction, or four neutral correction bytes centred on
    # 128 with the same full-strength display. Never turn off the quiet filter.
    body = body.replace("pc.out_size.w", "1.0")
    body = body.replace("pc.size.xy", "TEX.xy").replace("pc.size.zw", "TEX.zw")
    body = body.replace("pc.size.z", "TEX.z").replace("pc.size.w", "TEX.w")
    body = re.sub(r"pc\.out_size\.(xy|[xy])\b", r"VIEW.\1", body)
    if "pc." in body or "(TEX.z / VIEW.x) * (TEX.w / VIEW.y)" not in body:
        raise ValueError("unexpected spatial push constants")
    body = body.replace("u_scene", "u_cur").replace("outColor", "col")
    marker = "    highp vec2 uv ="
    if body.count(marker) != 1 or body.count("zsr_correction(p, TEX.zw);") != 1:
        raise ValueError("unexpected sampling position")
    offset = "vec2(0.)" if centered else "B.w > 0. ? move : vec2(0.)"
    body = body.replace(marker, f"    p += ({offset});\n" + marker)
    body = body.replace(
        "zsr_correction(p, TEX.zw);", "zsr_correction(p, TEX.zw) * pc.st.y;"
    )
    body = re.sub(r"(?m)^    (vec[234]|float) ", r"    mediump \1 ", body)
    local = (
        "    highp vec4 TEX = vec4(1. / pc.size.xy, pc.size.xy);\n"
        "    highp vec2 VIEW = pc.size.zw;\n    "
    )
    return temporal.replace(
        stop,
        "#ifdef JSR_ANY\n    {\n" + local + body + "    }\n#else\n" + stop + "\n#endif",
    )


def build(cpp, tools, output, *, centered=False, tree=ROOT):
    import check

    if output.exists():
        raise FileExistsError(output)
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        for part in ("compositor", "temporal_bench", "npu_sr"):
            shutil.copytree(tree / part, base / part)
        if (tree / "layer/jitter_shm.h").is_file():
            (base / "layer").mkdir()
            shutil.copyfile(tree / "layer/jitter_shm.h", base / "layer/jitter_shm.h")
        src = base / "compositor"
        source = src / "jsr_acc.frag"
        binary = base / "sample.spv"
        header = src / "jsr_acc_any_frag.h"

        def compile_shader():
            subprocess.run(
                [tools / "glslc", "-O", "-DJSR_ANY=1", source, "-o", binary], check=True
            )
            subprocess.run(
                [tools / "spirv-val", "--target-env", "vulkan1.0", binary], check=True
            )
            return check.header("jsr_acc_any.frag", binary.read_bytes())

        original = header.read_text()
        if original != compile_shader():
            raise ValueError("compiler must reproduce the embedded temporal shader")
        source.write_text(
            display(
                (src / "zsr_out.frag").read_text(),
                source.read_text(),
                centered=centered,
            )
        )
        replacement = compile_shader()
        if replacement == original:
            raise ValueError("display was not replaced")
        header.write_text(replacement)
        subprocess.run(
            ["sh", base / "temporal_bench/build_chain.sh", cpp, output],
            check=True,
            env={**os.environ, "LIVE_REPLAY": "0"},
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpp", type=Path)
    parser.add_argument("tools", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--centered", action="store_true", help="ignore offsets for a negative control"
    )
    build(**vars(parser.parse_args()))
