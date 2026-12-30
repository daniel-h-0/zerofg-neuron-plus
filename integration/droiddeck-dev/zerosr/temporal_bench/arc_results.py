"""Verify Arc, its cadence control and matched Prism replay observations."""

import json

import prism_results as prior
import recurrent_arc as arc
import recurrent_surge as surge

glide = prior.glide
crest = prior.crest
require = glide.require
RECORD = prior.RECORD.with_name("arc.json")
BOTH = ("arc_gpu", "arc_worker")
EVENTS = prior.EVENTS
CONTROLS = ("revised_worker", "surge_worker", "prism_worker", "arc_worker")
pans = prior.pans
recovery = prior.recovery


def join(ref, row):
    """Attach new observations without changing any input, motion or target."""
    require(
        {k: v for k, v in row.items() if k != "results"}
        == {k: v for k, v in ref.items() if k != "results"}
    )
    require(ref["results"].keys().isdisjoint(row["results"]))
    return {**ref, "results": {**ref["results"], **row["results"]}}


def compare_phase(rows):
    for row in rows:
        results = row["results"]
        for frozen, full in (
            ("revised_worker", "prism_worker"),
            ("surge_worker", "arc_worker"),
        ):
            require(results[frozen]["phase"] == results[full]["phase"])
        prior.check_scores(results)


def verify(obj):
    require(
        set(obj)
        == {
            "program",
            "control",
            "pulse",
            "reverse",
            "surge",
            "transfer",
            *prior.GROUPS,
        }
    )
    ctrl = obj["control"]
    require(set(ctrl) == {"program", *EVENTS})
    pins = json.loads(arc.RECORD.read_bytes())
    for control, key, source in (
        (False, "executable", obj),
        (True, "phase_executable", ctrl),
    ):
        arc.sources(pins, phase_only=control)
        glide.small.digest(source["program"])
        require(source["program"] == pins[key])
    refs = prior.verify(json.loads(prior.RECORD.read_bytes()))
    paired = prior.prior.focal.paired
    data = {
        g: list(paired(obj[g], refs[g], g, arms=BOTH, control=prior.BOTH))
        for g in prior.GROUPS
    }
    for name in EVENTS:
        data[name] = list(paired(ctrl[name], data[name], name, arms=("surge_worker",)))
        compare_phase(data[name])

    # Prism recorded phase-only results for pulse. Replay both complete models.
    data["pulse"] = []
    for ref, row in zip(refs["pulse"], obj["pulse"], strict=True):
        start = 32 - len(ref["results"]["revised_worker"]["ms"])
        crest.check_recovery(row, CONTROLS[1:], start)
        data["pulse"].append(join(ref, row))
    compare_phase(data["pulse"])

    data["reverse"] = []
    for ref, row in zip(refs["reverse"], obj["reverse"], strict=True):
        glide.check_votes(row, BOTH)
        require(row["results"][BOTH[0]]["phase"] == row["results"][BOTH[1]]["phase"])
        both = join(ref, row)
        crest.wide_metrics(both, ref["results"]["prism_worker"]["metrics"][5])
        scores = {}
        for a in both["results"].values():
            require(scores.setdefault(a["picture"], a["metrics"]) == a["metrics"])
        data["reverse"].append(both)

    # Reuse content only within a pair. The labels match even though the
    # delivered projections differ. Check against all prior clips and fit rows.
    seen = {i for g in data if g != "wide" for r in data[g] for i in r["info"]["ids"]}
    seen.update(surge.single.tile_order()[:284].ravel().tolist())
    inputs = {r["inputs"]["input"] for rows in data.values() for r in rows}
    for group in ("surge", "transfer"):
        transfer = group == "transfer"
        rows = obj[group]
        require(len(rows) == surge.COUNT)
        for i, row in enumerate(rows):
            event, (scene, offset, start, _) = surge.schedule(i, transfer=transfer)
            require(
                row["event"] == event
                and row["info"] == scene
                and row["offset"] == offset
            )
            if i % 2 == 0:
                require(seen.isdisjoint(scene["ids"]) and len(set(scene["ids"])) == 12)
                seen.update(scene["ids"])
            else:
                require(row["inputs"]["labels"] == rows[i - 1]["inputs"]["labels"])
                require(row["info"] == rows[i - 1]["info"])
            crest.check_recovery(row, CONTROLS[2:] if transfer else CONTROLS, start)
            digest = row["inputs"]["input"]
            require(digest not in inputs)
            inputs.add(digest)
        if transfer:
            for row in rows:
                prior.check_scores(row["results"])
        else:
            compare_phase(rows)
        data[group] = rows
    return data


def report(data):
    for foot in (False, True):
        for name, rows in pans(data, foot):
            for k in (
                "full",
                "balanced_gpu",
                "balanced_worker",
                *prior.prior.BOTH,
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
        for key in (*prior.prior.BOTH, *prior.BOTH, *BOTH):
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
            for ref in ("prism", "lift"):
                old = key.replace("arc", ref)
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
        **{
            k: data[k]
            for k in ("fresh", "reentry", *crest.SINGLE, "pulse", "surge", "transfer")
        },
    }
    for name, group in groups.items():
        events = (
            sorted({r["event"] for r in group})
            if name in ("bursts", "fresh", "reentry", "pulse", "surge", "transfer")
            else ()
        )
        for event in (None, *events):
            rows = [r for r in group if event is None or r["event"] == event]
            for k in (
                CONTROLS[2:]
                if name == "transfer"
                else CONTROLS
                if name in ("pulse", "surge")
                else (*prior.prior.RECOVERY, *CONTROLS)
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
