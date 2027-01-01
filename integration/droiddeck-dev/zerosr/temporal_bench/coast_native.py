"""Stage a private native reconstruction build and check the linked shaders against the replay."""

import argparse
import hashlib
import json
import shutil
from pathlib import Path

import finch_direction as direction
import recurrent_brake as brake
import recurrent_coast as coast
import recurrent_cove as cove
import recurrent_finch as finch
import recurrent_kestrel as kestrel
import recurrent_lark as lark
import recurrent_merlin as merlin
import recurrent_reef as reef
import recurrent_surf as surf
import recurrent_swell as swell
import recurrent_tide as tide
import recurrent_wake as wake
import recurrent_wren as wren
import wren_smooth as smooth

DEV = Path(__file__).resolve().parents[2]
COMP = Path("zerosr/compositor")
GROUPS = {"app", "compositor", "suite", "npu_sr", "layer", "neuron_fg"}
STAGES = {
    "quad": "jsr_acc_quad.vert",
    "phase": "jsr_acc_phase.frag",
    "any": "jsr_acc_any.frag",
    "show_any": "jsr_acc_show_any.frag",
}


def stages(use_kestrel=False):
    if use_kestrel:
        return {**STAGES, "tally": kestrel.layout.TALLY}
    return STAGES


def sha(data):
    return hashlib.sha256(data).hexdigest()


def variant(
    recovery_only,
    use_tide,
    use_swell=False,
    use_surf=False,
    use_wake=False,
    use_brake=False,
    use_reef=False,
    use_cove=False,
    use_finch=False,
    use_direction=False,
    use_wren=False,
    use_smooth=False,
    use_lark=False,
    use_kestrel=False,
    use_merlin=False,
):
    if (
        sum(
            (
                recovery_only,
                use_tide,
                use_swell,
                use_surf,
                use_wake,
                use_brake,
                use_reef,
                use_cove,
                use_finch,
                use_direction,
                use_wren,
                use_smooth,
                use_lark,
                use_kestrel,
                use_merlin,
            )
        )
        > 1
    ):
        raise ValueError("conflicting reconstruction trials")
    if use_merlin:
        return "merlin", merlin.profile()
    if use_kestrel:
        return "kestrel", kestrel.profile()
    if use_lark:
        return "lark", lark.profile()
    if use_smooth:
        return "smooth", smooth.profile()
    if use_wren:
        return "wren", wren.profile()
    if use_direction:
        return "direction", direction.profile()
    if use_finch:
        return "finch", finch.profile()
    if use_cove:
        return "cove", cove.profile()
    if use_reef:
        return "reef", reef.profile()
    if use_brake:
        return "brake", brake.profile()
    if use_wake:
        return "wake", wake.profile()
    if use_surf:
        return "surf", surf.profile()
    if use_swell:
        return "swell", swell.profile()
    if use_tide:
        return "tide", tide.profile()
    return ("coast-recovery" if recovery_only else "coast"), coast.profile(
        recovery_only
    )


