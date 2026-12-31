"""Compare Coast to Flint on identical pans and count errors after each release."""

import json

import arc_results
import flint_results as prior
import focal_results
import prism_results
import recurrent_coast as coast
import recurrent_exchange as exchange
import recurrent_spacing as spacing

glide = prior.glide
crest = prior.crest
require = glide.require
RECORD = prior.RECORD.with_name("coast.json")
BOTH = ("coast_gpu", "coast_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
RELEASE_ARMS = (*prior.RELEASE_ARMS, BOTH[1])
EVENTS = prior.EVENTS
EXTRA = prior.EXTRA
pans = prior.pans
recovery = prior.recovery
COUNTERS = prior.COUNTERS


def check_compiler(rows, pins, parent):
    require(set(rows) == {"flint", "coast"})
    require(rows["flint"] == parent["compiler"]["flint"])
    require(set(rows["coast"]) == {"phase", "any", "show_any"})
    for name, row in rows["coast"].items():
        require(set(row) == {"frag", "vert", *COUNTERS})
        require(row["frag"] == pins["shaders"][name])
        glide.small.digest(row["vert"])
        if name != "phase":
            require(row["vert"] == pins["shaders"]["quad"])
        for i, field in enumerate(COUNTERS):
            require(type(row[field]) is int and row[field] >= int(i < 3))


def shared_prefixes(rows):
    """Equal inputs must produce the same phase and error up to divergence."""
    for i, row in enumerate(rows):
        for earlier in rows[i - i % 4 : i]:
            require(row["inputs"]["labels"] == earlier["inputs"]["labels"])
            stop = next(
                (j for j, t in enumerate(row["offset"]) if t != earlier["offset"][j]),
                None,
            )
            require(stop is not None)
            for key, current in row["results"].items():
                other = earlier["results"][key]
                start = 32 - len(current["ms"])
                require(current["phase"][: stop - 7] == other["phase"][: stop - 7])
                require(current["ms"][: stop - start] == other["ms"][: stop - start])


def check_exchange(rows, refs):
    require(len(rows) == exchange.COUNT)
    inputs = {r["inputs"]["input"] for group in refs.values() for r in group}
    for i, row in enumerate(rows):
        event, (info, offset, start, _) = exchange.schedule(i)
        require(
            row["event"] == event and row["info"] == info and row["offset"] == offset
        )
        crest.check_recovery(row, WORKERS, start)
        prism_results.check_scores(row["results"])
        digest = row["inputs"]["input"]
        require(digest not in inputs)
        inputs.add(digest)
    shared_prefixes(rows)


def check_spacing(rows):
    require(len(rows) == spacing.COUNT)
    seen = set()
    for i, row in enumerate(rows):
        require(row["info"] == spacing.scene(i))
        glide.small.digest(row["truth"])
        glide.check_votes(row, (*prior.BOTH, *BOTH))
        require(row["inputs"]["input"] not in seen)
        seen.add(row["inputs"]["input"])
        values = row["results"]
        crest.wide_metrics(row, values[prior.BOTH[0]]["metrics"][5])
        scores = {}
        for gpu, worker in (prior.BOTH, BOTH):
            require(values[gpu]["phase"] == values[worker]["phase"])
            for key in (gpu, worker):
                v = values[key]
                require(scores.setdefault(v["picture"], v["metrics"]) == v["metrics"])
        if i % 4 >= 2:
            require(row["truth"] == rows[i - 2]["truth"])


def verify(obj):
    pins = json.loads(coast.RECORD.read_bytes())
    coast.sources(pins)
    parent = json.loads(prior.RECORD.read_bytes())
    refs = prior.verify(parent)
    require(
        set(obj) == {"program", "baseline", "compiler", "exchange", "spacing", *refs}
    )
    check_compiler(obj["compiler"], pins, parent)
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
    for group in (*EVENTS, *EXTRA, "resume"):
        data[group] = []
        for ref, row in zip(refs[group], obj[group], strict=True):
            start = 32 - len(ref["results"][WORKERS[0]]["ms"])
            crest.check_recovery(row, (WORKERS[1],), start)
            both = arc_results.join(ref, row)
            prism_results.check_scores(both["results"])
            data[group].append(both)

    shared_prefixes(data["resume"])
    check_exchange(obj["exchange"], refs)
    check_spacing(obj["spacing"])
    data["spacing"] = obj["spacing"]
    data["exchange"] = obj["exchange"]
    return data


def releases(rows, name):
    """Count errors on the first new arrival and over the recovery after each pause."""
    errors = [0, 0, 0, 0]
    for row in rows:
        require(row["event"] in exchange.EVENTS)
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
            print(w, key, "vs Flint %", (100 * delta).round(4), *same)
    for i, row in enumerate(data["spacing"]):
        for key in (*prior.BOTH, *BOTH):
            print(
                "spacing",
                i,
                key,
                glide.pool([row], key, "wide").round(5),
                round(crest.contrast([row], key), 5),
            )
    groups = {
        "combined": [row for g in EVENTS for row in data[g]],
        "bursts": data["pilot"] + data["more"],
        **{
            name: data[name]
            for name in (
                "fresh",
                "reentry",
                *crest.SINGLE,
                *EXTRA,
                "resume",
                "exchange",
            )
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

    for event in exchange.EVENTS:
        rows = [r for r in data["exchange"] if r["event"] == event]
        for key in WORKERS:
            print("exchange release", event, key, *releases(rows, key))
    for event in ("queued", "caught", "mixed"):
        rows = [r for r in data["resume"] if r["event"] == event]
        for key in RELEASE_ARMS:
            print("release", event, key, *releases(rows, key))


if __name__ == "__main__":
    report(verify(json.loads(RECORD.read_bytes())))
