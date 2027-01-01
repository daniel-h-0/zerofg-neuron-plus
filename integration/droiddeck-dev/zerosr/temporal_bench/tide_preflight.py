"""Verify two successive reconstruction trials against one native build."""

import argparse
from pathlib import Path

import coast_preflight as check


def check_pair(
    recovery,
    tide,
    *,
    swell=False,
    surf=False,
    wake=False,
    brake=False,
    reef=False,
    cove=False,
    finch=False,
    direction=False,
    wren=False,
    smooth=False,
    lark=False,
    kestrel=False,
):
    """Keep all sources of variation except the intended stages fixed."""
    if (
        sum(
            (
                swell,
                surf,
                wake,
                brake,
                reef,
                cove,
                finch,
                direction,
                wren,
                smooth,
                lark,
                kestrel,
            )
        )
        > 1
    ):
        raise ValueError("select one comparison")
    a, b = recovery["native"], tide["native"]
    check.match(
        (a["trial"], b["trial"]),
        ("lark", "kestrel")
        if kestrel
        else ("smooth", "lark")
        if lark
        else ("wren", "smooth")
        if smooth
        else ("direction", "wren")
        if wren
        else ("finch", "direction")
        if direction
        else ("cove", "finch")
        if finch
        else ("reef", "cove")
        if cove
        else ("brake", "reef")
        if reef
        else ("wake", "brake")
        if brake
        else ("surf", "wake")
        if wake
        else ("swell", "surf")
        if surf
        else ("tide", "swell")
        if swell
        else ("coast-recovery", "tide"),
        "trial order",
    )
    if kestrel:
        # The tally reads an earlier projection from the source ring. Pin both layouts and
        # every module before allowing this comparison to change either.
        for build, variant in ((a, check.native.lark), (b, check.native.kestrel)):
            profile = variant.profile()
            check.match(build["layout"], profile["source"]["jsr_acc.h"], "phase layout")
            check.match(build["shaders"], profile["shaders"], "stage set")
    else:
        check.match(a["layout"], b["layout"], "layout")
        check.match(a["shaders"].keys(), b["shaders"].keys(), "shader inventory")
    for key in ("droiddeck", "zerofg", "ndk", "pairCheck"):
        check.match(a[key], b[key], key)
    changed = {k for k, v in a["shaders"].items() if v != b["shaders"][k]}
    check.match(
        changed,
        {"phase", "quad", "any", "show_any"}
        if finch or kestrel
        else {"phase", "any", "show_any"}
        if wren or lark
        else {"any", "show_any"}
        if smooth
        else {"quad"}
        if brake or direction
        else {"phase", "quad"},
        "changed shader stages",
    )
    left, right = recovery["comparison"], tide["comparison"]
    check.match(left.keys(), right.keys(), "comparison inventory")
    changed = {k for k, v in left.items() if v != right[k]}
    check.match(
        changed, {"coast/staging/" + name for name in check.MODULES}, "changed files"
    )


