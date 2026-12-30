"""Check Prism against Lift and separate display changes from cadence recovery."""

import json

import lift_results as prior
import recurrent_prism as prism
import recurrent_pulse as pulse
import recurrent_reverse as reverse

glide = prior.glide
crest = prior.crest
require = glide.require
RECORD = prior.RECORD.with_name("prism.json")
BOTH = ("prism_gpu", "prism_worker")
CONTROLS = ("focal_worker", "phase_worker", "revised_worker")
EVENTS = prior.EVENTS
GROUPS = ("wide", "ratios", "orders", *EVENTS)
pans = prior.pans
recovery = prior.recovery


def check_scores(results):
    """A replay of the same pixels against the same target has the same score."""
    scores = {}
    for value in results.values():
        require(scores.setdefault(value["picture"], value["ms"]) == value["ms"])


def verify(obj):
    require(set(obj) == {"program", "control", "pulse", "reverse", *GROUPS})
    ctrl = obj["control"]
    require(set(ctrl) == {"program", *EVENTS})
    pins = json.loads(prism.RECORD.read_bytes())
    for control, key, source in (
        (False, "executable", obj),
        (True, "phase_executable", ctrl),
    ):
        prism.sources(pins, phase_only=control)
        glide.small.digest(source["program"])
        require(source["program"] == pins[key])
    refs = prior.verify(json.loads(prior.RECORD.read_bytes()))
    data = {
        group: list(
            prior.focal.paired(
                obj[group], refs[group], group, arms=BOTH, control=prior.BOTH
            )
        )
        for group in GROUPS
    }
    for name in EVENTS:
        data[name] = list(
            prior.focal.paired(ctrl[name], data[name], name, arms=("revised_worker",))
        )
        for row in data[name]:
            results = row["results"]
            require(
                results["revised_worker"]["phase"] == results["prism_worker"]["phase"]
            )
            check_scores(results)
    # These are different tiles even where the camera trajectories match.
    seen = {i for g in GROUPS if g != "wide" for r in data[g] for i in r["info"]["ids"]}
    inputs = {r["inputs"]["input"] for g in GROUPS for r in data[g]}
    seen.update(pulse.single.tile_order()[:284].ravel().tolist())
    rows = obj["pulse"]
    require(len(rows) == pulse.COUNT)
    for i, row in enumerate(rows):
        event, (scene, offset, start, _) = pulse.schedule(i)
        require(
            row["event"] == event and row["info"] == scene and row["offset"] == offset
        )
        require(seen.isdisjoint(scene["ids"]) and len(set(scene["ids"])) == 12)
        seen.update(scene["ids"])
        crest.check_recovery(row, CONTROLS, start)
        check_scores(row["results"])
        digest = row["inputs"]["input"]
        require(digest not in inputs)
        inputs.add(digest)
    checks = obj["reverse"]
    require(len(checks) == reverse.COUNT)
    for i, row in enumerate(checks):
        info = reverse.scene(i)
        require(row["info"] == info and seen.isdisjoint(info["ids"]))
        seen.update(info["ids"])
        require(row["inputs"]["input"] not in inputs)
        inputs.add(row["inputs"]["input"])
        glide.small.digest(row["truth"])
        glide.check_votes(row, (*prior.focal.BOTH, *prior.BOTH, *BOTH))
        scores = {}
        for a, b in (prior.focal.BOTH, prior.BOTH, BOTH):
            require(row["results"][a]["phase"] == row["results"][b]["phase"])
        crest.wide_metrics(row, row["results"]["lift_worker"]["metrics"][5])
        for value in row["results"].values():
            require(
                scores.setdefault(value["picture"], value["metrics"])
                == value["metrics"]
            )
    return {**data, "pulse": rows, "reverse": checks}


def report(data):
    for foot in (False, True):
        for name, rows in pans(data, foot):
            for k in (
                "full",
                "balanced_gpu",
                "balanced_worker",
                *prior.focal.BOTH,
                *prior.BOTH,
                *BOTH,
            ):
                print(
                    "averaged" if foot else "sharp",
                    name,
                    k,
                    glide.pool(rows, k, "wide").round(5),
                    round(crest.contrast(rows, k), 5),
                )
    for covered in (False, True):
        rows = [r for r in data["reverse"] if r["info"]["covered"] == covered]
        for key in (*prior.focal.BOTH, *prior.BOTH, *BOTH):
            print(
                "reverse",
                "averaged" if covered else "sharp",
                key,
                glide.pool(rows, key, "wide").round(5),
                round(crest.contrast(rows, key), 5),
            )
    for w in sorted((256, *glide.WIDTHS)):
        rows = [r for r in data["ratios"] if r["info"]["size"][0] == w]
        for key in BOTH:
            for ref in ("lift", "focal"):
                old = key.replace("prism", ref)
                delta = (
                    glide.pool(rows, key, "fraction")
                    / glide.pool(rows, old, "fraction")
                    - 1
                )
                same = [
                    sum(r["results"][key][f] == r["results"][old][f] for r in rows)
                    for f in ("picture", "history")
                ]
                print(
                    w,
                    key,
                    "vs",
                    ref,
                    "%",
                    (100 * delta).round(3),
                    "same displays and histories",
                    *same,
                )
    groups = {
        "combined": [r for name in EVENTS for r in data[name]],
        "bursts": data["pilot"] + data["more"],
        **{k: data[k] for k in ("fresh", "reentry", *crest.SINGLE, "pulse")},
    }
    for name, group in groups.items():
        events = (
            sorted({r["event"] for r in group})
            if name in ("bursts", "fresh", "reentry", "pulse")
            else ()
        )
        for event in (None, *events):
            rows = [r for r in group if event is None or r["event"] == event]
            for k in (
                CONTROLS
                if name == "pulse"
                else (*prior.RECOVERY, "revised_worker", "prism_worker")
            ):
                pre, post, clean, first, rms, end = recovery(rows, k)
                print(
                    name,
                    event or "all",
                    k,
                    pre,
                    post,
                    clean,
                    round(first, 5),
                    round(rms, 5),
                    end,
                )


if __name__ == "__main__":
    report(verify(json.loads(RECORD.read_bytes())))
