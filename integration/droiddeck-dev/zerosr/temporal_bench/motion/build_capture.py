"""Instrument the desktop Vulkan replay in scratch space. Never modify an Android target."""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "tests/resolve"))
from check import POST_VARIANTS, header


def edit(text, anchor, replacement):
    count = text.count(anchor)
    if count != 1:
        raise ValueError(f"expected exactly one {anchor!r}, found {count}")
    return text.replace(anchor, replacement)


def instrument(tree, phase=False):
    acc = tree / "compositor/jsr_acc.h"
    text = edit(
        acc.read_text(),
        "static int jsr_acc_any_ensure(void) {",
        "static VkDescriptorSetLayout capture_dsl;\nstatic VkDescriptorSet capture_ds;\n"
        "static int jsr_acc_any_ensure(void) {",
    )
    text = edit(
        text, "g_acc_prog.dsl, g_zsr.dsl, g_dsl}, 3,", "g_acc_prog.dsl, g_zsr.dsl, g_dsl, capture_dsl}, 4,"
    )
    text = edit(
        text,
        "ds, any ? 1 : 0, any);",
        """ds, any ? 1 : 0, any);
    if (any) g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 3, 1, &capture_ds, 0, NULL);""",
    )
    acc.write_text(text)
    replay = tree / "temporal_bench/chain_replay.c"
    text = edit(
        replay.read_text(),
        ".shaderStorageImageExtendedFormats = VK_TRUE}",
        ".shaderStorageImageExtendedFormats = VK_TRUE, .fragmentStoresAndAtomics = VK_TRUE}",
    )
    text = edit(text, "static float half(", '#include "capture.h"\nstatic float half(')
    text = edit(text, "    struct jsr_img scene;", "    capture_open(ow, oh);\n    struct jsr_img scene;")
    text = edit(
        text, "    while (!drain) {", "    while (!drain) {\n        memset(capture_pixels, 0, capture_length);"
    )
    text = edit(
        text,
        ".srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT",
        ".srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT",
    )
    text = edit(
        text,
        "vkCmdPipelineBarrier(cmdb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT",
        "vkCmdPipelineBarrier(cmdb, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT",
    )
    text = edit(
        text,
        "        if (fstate) fwrite(believe",
        "        NEED(fwrite(capture_pixels, 1, capture_length, capture_file) == capture_length);\n"
        "        if (fstate) fwrite(believe",
    )
    text = edit(
        text,
        "    release_mapped_buffer(ub, um);",
        "    capture_close(dev);\n    release_mapped_buffer(ub, um);",
    )
    replay.write_text(text)
    shader = tree / "compositor/jsr_acc.frag"
    # Capture exactly the features of the ordinary resolve before the
    # learned correction. Additional columns allow a smaller or larger
    # controller to be fitted without collecting different examples.
    code = edit(
        shader.read_text(),
        "        shown = mix(shown, deflicker,",
        "        float before = shown.x;\n        shown = mix(shown, deflicker,",
    )
    shader.write_text(observations(code, phase))


def observations(code, phase=False):
    """Record the shared 44 columns on both the compact and raw-phase resolves."""
    # The raw-phase model already supplies these terms. The compact model
    # needs the same measurements for the optional columns in the sampler.
    taps = ridge = ""
    if "rawPhase(" not in code:
        taps = """
        vec4 patchY = textureGather(u_cur, (p0 + .5) * kc, 1);
        float fine = abs(dot(patchY, vec4(1.,-1.,1.,-1.)));
        float jumpY = hi4(patchY) - low4(patchY);"""
        ridge = """
        float ridge = max(abs(dot(dx, ycc)) - abs(grad.x), abs(dot(dy, ycc)) - abs(grad.y));"""
    # Keep the recorded scale before the clamp and any outer display gate.
    gate = "rawAmount * " if "shown.x += rawAmount * clamp(result" in code else ""
    anchor = "        shown.x += " + gate + "clamp(result * world"
    result = edit(
        code,
        anchor,
        taps + """
        record4(7, vec4(sz * world * (1. - pin), shown.x, before, 1.));""" + ridge + """
        record4(8, vec4(wmix, fade, max(ridge, 0.) * r, abs(bend * r)));
        record4(9, vec4(mt, bend * r, dot(grad, fs - .5) * r, was * r));
        record4(10, vec4(fine * r, jumpY * r, a, pin));
""" + anchor,
    )
    if phase:
        # Build the raw observations on the original compact filter. Reusing
        # the final predictor here would change its input distribution.
        if not gate or not taps:
            raise ValueError("phase capture requires the pre-fit filtered resolve")
        result = edit(
            result,
            "        record4(7, vec4(sz * world * (1. - pin), shown.x, before, 1.));",
            """        float preview = shown.x + (1. - frequency) * world * (1. - pin) *
            clamp((.15 * lap + .36 * bend + .1 * res) * smoothstep(.008, .052, gg + abs(lap)), -.048, .048);
        record4(7, vec4(sz * world * (1. - pin), preview, before, 1.));""",
        )
        result = edit(result, anchor, (HERE / "phase_record.glsl").read_text() + anchor)
    return result


