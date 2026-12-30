"""Compare Flint to Beam on identical pans and count errors after each release."""

import json

import arc_results
import beam_results as prior
import focal_results
import prism_results

import recurrent_flint as flint
import recurrent_margin as margin
import recurrent_resume as resume

glide = prior.glide
crest = prior.crest
require = glide.require
RECORD = prior.RECORD.with_name("flint.json")
BOTH = ("flint_gpu", "flint_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
RELEASE_ARMS = (*WORKERS, "margin_worker")
EVENTS = prior.EVENTS
EXTRA = (*prior.EXTRA, "signal")
pans = prior.pans
recovery = prior.recovery
COUNTERS = prior.COUNTERS


def check_compiler(rows, pins, parent, control):
    require(set(rows) == {"beam", "flint", "margin"})
    for name, record in (("beam", parent), ("flint", pins), ("margin", control)):
        require(
            set(rows[name])
            == ({"phase"} if name == "margin" else {"any", "show_any", "phase"})
        )
        for stage, values in rows[name].items():
            require(set(values) == {"frag", *COUNTERS})
            require(values["frag"] == record["shaders"][stage])
            for i, field in enumerate(COUNTERS):
                require(type(values[field]) is int and values[field] >= int(i < 3))


def check_resume(rows, data):
    """Keep a quartet together and exclude every earlier fit and recovery patch."""
    require(len(rows) == resume.COUNT)
    seen = {i for g in data if g != "wide" for r in data[g] for i in r["info"]["ids"]}
    seen.update(resume.single.tile_order()[:284].ravel().tolist())
    inputs = {r["inputs"]["input"] for rows_ in data.values() for r in rows_}
    for i, row in enumerate(rows):
        event, (info, offset, start, _) = resume.schedule(i)
        require(
            row["event"] == event and row["info"] == info and row["offset"] == offset
        )
        crest.check_recovery(row, RELEASE_ARMS, start)
        prism_results.check_scores(row["results"])
        digest = row["inputs"]["input"]
        require(digest not in inputs)
        inputs.add(digest)
        first = i - i % len(resume.EVENTS)
        if first == i:
            require(len(set(info["ids"])) == 12 and seen.isdisjoint(info["ids"]))
            seen.update(info["ids"])
        else:
            require(row["inputs"]["labels"] == rows[first]["inputs"]["labels"])
            # Enforce causality for all shared prefixes, including the first
            # release in queued and mixed runs. Their pixels and targets
            # stay identical until the second release.
            stop = next(
                j for j, t in enumerate(offset) if t != rows[first]["offset"][j]
            )
            for key in RELEASE_ARMS:
                current = row["results"][key]
                queued = rows[first]["results"][key]
                require(current["phase"][: stop - 7] == queued["phase"][: stop - 7])
                require(current["ms"][: stop - start] == queued["ms"][: stop - start])


def verify(obj):
    pins = json.loads(flint.RECORD.read_bytes())
    flint.sources(pins)
    parent = json.loads(prior.RECORD.read_bytes())
    refs = prior.verify(parent)
    require(set(obj) == {"program", "baseline", "compiler", "resume", "margin", *refs})
    require(obj["compiler"]["beam"] == parent["compiler"]["beam"])
    control = json.loads(margin.RECORD.read_bytes())
    margin.sources(control)
    check_compiler(
        obj["compiler"], pins, json.loads(flint.beam.RECORD.read_bytes()), control
    )
    glide.small.digest(obj["program"])
    require(
        obj["program"] == pins["executable"] and obj["baseline"] == parent["program"]
    )
    data = {
        group: list(
            focal_results.paired(
                obj[group], refs[group], group, arms=BOTH, control=prior.BOTH
            )
        )
        for group in ("wide", "ratios", "orders")
    }
    data["reverse"] = []
    for ref, row in zip(refs["reverse"], obj["reverse"], strict=True):
        glide.check_votes(row, BOTH)
        require(row["results"][BOTH[0]]["phase"] == row["results"][BOTH[1]]["phase"])
        both = arc_results.join(ref, row)
        crest.wide_metrics(both, ref["results"][WORKERS[0]]["metrics"][5])
        scores = {}
        for result in both["results"].values():
            require(
                scores.setdefault(result["picture"], result["metrics"])
                == result["metrics"]
            )
        data["reverse"].append(both)
    for group in (*EVENTS, *EXTRA):
        data[group] = []
        for ref, row in zip(refs[group], obj[group], strict=True):
            start = 32 - len(ref["results"][WORKERS[0]]["ms"])
            crest.check_recovery(row, (WORKERS[1],), start)
            both = arc_results.join(ref, row)
            prism_results.check_scores(both["results"])
            data[group].append(both)
    # Margin changes only the two-repeat release test. Keep its scope
    # explicit. Do not fill in other scores from the main executable.
    extra = obj["margin"]
    require(set(extra) == {"program", "observations"})
    require(extra["program"] == control["executable"])
    data["resume"] = list(obj["resume"])
    checks = extra["observations"]
    expected = [
        (group, i)
        for group in (*EVENTS, *EXTRA, "resume")
        for i, ref in enumerate(data[group])
        if group == "resume"
        or any(a == b for a, b in zip(ref["offset"], ref["offset"][1:]))
    ]
    require(len(checks) == len(expected) == 152)
    for (group, i), row in zip(expected, checks, strict=True):
        ref = data[group][i]
        start = 32 - len(ref["results"][WORKERS[0]]["ms"])
        crest.check_recovery(row, ("margin_worker",), start)
        both = arc_results.join(ref, row)
        prism_results.check_scores(both["results"])
        data[group][i] = both
    check_resume(data["resume"], {g: r for g, r in data.items() if g != "resume"})
    return data


def releases(rows, name):
    """Count errors on the first new arrival and over the recovery after each pause."""
    errors = [0, 0, 0, 0]
    for row in rows:
        require(row["event"] in ("caught", "mixed", "queued"))
        result = row["results"][name]
        start = 32 - len(result["ms"])
        for index, frame in enumerate((start + 2, start + 6)):
            errors[2 * index] += int(frame in result["wrong"])
            end = start + 4 if index == 0 else 32
            errors[2 * index + 1] += sum(frame <= t < end for t in result["wrong"])
    return errors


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
            print(w, key, "vs Beam %", (100 * delta).round(4), *same)
    groups = {
        "combined": [row for g in EVENTS for row in data[g]],
        "bursts": data["pilot"] + data["more"],
        **{
            name: data[name]
            for name in ("fresh", "reentry", *crest.SINGLE, *EXTRA, "resume")
        },
    }
    for name, rows in groups.items():
        events = sorted({r["event"] for r in rows}) if name != "combined" else []
        for event in (None, *(events if len(events) > 1 else ())):
            selected = [r for r in rows if event is None or r["event"] == event]
            for key in RELEASE_ARMS:
                if not all(key in row["results"] for row in selected):
                    continue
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

    for event in ("queued", "caught", "mixed"):
        rows = [r for r in data["resume"] if r["event"] == event]
        for key in RELEASE_ARMS:
            print("release", event, key, *releases(rows, key))


if __name__ == "__main__":
    report(verify(json.loads(RECORD.read_bytes())))