def stage(
    out,
    tools,
    *,
    recovery_only=False,
    use_tide=False,
    use_swell=False,
    use_surf=False,
    use_wake=False,
    use_brake=False,
    use_reef=False,
    use_cove=False,
    use_finch=False,
    use_direction=False,
    use_wren=False,
    use_smooth=False,
    use_lark=False,
    use_kestrel=False,
    use_merlin=False,
):
    """Keep the original export intact, even on a compiler failure."""
    root = out / "coast"
    root.mkdir()
    manifest = json.loads((DEV / "EXPORT.json").read_bytes())
    # Stage only inventoried copies. A local stray header must not enter the build.
    files = {}
    for name, expected in manifest["files"].items():
        p = Path(name)
        if p.is_absolute() or ".." in p.parts:
            raise ValueError("non-local export path")
        if name != "droiddeck/compare_lib.py" and not (
            len(p.parts) >= 3 and p.parts[0] == "zerosr" and p.parts[1] in GROUPS
        ):
            continue
        target = root / p
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(DEV / p, target)
        if sha(target.read_bytes()) != expected:
            raise ValueError(f"export mismatch for {name}")
        files[name] = expected

    replay = root / "replay"
    name_trial, pin = variant(
        recovery_only,
        use_tide,
        use_swell,
        use_surf,
        use_wake,
        use_brake,
        use_reef,
        use_cove,
        use_finch,
        use_direction,
        use_wren,
        use_smooth,
        use_lark,
        use_kestrel,
        use_merlin,
    )
    if use_merlin:
        merlin.stage(replay, tools)
    elif use_kestrel:
        kestrel.stage(replay, tools)
    elif use_lark:
        lark.stage(replay, tools)
    elif use_smooth:
        smooth.stage(replay, tools)
    elif use_wren:
        wren.stage(replay, tools)
    elif use_direction:
        direction.stage(replay, tools)
    elif use_finch:
        finch.stage(replay, tools)
    elif use_cove:
        cove.stage(replay, tools)
    elif use_reef:
        reef.stage(replay, tools)
    elif use_brake:
        brake.stage(replay, tools)
    elif use_wake:
        wake.stage(replay, tools)
    elif use_surf:
        surf.stage(replay, tools)
    elif use_swell:
        swell.stage(replay, tools)
    elif use_tide:
        tide.stage(replay, tools)
    else:
        coast.stage(replay, tools, recovery_only=recovery_only)
    for name, expected in pin["source"].items():
        target = root / COMP / name
        raw = (replay / "compositor" / name).read_bytes()
        if name == "jsr_acc.h":
            before = target.read_text()
            if before.count("phase[b], 7, 1") != 1:
                raise ValueError("unexpected base phase layout")
            layout = (
                kestrel.window.ring(kestrel.layout.layout(before, slots=7))
                if use_kestrel or use_merlin
                else before.replace("phase[b], 7, 1", "phase[b], 11, 1")
            )
            if raw.decode() != layout:
                raise ValueError("unexpected change to phase texture or protocol")
        if sha(raw) != expected:
            raise ValueError(f"replay source mismatch for {name}")
        target.write_bytes(raw)
        files[str(COMP / name)] = expected
    for name in stages(use_kestrel or use_merlin).values():
        header = name.replace(".", "_") + ".h"
        raw = (replay / "compositor" / header).read_bytes()
        (root / COMP / header).write_bytes(raw)
        files[str(COMP / header)] = sha(raw)
    (root / "EXPORT.json").write_text(
        json.dumps(
            {"trial": name_trial, "files": files},
            indent=2,
        )
        + "\n"
    )


def check_linked(lib, modules, pins, *, use_kestrel=False):
    if set(modules) != set(pins) or set(pins) != set(stages(use_kestrel)):
        raise ValueError("incomplete reconstruction shader set")
    for key, raw in modules.items():
        if sha(raw) != pins[key] or lib.count(raw) != 1:
            raise ValueError(
                f"missing, repeated or changed reconstruction shader {key}"
            )


def verified_shaders(result):
    names = sorted(result["shaders"])
    return f"Verified {len(names)} reconstruction shaders in the Android compositor ({', '.join(names)})"


