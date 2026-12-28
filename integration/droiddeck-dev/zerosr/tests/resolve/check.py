"""Recompile the SPIR-V that DroidDeck embeds. Compare every byte before replay."""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile


SHADERS = (
    "jitter_sr.frag", "jitter_motion.frag", "jitter_cam.frag", "luma_fold.comp",
    "zsr_cells.frag", "zsr_out.frag", "grid_first.frag", "grid_hidden.frag", "grid_head15.comp", "grid_head20.comp", "grid_continuous.comp",
)
ACC_SHADERS = (
    "jsr_acc_pyr.frag", "jsr_acc_coarse.frag", "jsr_acc_cost.frag", "jsr_acc_pick.frag", "jsr_acc_slope.frag", "jsr_acc_solve.frag",
    "jsr_acc_tally.frag", "jsr_acc_phase.frag", "jsr_acc_smooth.frag", "jsr_acc_half.frag", "jsr_acc.frag", "jsr_acc_quad.vert",
)
ACC_VARIANTS = {"jsr_acc_cell.frag": ("jsr_acc.frag", ("JSR_HTP_CELLS",)),
                "jsr_acc_show.frag": ("jsr_acc.frag", ("JSR_SHOW",)),
                "jsr_acc_show_cell.frag": ("jsr_acc.frag", ("JSR_SHOW", "JSR_HTP_CELLS")),
                "jsr_acc_any.frag": ("jsr_acc.frag", ("JSR_ANY",)),
                "jsr_acc_show_any.frag": ("jsr_acc.frag", ("JSR_SHOW", "JSR_ANY")),
                "jsr_acc_vote.frag": ("jsr_acc_solve.frag", ("JSR_VOTE",))}
POST_SHADERS = ("jsr_pin.frag", "jsr_decide.frag", "jsr_register.comp")
POST_VARIANTS = {"jsr_post.frag": ("jsr_acc.frag", ("JSR_ANY", "JSR_POST")),
                 "jsr_post_half.frag": ("jsr_acc_half.frag", ("JSR_POST",))}
SPECIALIZATIONS = {
    **ACC_VARIANTS,
    **POST_VARIANTS,
    "zsr_missed.frag": ("zsr_out.frag", ("ZSR_MISSED",)),
}
VARIANTS = {
    "jitter_detail.frag": ("JSR_TEMPORAL_DETAIL",),
    "jitter_spatial.frag": ("JSR_SPATIAL_ONLY",),
    "jitter_scene.frag": ("JSR_SPATIAL_ONLY", "JSR_SCENE"),
    "jitter_cell.frag": ("JSR_HTP_CELLS",),
    "jitter_cell_detail.frag": ("JSR_HTP_CELLS", "JSR_TEMPORAL_DETAIL"),
    "jitter_cell_spatial.frag": ("JSR_HTP_CELLS", "JSR_SPATIAL_ONLY"),
}


def header(shader, binary):
    name = Path(shader).stem
    words = [f"0x{v:08x}u," for v, in struct.iter_unpack("<I", binary)]
    rows = ["    " + " ".join(words[i:i+8]) for i in range(0, len(words), 8)]
    lines = [f"static const uint32_t {name}_code[] = {{", *rows, "};", ""]
    if name not in ("grid_first", "grid_hidden"):
        origin = shader
        if shader in SPECIALIZATIONS:
            origin = "{} with {}=1".format(SPECIALIZATIONS[shader][0], "=1 ".join(SPECIALIZATIONS[shader][1]))
        elif shader in VARIANTS:
            origin = "jitter_sr.frag with " + " ".join(f"{flag}=1" for flag in VARIANTS[shader])
        lines.insert(0, f"/* Auto-generated from {origin} ({len(binary)} bytes) */")
    return "\n".join(lines)


def compiler_version(compiler):
    """First line of `glslc --version`, so a mismatch names the compiler that made it."""
    try:
        result = subprocess.run([compiler, "--version"], capture_output=True, text=True, timeout=30)
    except OSError as error:
        return f"version unknown: {error}"
    return (result.stdout or result.stderr).strip().splitlines()[0] if (result.stdout or result.stderr).strip() else "version unknown"


