"""Verify a matched Coast Recovery and Tide comparison against one native build."""

import argparse
from pathlib import Path

import coast_preflight as check


def check_pair(recovery, tide):
    """Keep all sources of variation except the two intended stages fixed."""
    a, b = recovery["native"], tide["native"]
    check.match((a["trial"], b["trial"]), ("coast-recovery", "tide"), "trial order")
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


def verify(reference, recovery, tide, recovery_pair, tide_pair):
    summaries = []
    for build, pair in ((recovery, recovery_pair), (tide, tide_pair)):
        summary = check.compare(reference, build)
        check.verify_pair(pair, summary["comparison"])
        summaries.append(summary)
    check_pair(*summaries)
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
    for name in ("reference", "recovery", "tide", "recovery_pair", "tide_pair"):
        p.add_argument(name, type=Path)
    args = p.parse_args()
    for name, pin in zip(("Coast recovery", "Tide"), verify(**vars(args)), strict=True):
        print(name, pin)
    print("Verified both replays and matched native payloads.")