def verify(
    out,
    *,
    recovery_only=False,
    use_tide=False,
    use_swell=False,
    use_surf=False,
    use_wake=False,
    use_brake=False,
    use_reef=False,
    use_cove=False,
    use_finch=False,
    use_direction=False,
    use_wren=False,
    use_smooth=False,
    use_lark=False,
    use_kestrel=False,
    use_merlin=False,
):
    root = out / "coast"
    native = out / "staging/native"
    metadata = json.loads((native / "build.json").read_bytes())
    name_trial, pin = variant(
        recovery_only,
        use_tide,
        use_swell,
        use_surf,
        use_wake,
        use_brake,
        use_reef,
        use_cove,
        use_finch,
        use_direction,
        use_wren,
        use_smooth,
        use_lark,
        use_kestrel,
        use_merlin,
    )
    if json.loads((root / "EXPORT.json").read_bytes())["trial"] != name_trial:
        raise ValueError("wrong staged reconstruction variant")
    lib = (native / "libdroiddeckwayland.so").read_bytes()
    if metadata["compositor"] != sha(lib) or not metadata["zeroLab"]:
        raise ValueError("wrong native build")
    raw = root / "replay/compositor"
    modules = {
        k: (raw / ("quad.spv" if k == "quad" else name + ".spv")).read_bytes()
        for k, name in stages(use_kestrel or use_merlin).items()
    }
    check_linked(lib, modules, pin["shaders"], use_kestrel=use_kestrel or use_merlin)
    for name, expected in pin["source"].items():
        if sha((root / COMP / name).read_bytes()) != expected:
            raise ValueError(f"modified trial source {name}")
    if metadata["overlay"]["jsr_acc.h"] != pin["source"]["jsr_acc.h"]:
        raise ValueError("unverified phase layout")
    for name in stages(use_kestrel or use_merlin).values():
        header = name.replace(".", "_") + ".h"
        if metadata["overlay"][header] != sha((raw / header).read_bytes()):
            raise ValueError(f"wrong build input {header}")
    return {
        "trial": name_trial,
        "replay": pin["executable"],
        "shaders": pin["shaders"],
        "layout": pin["source"]["jsr_acc.h"],
        **{
            k: metadata[k]
            for k in ("droiddeck", "zerofg", "ndk", "compositor", "pairCheck")
        },
    }


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    action = p.add_mutually_exclusive_group(required=True)
    action.add_argument("--stage", type=Path, metavar="SHADER_TOOLS")
    action.add_argument("--verify", action="store_true")
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--recovery-only", action="store_true")
    mode.add_argument("--tide", action="store_true")
    mode.add_argument("--direction", action="store_true")
    mode.add_argument("--wren", action="store_true")
    mode.add_argument("--smooth", action="store_true")
    mode.add_argument("--lark", action="store_true")
    mode.add_argument("--kestrel", action="store_true")
    mode.add_argument("--merlin", action="store_true")
    mode.add_argument("--finch", action="store_true")
    mode.add_argument("--cove", action="store_true")
    mode.add_argument("--reef", action="store_true")
    mode.add_argument("--brake", action="store_true")
    mode.add_argument("--wake", action="store_true")
    mode.add_argument("--surf", action="store_true")
    mode.add_argument("--swell", action="store_true")
    args = p.parse_args()
    if args.stage:
        stage(
            args.output,
            args.stage,
            recovery_only=args.recovery_only,
            use_tide=args.tide,
            use_swell=args.swell,
            use_surf=args.surf,
            use_wake=args.wake,
            use_brake=args.brake,
            use_reef=args.reef,
            use_cove=args.cove,
            use_finch=args.finch,
            use_kestrel=args.kestrel,
            use_merlin=args.merlin,
            use_lark=args.lark,
            use_smooth=args.smooth,
            use_wren=args.wren,
            use_direction=args.direction,
        )
    else:
        result = verify(
            args.output,
            recovery_only=args.recovery_only,
            use_tide=args.tide,
            use_swell=args.swell,
            use_surf=args.surf,
            use_wake=args.wake,
            use_brake=args.brake,
            use_reef=args.reef,
            use_cove=args.cove,
            use_finch=args.finch,
            use_kestrel=args.kestrel,
            use_merlin=args.merlin,
            use_lark=args.lark,
            use_smooth=args.smooth,
            use_wren=args.wren,
            use_direction=args.direction,
        )
        with (args.output / "coast-native.json").open("x") as receipt:
            json.dump(result, receipt, indent=2)
            receipt.write("\n")
        print(verified_shaders(result))