def check(src, tools, out, update, replay="jitter_sr.frag"):
    here = Path(__file__).resolve().parent
    out.mkdir(parents=True, exist_ok=True)
    compiler = str(tools / "glslc") if tools else "glslc"
    validator = str(tools / "spirv-val") if tools else "spirv-val"
    # Old reference checkouts predate alternate builds. Keep them usable as A/B controls.
    resolve = (src / "jitter_sr.frag").read_text(encoding="utf-8")
    shaders = list(SHADERS)
    if (src / "jitter_rolling.frag").is_file() or (src / "jsr_motion.h").exists():
        shaders.append("jitter_rolling.frag")
    if (src / "jsr_acc.frag").is_file() or (src / "jsr_acc.h").exists():
        shaders.extend((*ACC_SHADERS, *ACC_VARIANTS))
        if (src / "jsr_post.glsl").is_file() or (src / "jsr_post_frag.h").is_file() or (
            (src / "jsr_acc.h").exists() and "JSR_HAS_POST_MOTION" in (src / "jsr_acc.h").read_text()):
            shaders.extend((*POST_SHADERS, *POST_VARIANTS))
    if "ZSR_MISSED" in (src / "zsr_out.frag").read_text(encoding="utf-8"):
        shaders.append("zsr_missed.frag")
    elif (src / "zsr_missed_frag.h").exists():
        raise ValueError(f"ZSR_MISSED missing in {src}")
    for variant, flags in VARIANTS.items():
        if all(flag in resolve for flag in flags):
            shaders.append(variant)
        elif replay == variant or (src / (variant.replace(".", "_") + ".h")).exists():
            raise ValueError(f"{flags} missing in {src}")
    generated = {}
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        for shader in (*shaders, "quad.vert"):
            path = Path(tmp) / (shader + ".spv")
            name, defines = SPECIALIZATIONS.get(shader, ("jitter_sr.frag", VARIANTS[shader]) if shader in VARIANTS else (shader, ()))
            source = (here if shader == "quad.vert" else src) / name
            flags = [f"-D{flag}=1" for flag in defines]
            subprocess.run([compiler, "-O", *flags, str(source), "-o", str(path)], check=True)
            subprocess.run([validator, "--target-env", "vulkan1.0", str(path)], check=True)
            if shader != "quad.vert":
                dest = src / (shader.replace(".", "_") + ".h")
                expected = header(shader, path.read_bytes())
                if dest.is_file() and expected == dest.read_text(encoding="ascii"):
                    continue
                if name not in update:
                    # The embedded arrays come from the NDK's glslc. Another glslc (a distribution's
                    # 2026.5 on the Linux host, 2026-12-19) emits other SPIR-V words from the same
                    # source, so name the compiler before anyone reads this as stale headers.
                    raise ValueError(
                        f"{dest.name} differs from what {compiler} ({compiler_version(compiler)}) makes. "
                        "If that is not the NDK's glslc, rerun with --tools <ndk>/shader-tools/<host> "
                        f"first; otherwise verify the source, then use --update {name} if intended.")
                generated[dest] = expected.encode("ascii")
        if replay != "jitter_sr.frag":
            (Path(tmp) / "jitter_sr.frag.spv").write_bytes((Path(tmp) / (replay + ".spv")).read_bytes())
        for path in Path(tmp).iterdir():
            path.replace(out / path.name)
        # Delay updating embedded arrays until the complete shader set has validated.
        for dest, data in generated.items():
            dest.write_bytes(data)
    print(f"{len(shaders)} embedded modules and the test vertex shader passed.")


if __name__ == "__main__":
    default = Path(__file__).resolve().parents[2] / "compositor"
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", type=Path, help="output directory for the runner's SPIR-V")
    ap.add_argument("--src", type=Path, default=default)
    ap.add_argument("--tools", type=Path, help="NDK shader-tools directory containing glslc and spirv-val")
    variants = ap.add_mutually_exclusive_group()
    variants.add_argument("--detail", action="store_const", dest="replay", const="jitter_detail.frag",
                          help="replay the temporal detail variant")
    variants.add_argument("--spatial", action="store_const", dest="replay", const="jitter_spatial.frag",
                          help="replay the unlocked spatial variant")
    ap.set_defaults(replay="jitter_sr.frag")
    ap.add_argument("--update", action="append", choices=(*SHADERS, "jitter_rolling.frag", *ACC_SHADERS, *POST_SHADERS), default=[],
                    help="regenerate headers from a named GLSL source")
    check(**vars(ap.parse_args()))