def check_scores(left, right):
    """Tie both native replays to the measurements in this source export."""
    root = check.native.DEV
    name = right["trial"]
    if name == "direction":
        import finch_results

        direction = check.native.direction
        check.match(left["trial"], "finch", "direction baseline")
        for build, profile in (
            (left, check.native.finch.profile()),
            (right, direction.profile()),
        ):
            check.match(build["replay"], profile["executable"], "direction replay")
            check.match(build["shaders"], profile["shaders"], "direction stages")
        scores = finch_results.RECORD
        files = check.read(root / "EXPORT.json")["files"]
        check.match(
            check.digest(scores),
            files.get(scores.relative_to(root).as_posix()),
            "Finch evidence",
        )
        data = finch_results.verify(check.read(scores))
        list(direction.cases(data))
        return
    if (left["trial"], name) not in (
        ("tide", "swell"),
        ("swell", "surf"),
        ("surf", "wake"),
        ("wake", "brake"),
        ("brake", "reef"),
        ("reef", "cove"),
        ("cove", "finch"),
        ("direction", "wren"),
        ("wren", "smooth"),
        ("smooth", "lark"),
        ("lark", "kestrel"),
    ):
        raise ValueError("unexpected comparison")
    ledger = {"brake": "reef", "smooth": "wren"}.get(name, name)
    relative = f"zerosr/measurements/evidence/temporal/recurrent-30/{ledger}.json"
    scores = root / relative
    files = check.read(root / "EXPORT.json")["files"]
    check.match(check.digest(scores), files.get(relative), f"{name.title()} evidence")
    record = check.read(scores)
    for build in left, right:
        check.match(
            build["replay"], record["programs"][build["trial"]], "measured replay"
        )
    if ledger in ("reef", "cove", "finch", "wren", "lark", "kestrel"):
        if ledger == "kestrel":
            import kestrel_results as measured

            baseline = "lark"
            check.match(
                right["shaders"]["tally"],
                record["tally"]["kestrel"]["frag"],
                "tally shader",
            )
        elif ledger == "lark":
            import lark_results as measured

            baseline = "wren"
        elif ledger == "wren":
            import wren_results as measured

            baseline = "finch"
        elif ledger == "finch":
            import finch_results as measured

            baseline = "cove"
        elif ledger == "cove":
            import cove_results as measured

            baseline = "reef"
        else:
            import reef_results as measured

            baseline = "wake"
        control = scores.with_name(baseline + ".json")
        check.match(
            check.digest(control),
            files.get(control.relative_to(root).as_posix()),
            baseline.title() + " evidence",
        )
        for build in (left, right):
            variant = getattr(check.native, build["trial"])
            check.match(
                build["shaders"], variant.profile()["shaders"], "measured shader set"
            )
        data = measured.verify(record)
        if ledger == "kestrel":
            import kestrel_vulkan as second

            def load(path):
                check.match(
                    check.digest(path),
                    files.get(path.relative_to(root).as_posix()),
                    path.stem + " evidence",
                )
                return check.read(path)

            measured.supplementary(record, load)
            second.verify(load(second.RECORD), record, data)
        if name == "smooth":
            for k in ("any", "show_any"):
                check.match(
                    right["shaders"][k],
                    record["smooth"]["compiler"][k]["frag"],
                    "smooth fragment",
                )
            return
        if name == "brake":
            return

    check.match(set(record["compiler"]), {"phase", "any", "show_any"}, "scored stages")
    for stage, row in record["compiler"].items():
        check.match(right["shaders"][stage], row["frag"], "measured fragment shader")
        if stage != "phase":
            check.match(right["shaders"]["quad"], row["vert"], "measured vertex shader")

    if name == "wake":
        # Verify the baseline ledger as well. A new export may still
        # contain a stale comparison or a mismatched camera schedule.
        import wake_results

        control = scores.with_name("surf.json")
        check.match(
            check.digest(control),
            files.get(control.relative_to(root).as_posix()),
            "Surf evidence",
        )
        wake_results.verify(record)