def capture_weights(source, template, control):
    """Remove the residual while keeping the actual phase extractor and call signature."""
    name = "float zsr_learn("
    if source.count(name) != 1:
        raise ValueError("expected exactly one motion predictor")
    start = source.index(name)
    body = source.index("{", start) + 1
    end = source.index("\n}", body)
    # Only the capture worker needs a storage buffer. Both workers run
    # the same uncorrected shader with the same registered observations.
    preamble = "" if control else template[:template.index(name)]
    writes = "" if control else template[template.index("    record4(0") : template.index("    return 0.;")]
    return preamble + source[:body] + "\n" + writes + "    return 0.;" + source[end:]


def build(cpp, output, tools, control=False, source=ROOT, phase=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    cpp = cpp.resolve(strict=True)
    output = output.resolve()
    tools = tools.resolve(strict=True)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        bench = work / "temporal_bench"
        bench.mkdir()
        for file in ("chain_replay.c", "build_chain.sh"):
            shutil.copy(source / "temporal_bench" / file, bench)
        shutil.copy(HERE / "capture.h", bench)
        (work / "npu_sr").mkdir()
        shutil.copy(source / "npu_sr/zsr_npu_proto.h", work / "npu_sr")
        comp = shutil.copytree(source / "compositor", work / "compositor")
        if not control:
            instrument(work, phase)
        weights = comp / "post_weights.glsl"
        text = capture_weights(weights.read_text(), (HERE / "capture.glsl").read_text(), control)
        if phase and not control:
            layout = bench / "capture.h"
            layout.write_text(edit(layout.read_text(), "height * 44", "height * 88"))
            # Preserve the full-precision observations used to fit the model.
            kernel = (HERE / "phase_kernel.glsl").read_text()
            text = edit(text, "pixel * 11", "pixel * 22") + kernel.replace("ZSR_PHASE ", "")
        weights.write_text(text)
        name, flags = POST_VARIANTS["jsr_post.frag"]
        binary = work / "trial.spv"
        subprocess.run(
            [tools / "glslc", "-O", *(f"-D{f}=1" for f in flags), comp / name, "-o", binary], check=True
        )
        subprocess.run([tools / "spirv-val", "--target-env", "vulkan1.0", binary], check=True)
        (comp / "jsr_post_frag.h").write_text(header("jsr_post.frag", binary.read_bytes()))
        subprocess.run(
            ["sh", bench / "build_chain.sh", cpp, output],
            env=dict(os.environ, ZERO_POST_MOTION="1", LIVE_REPLAY="0", REPLAY_DRIVER="0"),
            check=True,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpp", type=Path, help="Patched DroidDeck app/src/main/cpp")
    parser.add_argument("output", type=Path)
    parser.add_argument("--tools", type=Path, required=True, help="NDK shader tools directory")
    parser.add_argument("--source", type=Path, default=ROOT, help="ZeroSR source tree, use the documented pre-fit revision for reproduction")
    parser.add_argument("--control", action="store_true", help="Build a check without instrumentation")
    parser.add_argument("--phase", action="store_true", help="Record the four raw phase estimates")
    build(**vars(parser.parse_args()))
