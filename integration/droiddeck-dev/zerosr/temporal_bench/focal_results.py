"""Audit compiled Focal frames and join them to the matching Crest controls."""

import json

import crest_results as crest
import recurrent_focal as focal
import recurrent_rapid as rapid

glide = crest.glide
require = glide.require
RECORD = crest.RECORD.with_name("focal.json")
BOTH = ("focal_gpu", "focal_worker")
RECOVERY = ("full", "crest_worker", "focal_worker")
GROUPS = ("wide", "ratios", "orders", "pilot", "more", *crest.SINGLE)


def paired(rows, prior, group, *, arms=BOTH, control=crest.BOTH):
    """Require identical deliveries, targets and motion on both sides."""
    refs = {r["inputs"]["input"]: r for r in prior}
    require(len(refs) == len(prior))
    for row in rows:
        ref = refs.pop(row["inputs"]["input"], None)
        require(ref is not None)
        require(
            {k: v for k, v in row.items() if k != "results"}
            == {k: v for k, v in ref.items() if k not in ("results", "prior_history")}
        )
        if group in ("wide", "ratios"):
            # Crest did not include Balanced on sheets 6-8.
            extra = group == "wide" and "balanced_gpu" not in ref["results"]
            glide.check_votes(
                row, arms + (("balanced_gpu", "balanced_worker") if extra else ())
            )
            if extra:
                require(
                    row["results"]["balanced_gpu"]["phase"]
                    == row["results"]["balanced_worker"]["phase"]
                )
            require(
                row["results"][arms[0]]["phase"] == row["results"][arms[1]]["phase"]
            )
            for key, old in zip(arms, control, strict=True):
                a, b = row["results"][key], ref["results"][old]
                if group == "ratios":
                    glide.vector(a["ms"], 3)
                    glide.small.digest(a["history"])
                if a["picture"] == b["picture"]:
                    metric = "ms" if group == "ratios" else "metrics"
                    require(a[metric] == b[metric])
            if group == "wide":
                crest.wide_metrics(row, ref["results"]["full"]["metrics"][5])
        elif group == "orders":
            glide.small.sample(row, {arms[-1]})
        else:
            start = 32 - len(ref["results"]["full"]["ms"])
            crest.check_recovery(row, (arms[-1],), start)
        yield {**row, "results": {**ref["results"], **row["results"]}}
    require(not refs)


def verify(obj):
    require(set(obj) == {"program", "fresh", *GROUPS})
    pins = json.loads(focal.RECORD.read_bytes())
    focal.sources(pins)
    glide.small.digest(obj["program"])
    require(obj["program"] == pins["executable"])
    prior = crest.verify(json.loads(crest.RECORD.read_bytes()))
    prior["wide"] = prior["wide"] + prior["additional"]
    out = {g: list(paired(obj[g], prior[g], g)) for g in GROUPS}
    fresh = obj["fresh"]
    require(len(fresh) == rapid.COUNT)
    seen = {r["inputs"]["input"] for g in GROUPS for r in out[g]}
    for i, row in enumerate(fresh):
        event, (scene, offset, start, _) = rapid.schedule(i)
        require(
            row["info"] == scene and row["offset"] == offset and row["event"] == event
        )
        crest.check_recovery(row, RECOVERY, start)
        require(row["inputs"]["input"] not in seen)
        seen.add(row["inputs"]["input"])
    return {**out, "fresh": fresh}


def recovery(rows, key):
    return (
        *crest.summary(rows, key),
        sum(31 in r["results"][key]["wrong"] for r in rows),
    )


def report(data):
    for foot in (False, True):
        for name, indices in (
            ("original", range(6)),
            ("vertical", (8,)),
            ("all", range(9)),
        ):
            rows = [
                r
                for r in data["wide"]
                if r["case"][0] in indices and r["case"][1] == foot
            ]
            balanced = ("balanced_gpu", "balanced_worker")
            for key in ("full", *balanced, *glide.BOTH, *crest.BOTH, *BOTH):
                print(
                    "averaged" if foot else "sharp",
                    name,
                    key,
                    glide.pool(rows, key, "wide").round(5),
                    round(crest.contrast(rows, key), 5),
                )
    for width in sorted((256, *glide.WIDTHS)):
        rows = [r for r in data["ratios"] if r["info"]["size"][0] == width]
        for key, old, first in zip(BOTH, crest.BOTH, glide.BOTH, strict=True):
            current = glide.pool(rows, key, "fraction")
            changes = [
                (100 * (current / glide.pool(rows, k, "fraction") - 1)).round(3)
                for k in (old, first)
            ]
            same = [
                sum(r["results"][key][field] == r["results"][old][field] for r in rows)
                for field in ("picture", "history")
            ]
            print(
                width,
                key,
                "vs Crest and Glide %",
                *changes,
                "same displays and histories",
                *same,
            )
    for event in glide.small.EVENTS:
        rows = [r for r in data["orders"] if r["event"] == event]
        print(
            event,
            [sum(len(r["results"][k]["wrong"]) for r in rows) for k in RECOVERY[1:]],
        )
    for group in ("pilot", "more", "both", "fresh", *crest.SINGLE):
        group_rows = data["pilot"] + data["more"] if group == "both" else data[group]
        events = (
            sorted({r["event"] for r in group_rows})
            if group in ("both", "fresh")
            else ()
        )
        for event in (None, *events):
            rows = [r for r in group_rows if event is None or event == r["event"]]
            for k in RECOVERY:
                pre, post, clean, first, rms, end = recovery(rows, k)
                print(
                    group,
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
