"""Pair the compiled Crest replays with Glide and audit every phase decision."""

import json

import glide_results as glide
import numpy as np
import recurrent_burst as burst
import recurrent_crest as crest
import recurrent_subpixel as sub

RECORD = glide.RECORD.with_name("crest.json")
BOTH = ("crest_gpu", "crest_worker")
RECOVERY = ("full", "glide_worker", "crest_worker")
ADDITIONAL = ("full", *glide.BOTH, *BOTH)
SINGLE = ("skip", "extra", "stop")
require = glide.require


def check_recovery(row, arms, start):
    glide.check_votes(row, arms)
    for a in row["results"].values():
        require(a["wrong"] == burst.single.wrong(a["phase"], row["offset"]))
        glide.vector(a["ms"], 32 - start)


def bursts(rows, extra):
    require(len(rows) == burst.COUNT)
    for i, row in enumerate(rows):
        event, (info, offsets, start, _) = burst.schedule(i, extra)
        require(
            row["event"] == event and row["info"] == info and row["offset"] == offsets
        )
        check_recovery(row, RECOVERY, start)


def wide_metrics(row, target):
    for a in row["results"].values():
        require(len(a["metrics"]) == 6 and a["metrics"][5] == target)
        for j, (v, n) in enumerate(
            zip(a["metrics"], (12, 11, 8, 12, 12, 12), strict=True)
        ):
            glide.vector(v, n, signed=(j == 4))
        require(min(target) > 0)


def additional(rows, originals):
    todo = {
        (n, foot)
        for n in range(len(sub.VELOCITIES), len(sub.ALL_VELOCITIES))
        for foot in (False, True)
    }
    sources = {r["source"] for r in originals}
    refs = {}
    for row in rows:
        case = tuple(row["case"])
        require(case in todo)
        todo.remove(case)
        i, foot = case
        require(type(foot) is bool and tuple(row["step"]) == sub.ALL_VELOCITIES[i])
        glide.check_votes(row, ADDITIONAL)
        for k in ("source", "truth"):
            glide.small.digest(row[k])
        target = row["results"]["full"]["metrics"][5]
        wide_metrics(row, target)
        require(row["results"][BOTH[0]]["phase"] == row["results"][BOTH[1]]["phase"])
        identity = (row["source"], row["truth"], row["inputs"]["labels"], target)
        require(
            row["source"] not in sources and refs.setdefault(i, identity) == identity
        )
    require(not todo and len({ref[0] for ref in refs.values()}) == len(sub.ADDITIONAL))


def paired(rows, refs, group):
    pending = {r["inputs"]["input"]: r for r in refs}
    require(len(pending) == len(refs))
    for row in rows:
        ref = pending.pop(row["inputs"]["input"], None)
        require(ref is not None)
        info = {k: v for k, v in row.items() if k != "results"}
        if group == "ratios":
            info.pop("prior_history", None)
        require(info == {k: v for k, v in ref.items() if k != "results"})
        arms = BOTH if group in ("wide", "ratios") else ("crest_worker",)
        glide.check_votes(row, arms)
        if group in SINGLE:
            start = 32 - len(ref["results"]["full"]["ms"])
            check_recovery(row, arms, start)
        elif group == "orders":
            glide.small.sample(row, set(arms))
        elif group == "wide":
            wide_metrics(row, ref["results"]["full"]["metrics"][5])
        elif group == "ratios":
            at_center = row["info"]["size"][0] == 256
            require(("prior_history" in row) == at_center)
            if at_center:
                require(set(row["prior_history"]) == set(glide.BOTH))
            for k, old in zip(BOTH, glide.BOTH, strict=True):
                a, b = row["results"][k], ref["results"][old]
                glide.vector(a["ms"], 3)
                glide.small.digest(a["history"])
                if at_center:
                    glide.small.digest(row["prior_history"][old])
                    require(a["history"] == row["prior_history"][old])
                if a["picture"] == b["picture"]:
                    require(a["ms"] == b["ms"])
        yield {**row, "results": {**ref["results"], **row["results"]}}
    require(not pending)


