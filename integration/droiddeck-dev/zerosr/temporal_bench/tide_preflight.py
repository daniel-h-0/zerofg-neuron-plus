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
):
    """Keep all sources of variation except the intended stages fixed."""
    if sum((swell, surf, wake, brake, reef, cove, finch)) > 1:
        raise ValueError("select one comparison")
    a, b = recovery["native"], tide["native"]
    check.match(
        (a["trial"], b["trial"]),
        ("cove", "finch")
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
    for key in ("droiddeck", "zerofg", "ndk", "layout", "pairCheck"):
        check.match(a[key], b[key], key)
    changed = {k for k, v in a["shaders"].items() if v != b["shaders"][k]}
    check.match(
        changed,
        {"phase", "quad", "any", "show_any"}
        if finch
        else {"quad"}
        if brake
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
    if (left["trial"], name) not in (
        ("tide", "swell"),
        ("swell", "surf"),
        ("surf", "wake"),
        ("wake", "brake"),
        ("brake", "reef"),
        ("reef", "cove"),
        ("cove", "finch"),
    ):
        raise ValueError("unexpected comparison")
    ledger = "reef" if name == "brake" else name
    relative = f"zerosr/measurements/evidence/temporal/recurrent-30/{ledger}.json"
    scores = root / relative
    files = check.read(root / "EXPORT.json")["files"]
    check.match(check.digest(scores), files.get(relative), f"{name.title()} evidence")
    record = check.read(scores)
    for build in left, right:
        check.match(
            build["replay"], record["programs"][build["trial"]], "measured replay"
        )
    if ledger in ("reef", "cove", "finch"):
        if ledger == "finch":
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
        measured.verify(record)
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
    )
    if swell or surf or wake or brake or reef or cove or finch:
        check_scores(*(s["native"] for s in summaries))
    overlays = [
        check.read(b / "staging/native/build.json")["overlay"] for b in (recovery, tide)
    ]
    a, b = overlays
    check.match(a.keys(), b.keys(), "header inventory")
    check.match(
        {k for k in a if a[k] != b[k]},
        {
            "jsr_acc_quad_vert.h",
            "jsr_acc_phase_frag.h",
            "jsr_acc_any_frag.h",
            "jsr_acc_show_any_frag.h",
        }
        if finch
        else {"jsr_acc_quad_vert.h"}
        if brake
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
        ("Cove", "Finch")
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