def verify(
    reference,
    recovery,
    tide,
    recovery_pair,
    tide_pair,
    *,
    swell=False,
    surf=False,
    wake=False,
    brake=False,
    reef=False,
    cove=False,
    finch=False,
    direction=False,
    wren=False,
    smooth=False,
    lark=False,
    kestrel=False,
):
    summaries = []
    for build, pair in ((recovery, recovery_pair), (tide, tide_pair)):
        summary = check.compare(reference, build)
        check.verify_pair(pair, summary["comparison"])
        summaries.append(summary)
    check_pair(
        *summaries,
        swell=swell,
        surf=surf,
        wake=wake,
        brake=brake,
        reef=reef,
        cove=cove,
        finch=finch,
        direction=direction,
        wren=wren,
        smooth=smooth,
        lark=lark,
        kestrel=kestrel,
    )
    if (
        swell
        or surf
        or wake
        or brake
        or reef
        or cove
        or finch
        or direction
        or wren
        or smooth
        or lark
        or kestrel
    ):
        check_scores(*(s["native"] for s in summaries))
    overlays = [
        check.read(b / "staging/native/build.json")["overlay"] for b in (recovery, tide)
    ]
    a, b = overlays
    check.match(a.keys(), b.keys(), "header inventory")
    check.match(
        {k for k in a if a[k] != b[k]},
        {
            "jsr_acc.h",
            *(
                name.replace(".", "_") + ".h"
                for name in check.native.stages(True).values()
            ),
        }
        if kestrel
        else {
            "jsr_acc_quad_vert.h",
            "jsr_acc_phase_frag.h",
            "jsr_acc_any_frag.h",
            "jsr_acc_show_any_frag.h",
        }
        if finch
        else {"jsr_acc_phase_frag.h", "jsr_acc_any_frag.h", "jsr_acc_show_any_frag.h"}
        if wren or lark
        else {"jsr_acc_any_frag.h", "jsr_acc_show_any_frag.h"}
        if smooth
        else {"jsr_acc_quad_vert.h"}
        if brake or direction
        else {"jsr_acc_phase_frag.h", "jsr_acc_quad_vert.h"},
        "trial headers",
    )
    return [s["native"]["compositor"] for s in summaries]


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name, label in zip(
        ("reference", "recovery", "tide", "recovery_pair", "tide_pair"),
        ("reference", "control", "trial", "control_pair", "trial_pair"),
        strict=True,
    ):
        p.add_argument(name, type=Path, metavar=label)
    group = p.add_mutually_exclusive_group()
    group.add_argument(
        "--kestrel",
        action="store_true",
        help="pass Lark then Kestrel and their pairs in that order",
    )
    group.add_argument(
        "--lark",
        action="store_true",
        help="pass Smooth then Lark and their pairs in that order",
    )
    group.add_argument(
        "--smooth",
        action="store_true",
        help="pass Wren then Smooth and their pairs in that order",
    )
    group.add_argument(
        "--wren",
        action="store_true",
        help="pass Direction then Wren and their pairs in that order",
    )
    group.add_argument(
        "--direction",
        action="store_true",
        help="pass Finch then the direction check and their pairs in that order",
    )
    group.add_argument(
        "--finch",
        action="store_true",
        help="pass Cove then Finch and their pairs in that order",
    )
    group.add_argument(
        "--cove",
        action="store_true",
        help="pass Reef then Cove and their pairs in that order",
    )
    group.add_argument(
        "--reef",
        action="store_true",
        help="pass Brake then Reef and their pairs in that order",
    )
    group.add_argument(
        "--brake",
        action="store_true",
        help="pass Wake then Brake and their pairs in that order",
    )
    group.add_argument(
        "--wake",
        action="store_true",
        help="pass Surf then Wake and their pairs in that order",
    )
    group.add_argument(
        "--surf",
        action="store_true",
        help="pass Swell then Surf and their pairs in that order",
    )
    group.add_argument(
        "--swell",
        action="store_true",
        help="pass Tide then Swell and their pairs in that order",
    )
    args = p.parse_args()
    for name, pin in zip(
        ("Lark", "Kestrel")
        if args.kestrel
        else ("Smooth", "Lark")
        if args.lark
        else ("Wren", "Smooth")
        if args.smooth
        else ("Direction", "Wren")
        if args.wren
        else ("Finch", "Direction")
        if args.direction
        else ("Cove", "Finch")
        if args.finch
        else ("Reef", "Cove")
        if args.cove
        else ("Brake", "Reef")
        if args.reef
        else ("Wake", "Brake")
        if args.brake
        else ("Surf", "Wake")
        if args.wake
        else ("Swell", "Surf")
        if args.surf
        else ("Tide", "Swell")
        if args.swell
        else ("Coast recovery", "Tide"),
        verify(**vars(args)),
        strict=True,
    ):
        print(name, pin)
    print("Verified both replays and matched native payloads.")
