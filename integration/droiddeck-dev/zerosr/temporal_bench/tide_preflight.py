"""Verify two successive reconstruction trials against one native build."""

import argparse
from pathlib import Path

import coast_preflight as check


def check_pair(recovery, tide, *, swell=False):
    """Keep all sources of variation except the two intended stages fixed."""
    a, b = recovery["native"], tide["native"]
    check.match(
        (a["trial"], b["trial"]),
        ("tide", "swell") if swell else ("coast-recovery", "tide"),
        "trial order",
    )
    for key in ("droiddeck", "zerofg", "ndk", "layout", "pairCheck"):
        check.match(a[key], b[key], key)
    changed = {k for k, v in a["shaders"].items() if v != b["shaders"][k]}
    check.match(changed, {"phase", "quad"}, "changed shader stages")
    left, right = recovery["comparison"], tide["comparison"]
    check.match(left.keys(), right.keys(), "comparison inventory")
    changed = {k for k, v in left.items() if v != right[k]}
    check.match(
        changed, {"coast/staging/" + name for name in check.MODULES}, "changed files"
    )


def check_scores(left, right):
    """Tie both native replays to the measurements in this source export."""
    root = check.native.DEV
    relative = "zerosr/measurements/evidence/temporal/recurrent-30/swell.json"
    scores = root / relative
    files = check.read(root / "EXPORT.json")["files"]
    check.match(check.digest(scores), files.get(relative), "Swell evidence")
    record = check.read(scores)
    for build in left, right:
        check.match(
            build["replay"], record["programs"][build["trial"]], "measured replay"
        )
    check.match(set(record["compiler"]), {"phase", "any", "show_any"}, "scored stages")
    for stage, row in record["compiler"].items():
        check.match(right["shaders"][stage], row["frag"], "measured fragment shader")
        if stage != "phase":
            check.match(right["shaders"]["quad"], row["vert"], "measured vertex shader")


def verify(reference, recovery, tide, recovery_pair, tide_pair, *, swell=False):
    summaries = []
    for build, pair in ((recovery, recovery_pair), (tide, tide_pair)):
        summary = check.compare(reference, build)
        check.verify_pair(pair, summary["comparison"])
        summaries.append(summary)
    check_pair(*summaries, swell=swell)
    if swell:
        check_scores(*(s["native"] for s in summaries))
    overlays = [
        check.read(b / "staging/native/build.json")["overlay"] for b in (recovery, tide)
    ]
    a, b = overlays
    check.match(a.keys(), b.keys(), "header inventory")
    check.match(
        {k for k in a if a[k] != b[k]},
        {"jsr_acc_phase_frag.h", "jsr_acc_quad_vert.h"},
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
    p.add_argument(
        "--swell",
        action="store_true",
        help="pass Tide then Swell and their pairs in that order",
    )
    args = p.parse_args()
    for name, pin in zip(
        ("Tide", "Swell") if args.swell else ("Coast recovery", "Tide"),
        verify(**vars(args)),
        strict=True,
    ):
        print(name, pin)
    print("Verified both replays and matched native payloads.")
