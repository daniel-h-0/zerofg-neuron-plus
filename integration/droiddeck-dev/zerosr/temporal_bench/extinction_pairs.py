"""Check the small-light revision against the unchanged surface and HUD tests."""

import argparse
import hashlib
import json
from pathlib import Path

import highlight_pairs as prior
import hud_regions as hud
import lighting_pairs as lights
import numpy as np
import phase_trace
import point_pairs
from recording_pairs import _hashes


def check_overlays(data, base, overlay):
    cases = data["hud"]
    if cases.keys() != overlay.keys():
        raise ValueError("different overlay sizes")
    index = {
        row["size"]: (i, row)
        for i, row in enumerate(base["recorded"])
        if row["clip"] == hud.CLIP
    }
    changes = data["replays"]["recorded"]["changes"]
    for size, modes in cases.items():
        if modes.keys() != overlay[size].keys():
            raise ValueError("different overlay modes")
        i, ref = index[size]
        for mode, routes in modes.items():
            if set(routes) != {"gpu", "npu"}:
                raise ValueError("missing overlay route")
            for j, arm in enumerate(("gpu", "npu")):
                item = routes[arm]
                initial = overlay[size][mode]["r3-" + arm]
                scores = ref[mode]["scores"][arm]
                if mode == "rgss":
                    scores = changes.get(str(2 * i + j), scores)
                elif item["scores"] != initial["scores"]:
                    raise ValueError("single-frame overlay changed")
                hud.check_case(
                    item,
                    ref[mode],
                    initial,
                    data["files"]["chain"],
                    initial["knots"],
                    scores,
                )


def check_controls(data, old, base, sparse):
    """Reuse byte-verified controls and require matching automatic camera votes."""
    if set(data["slow"]) != {"gpu-new", "npu-new"}:
        raise ValueError("different slow-motion routes")
    prior.check_slow(
        {"files": data["files"], "slow": old["slow"] | data["slow"]}, base, sparse
    )
    if data["automatic"].keys() != old["automatic"].keys():
        raise ValueError("different camera recordings")
    paired = {}
    for clip, item in data["automatic"].items():
        ref = old["automatic"][clip]
        if item.keys() != ref.keys() or item["maps"] != ref["maps"]:
            raise ValueError("different motion reference")
        pair = paired[clip] = {"maps": item["maps"]}
        for arm in ("gpu", "npu_reference"):
            pair[arm] = ref[arm] | {"after": item[arm]}
            before, after = ref[arm]["after"], item[arm]
            if before[0] == after[0] and before[2] != after[2]:
                raise ValueError("inconsistent overlay replay score")
    prior.check_phases({"small": data["small"], "automatic": paired}, sparse)


def load(path, folder=None, *, regenerate=False):
    root = folder or path.parent
    data = json.loads(path.read_bytes())

    def checked(key, filename):
        raw = (root / filename).read_bytes()
        if hashlib.sha256(raw).hexdigest() != key:
            raise ValueError("different parent " + filename)
        return json.loads(raw)

    base = checked(data["placement"], "placement-26.json")
    sparse = checked(data["sparse"], "sparse-26.json")
    local = checked(data["local"]["baseline"], "surface-local-27.json")
    old = checked(data["highlights"], "highlights-27.json")
    checked(data["overlay"], "overlay-27.json")
    overlay = hud.load(root / "overlay-27.json")  # also checks the R5 report
    if (
        data["placement"] != old["placement"]
        or data["sparse"] != old["sparse"]
        or data["local"]["baseline"] != old["local"]["baseline"]
    ):
        raise ValueError("mismatched controls")
    files = data["files"]
    if files.keys() != old["files"].keys():
        raise ValueError("missing build")
    _hashes(*files.values())
    lights.checked(data, base, revision="r6")
    phase_trace.audit_data(data, root)
    prior.check_local(data, base, local)
    check_controls(data, old, base, sparse)
    check_overlays(data, base, overlay)
    chains = {
        "full": base["files"]["full_jitter"],
        "sparse": sparse["systems"]["sparse"]["executable"],
        "r5": old["files"]["chain"],
        "r6": files["chain"],
    }
    point_pairs.check(
        data["points"], chains, base["files"]["worker"], regenerate=regenerate
    )
    return data


def report(data, root):
    point_pairs.report(data["points"])
    prior.recordings(data, root)
    print("Overlay", *hud.FIELDS)
    for size, modes in data["hud"].items():
        for mode, routes in modes.items():
            for arm, item in routes.items():
                print(size, mode, arm, np.array(item["scores"][-3]).round(4))
    for item in data["local"]["regions"]:
        for arm, scores in item["scores"].items():
            print(
                item["clip"],
                arm,
                "fine / grid / change",
                np.array(scores)[[0, 1, 3]].round(5),
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument(
        "--regenerate", action="store_true", help="recreate and hash all point inputs"
    )
    args = parser.parse_args()
    report(load(args.path, regenerate=args.regenerate), args.path.parent)
