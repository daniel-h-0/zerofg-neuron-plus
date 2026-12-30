"""Audit Lift against the matched Focal replay and separate restart controls."""

import json

import focal_results as focal
import recurrent_lift as lift
import recurrent_reentry as reentry

glide = focal.glide
crest = focal.crest
require = glide.require
RECORD = focal.RECORD.with_name("lift.json")
BOTH = ("lift_gpu", "lift_worker")
RECOVERY = ("full", "focal_worker", "phase_worker", "lift_worker")
EVENTS = ("pilot", "more", "fresh", "reentry", *crest.SINGLE)
GROUPS = (*focal.GROUPS, "fresh")
recovery = focal.recovery


def verify(obj):
    require(set(obj) == {"program", "reentry", "control", *GROUPS})
    pins = json.loads(lift.RECORD.read_bytes())
    lift.sources(pins)
    glide.small.digest(obj["program"])
    require(obj["program"] == pins["executable"])
    lift.sources(pins, phase_only=True)
    ctrl = obj["control"]
    require(set(ctrl) == {"program", *EVENTS})
    glide.small.digest(ctrl["program"])
    require(ctrl["program"] == pins["phase_executable"])
    refs = focal.verify(json.loads(focal.RECORD.read_bytes()))
    data = {
        group: list(
            focal.paired(obj[group], refs[group], group, arms=BOTH, control=focal.BOTH)
        )
        for group in GROUPS
    }
    # Reserve separate patches for the schedules run after the fit.
    seen = {
        i
        for group in GROUPS
        if group != "wide"
        for row in data[group]
        for i in row["info"]["ids"]
    }
    inputs = {r["inputs"]["input"] for group in GROUPS for r in data[group]}
    rows = obj["reentry"]
    require(len(rows) == reentry.COUNT)
    for i, row in enumerate(rows):
        event, (scene, offset, start, _) = reentry.schedule(i)
        require(
            row["event"] == event and row["info"] == scene and row["offset"] == offset
        )
        require(seen.isdisjoint(scene["ids"]) and len(set(scene["ids"])) == 12)
        seen.update(scene["ids"])
        crest.check_recovery(row, ("full", "focal_worker", "lift_worker"), start)
        digest = row["inputs"]["input"]
        require(digest not in inputs)
        inputs.add(digest)
    data["reentry"] = rows
    for name in EVENTS:
        joined = list(
            focal.paired(ctrl[name], data[name], name, arms=("phase_worker",))
        )
        for row in joined:
            results = row["results"]
            require(results["phase_worker"]["phase"] == results["lift_worker"]["phase"])
            if results["phase_worker"]["picture"] == results["focal_worker"]["picture"]:
                require(results["phase_worker"]["ms"] == results["focal_worker"]["ms"])
        data[name] = joined
    return data


def pans(data, foot):
    rows = [r for r in data["wide"] if r["case"][1] == foot]
    yield "all", rows
    yield "original", [r for r in rows if r["case"][0] < 6]
    yield "vertical", [r for r in rows if r["case"][0] == 8]


def report(data):
    for foot in (False, True):
        for name, rows in pans(data, foot):
            for k in ("full", "balanced_gpu", "balanced_worker", *focal.BOTH, *BOTH):
                print(
                    "averaged" if foot else "sharp",
                    name,
                    k,
                    glide.pool(rows, k, "wide").round(5),
                    round(crest.contrast(rows, k), 5),
                )
    for width in sorted((256, *glide.WIDTHS)):
        rows = [r for r in data["ratios"] if r["info"]["size"][0] == width]
        for k, old in zip(BOTH, focal.BOTH, strict=True):
            delta = (
                glide.pool(rows, k, "fraction") / glide.pool(rows, old, "fraction") - 1
            )
            same = [
                sum(r["results"][k][key] == r["results"][old][key] for r in rows)
                for key in ("picture", "history")
            ]
            print(
                width,
                k,
                "change %",
                (100 * delta).round(3),
                "same displays and histories",
                *same,
            )
    for e in glide.small.EVENTS:
        rows = [r for r in data["orders"] if r["event"] == e]
        print(
            e,
            [
                sum(len(r["results"][key]["wrong"]) for r in rows)
                for key in ("focal_worker", "lift_worker")
            ],
        )
    groups = {
        "combined": [r for name in EVENTS for r in data[name]],
        "bursts": data["pilot"] + data["more"],
        **{name: data[name] for name in ("fresh", "reentry", *crest.SINGLE)},
    }
    for name, s in groups.items():
        events = (
            sorted({r["event"] for r in s})
            if name in ("bursts", "fresh", "reentry")
            else ()
        )
        for e in (None, *events):
            rows = [r for r in s if e is None or r["event"] == e]
            for k in RECOVERY:
                pre, post, clean, first, rms, end = recovery(rows, k)
                print(
                    name,
                    e or "all",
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
