"""Check Kestrel and Merlin against the same native reference and paired artifact trees."""

import argparse
from pathlib import Path

import coast_preflight as check
import merlin_results as results

CHANGED = {"phase", "tally", "any", "show_any"}


def compare(left, right, meta):
    before, after = left["native"], right["native"]
    for record, name in ((before, "kestrel"), (after, "merlin")):
        check.match(record["trial"], name, "trial order")
        pin = getattr(check.native, name).profile()
        check.match(record["layout"], pin["source"]["jsr_acc.h"], "layout")
        check.match(record["shaders"], pin["shaders"], "shader inventory")
        check.match(record["replay"], meta["programs"][name], "scored replay")
    for k in ("droiddeck", "zerofg", "ndk", "pairCheck", "layout"):
        check.match(before[k], after[k], k)
    check.match(after["shaders"], meta["shaders"], "measured shaders")
    check.match(
        {k for k, v in before["shaders"].items() if after["shaders"][k] != v},
        CHANGED,
        "changed shader stages",
    )
    a, b = left["comparison"], right["comparison"]
    check.match(a.keys(), b.keys(), "comparison inventory")
    check.match(
        {k for k, v in a.items() if b[k] != v},
        {"coast/staging/" + k for k in check.MODULES},
        "changed artifacts",
    )


def verify(reference, kestrel, merlin, baseline_pair, trial_pair):
    summaries = []
    overlays = []
    for directory, pair in ((kestrel, baseline_pair), (merlin, trial_pair)):
        summary = check.compare(reference, directory)
        check.verify_pair(pair, summary["comparison"])
        summaries.append(summary)
        overlays.append(check.read(directory / "staging/native/build.json")["overlay"])
    results.load()
    compare(*summaries, results.manifest())
    a, b = overlays
    check.match(a.keys(), b.keys(), "header set")
    expected = {
        v.replace(".", "_") + ".h"
        for k, v in check.native.stages(True).items()
        if k in CHANGED
    }
    check.match({k for k, v in a.items() if b[k] != v}, expected, "shader headers")
    return [r["native"]["compositor"] for r in summaries]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("reference", "kestrel", "merlin", "baseline_pair", "trial_pair"):
        parser.add_argument(key, type=Path)
    for name, digest in zip(
        ("Kestrel", "Merlin"), verify(**vars(parser.parse_args())), strict=True
    ):
        print(name, digest)
