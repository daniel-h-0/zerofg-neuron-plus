"""Audit Beam against pinned Arc observations and matched recovery inputs."""

import json

import arc_results as prior

import recurrent_beam as beam
import recurrent_signal as signal

glide = prior.glide
crest = prior.crest
require = glide.require
RECORD = prior.RECORD.with_name("beam.json")
BOTH = ("beam_gpu", "beam_worker")
EVENTS = prior.EVENTS
EXTRA = ("pulse", "surge", "transfer")
pans = prior.pans
recovery = prior.recovery


def check_signal(rows, data):
    """Each quartet changes delivery on a single new set of patches."""
    require(len(rows) == signal.COUNT)
    seen = {
        i for g in data if g != "wide" for row in data[g] for i in row["info"]["ids"]
    }
    seen.update(signal.single.tile_order()[:284].ravel().tolist())
    inputs = {r["inputs"]["input"] for group in data.values() for r in group}
    for i, row in enumerate(rows):
        event, (scene, offset, start, _) = signal.schedule(i)
        require(
            row["event"] == event and row["info"] == scene and row["offset"] == offset
        )
        crest.check_recovery(row, (prior.BOTH[-1], BOTH[-1]), start)
        prior.prior.check_scores(row["results"])
        digest = row["inputs"]["input"]
        require(digest not in inputs)
        inputs.add(digest)
        if i % len(signal.EVENTS) == 0:
            require(seen.isdisjoint(scene["ids"]) and len(set(scene["ids"])) == 12)
            seen.update(scene["ids"])
        else:
            require(row["inputs"]["labels"] == rows[i - 1]["inputs"]["labels"])


COUNTERS = (
    "Registers used",
    "Max Waves Per Core",
    "Instruction Count",
    "STP Count",
    "LDP Count",
)


def check_compiler(rows, pins):
    """Match each static observation to the tested fragment binary."""
    require(set(rows) == {"arc", "beam"})
    for model, record in (
        ("beam", pins),
        ("arc", json.loads(beam.arc.RECORD.read_bytes())),
    ):
        require(set(rows[model]) == {"any", "show_any", "phase"})
        for name, values in rows[model].items():
            require(set(values) == {"frag", *COUNTERS})
            require(values["frag"] == record["shaders"][name])
            for i, counter in enumerate(COUNTERS):
                require(type(values[counter]) is int and values[counter] >= (i < 3))


def verify(obj):
    pins = json.loads(beam.RECORD.read_bytes())
    beam.sources(pins)
    parent = json.loads(prior.RECORD.read_bytes())
    refs = prior.verify(parent)
    require(set(obj) == {"program", "baseline", "signal", "compiler", *refs})
    check_compiler(obj["compiler"], pins)
    glide.small.digest(obj["program"])
    require(
        obj["program"] == pins["executable"] and obj["baseline"] == parent["program"]
    )
    paired = prior.prior.prior.focal.paired
    data = {
        group: list(
            paired(obj[group], refs[group], group, arms=BOTH, control=prior.BOTH)
        )
        for group in ("wide", "ratios", "orders")
    }
    data["reverse"] = []
    for ref, row in zip(refs["reverse"], obj["reverse"], strict=True):
        glide.check_votes(row, BOTH)
        require(row["results"][BOTH[0]]["phase"] == row["results"][BOTH[1]]["phase"])
        both = prior.join(ref, row)
        crest.wide_metrics(both, ref["results"][prior.BOTH[-1]]["metrics"][5])
        scores = {}
        for a in both["results"].values():
            require(scores.setdefault(a["picture"], a["metrics"]) == a["metrics"])
        data["reverse"].append(both)
    for group in (*EVENTS, *EXTRA):
        rows = obj[group]
        require(len(rows) == len(refs[group]))
        data[group] = []
        for ref, row in zip(refs[group], rows, strict=True):
            start = 32 - len(ref["results"][prior.BOTH[-1]]["ms"])
            crest.check_recovery(row, (BOTH[-1],), start)
            both = prior.join(ref, row)
            prior.prior.check_scores(both["results"])
            data[group].append(both)
    check_signal(obj["signal"], data)
    data["signal"] = obj["signal"]
    return data


def report(data):
    for foot in (False, True):
        label = "averaged" if foot else "sharp"
        for name, rows in pans(data, foot):
            for key in ("full", "balanced_gpu", "balanced_worker", *prior.BOTH, *BOTH):
                print(
                    label,
                    name,
                    key,
                    glide.pool(rows, key, "wide").round(5),
                    round(crest.contrast(rows, key), 5),
                )
        checks = [r for r in data["reverse"] if r["info"]["covered"] == foot]
        for key in (*prior.BOTH, *BOTH):
            print(
                "reverse",
                label,
                key,
                glide.pool(checks, key, "wide").round(5),
                round(crest.contrast(checks, key), 5),
            )
    for w in sorted((256, *glide.WIDTHS)):
        rows = [r for r in data["ratios"] if r["info"]["size"][0] == w]
        for key, ref in zip(BOTH, prior.BOTH, strict=True):
            delta = (
                glide.pool(rows, key, "fraction") / glide.pool(rows, ref, "fraction")
                - 1
            )
            same = [
                sum(r["results"][key][f] == r["results"][ref][f] for r in rows)
                for f in ("picture", "history", "phase")
            ]
            print(w, key, "vs Arc %", (100 * delta).round(4), *same)
    groups = {
        "combined": [row for g in EVENTS for row in data[g]],
        "bursts": data["pilot"] + data["more"],
        **{
            name: data[name]
            for name in ("fresh", "reentry", *crest.SINGLE, *EXTRA, "signal")
        },
    }
    for name, rows in groups.items():
        events = sorted({r["event"] for r in rows}) if name != "combined" else []
        for event in (None, *(events if len(events) > 1 else ())):
            selected = [r for r in rows if event is None or r["event"] == event]
            for key in (prior.BOTH[-1], BOTH[-1]):
                pre, post, clean, first, rms, end = recovery(selected, key)
                print(
                    name,
                    event or "all",
                    key,
                    pre,
                    post,
                    clean,
                    round(first, 5),
                    round(rms, 5),
                    end,
                )


if __name__ == "__main__":
    report(verify(json.loads(RECORD.read_bytes())))