def verify(obj):
    require(
        set(obj)
        == {
            "program",
            "wide",
            "additional",
            "ratios",
            "orders",
            "pilot",
            "more",
            *SINGLE,
        }
    )
    glide.small.digest(obj["program"])
    pins = json.loads(crest.RECORD.read_bytes())
    crest.sources(pins)
    require(obj["program"] == pins["executable"])
    old = glide.verify(json.loads(glide.RECORD.read_bytes()))
    old["ratios"] = old["fraction"] + glide.verify_ratios(
        json.loads(glide.RATIOS.read_bytes()), old["fraction"]
    )
    out = dict(obj)
    for name in ("wide", "ratios", "orders", *SINGLE):
        out[name] = list(paired(obj[name], old[name], name))
    additional(obj["additional"], old["wide"])
    bursts(obj["pilot"], False)
    bursts(obj["more"], True)
    return out


def contrast(rows, k):
    cross, energy = np.array([r["results"][k]["metrics"][4:] for r in rows]).sum((0, 2))
    return cross / energy


def summary(rows, k):
    pre, post, clean, _ = glide.recovery(rows, k)
    # Each clip has equal weight, including those that start one or two
    # pictures later. Only the surviving pictures after the event count.
    ms = [r["results"][k]["ms"] for r in rows]
    first = np.sqrt(np.mean([m[0] for m in ms]))
    rms = np.sqrt(np.mean([np.mean(m) for m in ms]))
    return pre, post, clean, first, rms


def report(data):
    for covered in (False, True):
        rows = [r for r in data["wide"] if r["case"][1] == covered]
        for key in ("full", "balanced_gpu", "balanced_worker", *glide.BOTH, *BOTH):
            a = glide.pool(rows, key, "wide")
            print(
                "1080p",
                covered,
                key,
                a.round(4),
                "contrast",
                round(contrast(rows, key), 4),
            )
        for k, old in zip(BOTH, glide.BOTH, strict=True):
            ratio = np.array(
                [
                    glide.pool([r], k, "wide") / glide.pool([r], old, "wide")
                    for r in rows
                ]
            )
            print(
                k,
                "wins",
                (ratio < 1).sum(0),
                "worst %",
                ((ratio.max(0) - 1) * 100).round(2),
            )
    for covered in (False, True):
        rows = [r for r in data["additional"] if r["case"][1] == covered]
        for k in ADDITIONAL:
            print(
                "Additional",
                covered,
                k,
                glide.pool(rows, k, "wide").round(4),
                round(contrast(rows, k), 4),
            )
    for w in sorted((*glide.WIDTHS, 256)):
        rows = [r for r in data["ratios"] if r["info"]["size"][0] == w]
        for k, old in zip(BOTH, glide.BOTH, strict=True):
            delta = (
                glide.pool(rows, k, "fraction") / glide.pool(rows, old, "fraction") - 1
            )
            same = sum(
                r["results"][k]["picture"] == r["results"][old]["picture"] for r in rows
            )
            print(w, k, "vs Glide %", (delta * 100).round(2), "identical", same)
    for event in glide.small.EVENTS:
        rows = [r for r in data["orders"] if r["event"] == event]
        print(
            event,
            [
                sum(len(r["results"][k]["wrong"]) for r in rows)
                for k in RECOVERY
                if k in rows[0]["results"]
            ],
        )
    for group in ("pilot", "more", *SINGLE):
        for event in (
            (None, *burst.SCHEDULES) if group in ("pilot", "more") else (None,)
        ):
            rows = [r for r in data[group] if event is None or r["event"] == event]
            for k in RECOVERY:
                pre, post, clean, first, rms = summary(rows, k)
                print(
                    group,
                    event or "all",
                    k,
                    pre,
                    post,
                    clean,
                    round(first, 4),
                    round(rms, 4),
                )


if __name__ == "__main__":
    report(verify(json.loads(RECORD.read_bytes())))
