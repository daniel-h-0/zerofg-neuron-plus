"""Check Kestrel against Lark with signed motion and causal recovery controls."""

import argparse
import hashlib
import math
import re
from pathlib import Path

import kestrel_arrivals as arrivals
import kestrel_control as fresh
import kestrel_cost
import kestrel_known as known
import kestrel_motion as motion
import kestrel_pairs as pairs
import kestrel_replies as replies
import kestrel_sweep as sweep
import lark_results as prior
import recurrent_kestrel as trial
from recurrent_checks import digest, require

audit = prior.audit
read = prior.read
RECORD = prior.RECORD.with_name("kestrel.json")
BOTH = ("kestrel_gpu", "kestrel_worker")
WORKERS = (prior.BOTH[1], BOTH[1])
MOTION = (*prior.BOTH, *BOTH)
EIGHTHS = (*MOTION, "balanced_gpu", "balanced_worker", "full")
RANGE = tuple(name for name in EIGHTHS if name != "full")
ABLATIONS = tuple(
    name + "_" + route for name in trial.VARIANTS[1:] for route in ("gpu", "worker")
)
LEGACY = (*prior.REPEAT, *prior.fresh.BANKS)
COUNTERS = audit.COUNTERS
directions = prior.directions


def programs():
    return {
        **prior.programs(),
        **sweep.CONTROLS,
        **{v: trial.profile(v)["executable"] for v in trial.VARIANTS},
    }


def packet_cases(data):
    ahead, back, area, returning = directions(data)
    return [ahead, back, data["sizes"][1], area, returning]


def detail_cases(data):
    return [*directions(data), *data["diagonal"], *data["sizes"]]


def check_control_shaders(obj, base):
    """Check tally and ablation modules. join_trial checks the main pipeline."""
    for v in trial.VARIANTS:
        profile = trial.profile(v)
        trial.sources(profile, v)
        require(
            set(profile["shaders"]) == {"quad", "phase", "tally", "any", "show_any"}
        )
        for value in (
            *profile["source"].values(),
            *profile["shaders"].values(),
            profile["executable"],
        ):
            digest(value)
        for key in ("phase", "tally"):
            require(trial.profile()["shaders"][key] == profile["shaders"][key])
    require(set(obj["tally"]) == {"lark", "kestrel"})
    require(set(obj["controls"]) == set(trial.VARIANTS[1:]))
    for key in ("lark", "kestrel", *trial.VARIANTS[1:]):
        if key in obj["tally"]:
            rows = {"tally": obj["tally"][key]}
        else:
            rows = obj["controls"][key]
            require(set(rows) == {"any", "show_any"})
        for name, row in rows.items():
            require(set(row) == {"vert", "frag", *COUNTERS})
            digest(row["frag"])
            if name == "tally":
                require(row["vert"] == base["compiler"]["phase"]["vert"])
            else:
                require(row["vert"] == trial.profile(key)["shaders"]["quad"])
            if key != "lark":
                require(row["frag"] == trial.profile(key)["shaders"][name])
            for j, n in enumerate(COUNTERS):
                require(type(row[n]) is int and row[n] >= int(j < 3))
    src = trial.core.v.r.SOURCE / "jsr_acc_tally_frag.h"
    binary = b"".join(
        int(w, 16).to_bytes(4, "little")
        for w in re.findall(r"0x([0-9a-fA-F]{8})u", src.read_text())
    )
    require(
        binary and hashlib.sha256(binary).hexdigest() == obj["tally"]["lark"]["frag"]
    )


def check_detail(obj, data):
    """Eight extra Full controls and two independent ablations of the same build."""
    for n, (row, control) in enumerate(
        zip(detail_cases(data), obj["detail"], strict=True)
    ):
        extra = (*ABLATIONS, "full") if n >= 4 else ABLATIONS
        audit.glide.check_votes(control, extra)
        joined = audit.arc_results.join(row, control)
        audit.crest.wide_metrics(joined, row["results"][BOTH[1]]["metrics"][5])
        metrics = {}
        for name, v in joined["results"].items():
            if name in ABLATIONS:
                require(set(v) == {"metrics", "phase", "picture"})
                require(v["phase"] == row["results"][BOTH[0]]["phase"])
            require(metrics.setdefault(v["picture"], v["metrics"]) == v["metrics"])
        row["results"] = joined["results"]
    for row, case in zip(packet_cases(data), obj["packets"], strict=True):
        require(set(case) == set(WORKERS))
        for arm, r in case.items():
            replies.verify(r, row["results"][arm])


def check_grain(rows, base, data):
    for r, old, new in zip(directions(data), base["grain"], rows, strict=True):
        require(set(new) == {"count", "truth", "tiles", "rms", "grid"})
        require(new["truth"] == old["truth"] == r["truth"])
        for k in ("tiles", "count"):
            require(type(new[k]) is int and new[k] == old[k])
        for k in ("grid", "rms"):
            require(set(new[k]) == {*old[k], *BOTH})
            seen = {}
            for name, val in new[k].items():
                if name in old[k]:
                    require(val == old[k][name])
                pic = r["results"][name]["picture"]
                require(seen.setdefault(pic, val) == val)
                if k == "grid":
                    require(isinstance(val, list) and len(val) == 2)
                else:
                    val = [val]
                require(
                    all(type(x) is float and math.isfinite(x) and x >= 0 for x in val)
                )


def check_legacy(data):
    prior.compare.shared_starts(data, WORKERS)
    for g in prior.prior.fresh.BANKS:
        prior.surf_results.shared_starts(data[g], prior.prior.fresh.PER_SET, WORKERS)
    for i in range(0, prior.fresh.COUNT, 2):
        rows = [r for g in prior.fresh.BANKS for r in data[g][i : i + 2]]
        prior.surf_results.shared_starts(rows, 4, WORKERS)
    pairs.collect(data, WORKERS)


def check_fresh(obj, data):
    previous = {r["inputs"]["input"] for rows in data.values() for r in rows}
    for g in fresh.BANKS:
        rows = obj[g]
        require(len(rows) == fresh.COUNTS[g])
        for i, row in enumerate(rows):
            event, (info, clock, t, _) = fresh.schedule(g, i)
            require(set(row) == {"event", "info", "offset", "inputs", "results"})
            require((row["event"], row["info"], row["offset"]) == (event, info, clock))
            token = row["inputs"]["input"]
            require(token not in previous)
            previous.add(token)
            audit.crest.check_recovery(row, WORKERS, t)
            audit.prism_results.check_scores(row["results"])
        data[g] = rows
    ids = set()
    for i in range(fresh.SCENES):
        rows = [r for g in fresh.BANKS[:2] for r in data[g][2 * i : 2 * i + 2]]
        rows.append(data[fresh.BANKS[2]][i])
        prior.surf_results.shared_starts(rows, 5, WORKERS)
        patch = set(rows[-1]["info"]["ids"])
        require(len(patch) == 12 and not ids & patch)
        ids.update(patch)
    require(ids.isdisjoint(fresh.skip.tile_order().ravel()))
    pairs.collect(data, WORKERS, fresh=True)


def check_grid(obj, data):
    shared = {}
    for row in (*directions(data), *data["sizes"]):
        height = row.get("size", [1280, 720])[1]
        key = (height, row["step"][0], row["case"][1])
        require(key not in shared)
        shared[key] = row
    require(len(shared) == 8)
    sweep.verify(obj["sweep"], RANGE, shared=shared)
    sweep.verify_fields(obj["fields"], EIGHTHS, obj["sweep"])
    sweep.verify_spatial(obj["singles"], obj["sweep"])
    # Four of the sharp 720p repeats also have independent Full
    # controls, two on the primary sheet and two on another sheet.
    # The averaged repeats on the primary sheet share inputs too.
    repeated = {
        (row["sheet"], *sweep.plan(row["index"])[1], sweep.plan(row["index"])[2]): row
        for row in obj["fields"]
        if sweep.plan(row["index"])[0][1] == 720
    }
    for row in (*directions(data), *data["diagonal"][:2]):
        sheet, averaged = row["case"]
        other = repeated[(sheet, *row["step"], averaged)]
        require(row["inputs"] == other["inputs"] and row["truth"] == other["truth"])
        require(all(row["results"][key] == other["results"][key] for key in EIGHTHS))


def check_large(obj):
    n = len(motion.VELOCITIES) * 4
    require(len(obj["eighths"]) == len(obj["arrivals"]) == n)
    for first in range(0, n, 4):
        motion.verify(obj["eighths"][first : first + 4], EIGHTHS)
    same = []
    for i, rows in enumerate(obj["arrivals"]):
        walk = obj["eighths"][i]
        if arrivals.verify(rows, i, MOTION):
            same.append(i)
        for event, row in rows.items():
            _, _, t, *_ = arrivals.schedule(i, event)
            require(row["inputs"]["labels"] == walk["inputs"]["labels"])
            for name in MOTION:
                a = row["results"][name]
                require(a["phase"][: t - 7] == walk["results"][name]["phase"][: t - 7])
                partner = name.split("_")[0] + "_worker"
                require(a["phase"] == row["results"][partner]["phase"])
    # Two development pairs contain the same input through the
    # disputed arrival. No causal classifier can win both arms.
    require({1, 3}.issubset(same))
    require(len(obj["early"]) == len(arrivals.COLD))
    for i, rows in enumerate(obj["early"]):
        arrivals.verify(rows, i, MOTION, cold=True)
        for row in rows.values():
            for gpu, integer in (prior.BOTH, BOTH):
                require(
                    row["results"][gpu]["phase"] == row["results"][integer]["phase"]
                )
    return same


def cost(raw, data, base=None):
    if base is None:
        base = read(prior.RECORD)
    return kestrel_cost.check(
        raw["work"], data, base["work"], raw["arrivals"], raw["early"]
    )


def verify(obj):
    require(
        set(obj)
        == {
            "programs",
            "compiler",
            "tally",
            "controls",
            "grain",
            "work",
            "detail",
            "packets",
            "arrivals",
            "eighths",
            "early",
            "sweep",
            "fields",
            "singles",
            "known",
            *prior.PANELS,
            *prior.SUPPLEMENT,
            *prior.fresh.BANKS,
            *fresh.BANKS,
        }
    )
    require(obj["programs"] == programs())
    base = read(prior.RECORD)
    check_control_shaders(obj, base)
    refs = prior.verify(base)
    data = prior.compare.join_trial(
        obj, trial.profile(), base, refs, BOTH, prior.BOTH, prior.BANKS
    )
    check_detail(obj, data)
    check_grain(obj["grain"], base, data)
    check_legacy(data)
    check_fresh(obj, data)
    check_large(obj)
    check_grid(obj, data)
    known.verify(obj["known"], obj)
    cost(obj, data, base)
    return data


def supplementary(primary, load=read):
    """Verify the same renderer through camera replays and two resize harnesses.

    The camera reuses the fixed-size executables. The two resize tests
    have their own host drivers, including a packet injection hook in
    the latter. Neither changes the trial's compiled shader set.
    """
    import kestrel_camera as camera
    import kestrel_resize as resize
    import kestrel_stream as stream

    games = camera.verify(load(camera.RECORD))
    for name, binary in games["programs"].items():
        require(primary["programs"][name] == binary)
    controls = resize.verify(load(resize.RECORD))
    replies = stream.verify(load(stream.RECORD), controls)
    require(replies["worker"] == primary["programs"]["worker"])
    executables = set(primary["programs"].values())
    for obj in (controls, replies):
        require(executables.isdisjoint(obj["programs"].values()))
        executables.update(obj["programs"].values())
    return games, controls, replies


def report_pairs(data, *, recent=False):
    tested = pairs.collect(data, WORKERS, fresh=recent)
    for length in (2, 3):
        population = [p for p in tested if p.gap == length]
        for label, group in (
            ("all", population),
            ("Lark prefix clean", [p for p in population if pairs.clean(p)]),
        ):
            for arm in WORKERS:
                print(length, label, arm, pairs.counts(group, arm))


def arrival_score(rows, arm):
    """Compare the first two arrivals and give each clip equal weight in RMS."""
    require(len(rows) > 0)
    first = second = pre = post = clean = end = 0
    first_mse = clip_mse = 0.0
    for row in rows:
        obs = row["results"][arm]
        ms, wrong = obs["ms"], obs["wrong"]
        # At a late disruption there may only be two pictures to score.
        # Never truncate the longer clips or pad the shorter ones.
        require(2 <= len(ms) <= 25)
        start = 32 - len(ms)
        first += start not in wrong
        second += start + 1 not in wrong
        pre += sum(i < start for i in wrong)
        post += sum(i >= start for i in wrong)
        clean += not any(i >= start for i in wrong)
        end += 31 in wrong
        first_mse += ms[0]
        clip_mse += math.fsum(ms) / len(ms)
    return (
        first,
        second,
        pre,
        post,
        clean,
        math.sqrt(first_mse / len(rows)),
        math.sqrt(clip_mse / len(rows)),
        end,
    )


def pooled(rows, arm):
    """Pool squared errors and covariances before taking roots and ratios."""
    terms = [r["results"][arm]["metrics"] for r in rows]
    samples = [
        [v for values in col for v in values] for col in zip(*terms, strict=True)
    ]
    return sweep.metrics({"results": {arm: {"metrics": samples}}}, arm)


def report(raw, data):
    print("motion RMS, adjacent, cycle, fine and aligned contrast")
    for row in detail_cases(data):
        print(row.get("size", [1280, 720]), row["case"], row["step"])
        for arm in ["full", "balanced_gpu", "balanced_worker", *MOTION, *ABLATIONS]:
            print(
                arm,
                audit.glide.pool([row], arm, "wide"),
                audit.crest.contrast([row], arm),
            )
    for label, groups in [("prior", LEGACY), ("other patches", fresh.BANKS)]:
        rows = [r for g in groups for r in data[g]]
        print(
            label,
            len(rows),
            "saved, new, earlier, final, changed",
            *pairs.changes(rows, *WORKERS),
        )
        for arm in WORKERS:
            print(
                arm,
                "prior errors, post errors, clean, first, rms, end",
                *audit.recovery(rows, arm),
            )
        report_pairs(data, recent=groups == fresh.BANKS)
    for label, indices in (
        ("development", motion.DEVELOPMENT),
        ("challenge", motion.CHALLENGE),
    ):
        for covered in (False, True):
            rows = [raw["eighths"][i] for i in indices if motion.plan(i)[2] == covered]
            for arm in EIGHTHS:
                print(
                    label,
                    "averaged" if covered else "sharp",
                    len(rows),
                    arm,
                    audit.glide.pool(rows, arm, "wide"),
                    audit.crest.contrast(rows, arm),
                )
        for e in arrivals.EVENTS:
            rows = [raw["arrivals"][i][e] for i in indices]
            for arm in WORKERS:
                print(
                    label,
                    e,
                    len(rows),
                    arm,
                    "correct at t, t+1, prior errors, post errors, clean, first, rms, end",
                    *arrival_score(rows, arm),
                )
    for label, indices in (
        ("moving start", range(8)),
        ("other starts", range(8, len(arrivals.COLD))),
    ):
        for event in arrivals.EARLY:
            rows = [raw["early"][i][event] for i in indices]
            for arm in WORKERS:
                print(label, event, len(rows), arm, *arrival_score(rows, arm))
    for source, name, cut in (
        (raw["arrivals"], "pan", len(motion.DEVELOPMENT)),
        (raw["early"], "moving start", 8),
    ):
        for cohort, panels in (
            ("development", source[:cut]),
            ("challenge", source[cut:]),
        ):
            for event in panels[0]:
                for arm in WORKERS:
                    print(
                        name,
                        cohort,
                        event,
                        arm,
                        "first distinction",
                        arrivals.recognition(panels, event, arm),
                    )
    for i, row in enumerate(raw["sweep"]):
        size, step, area = sweep.plan(i)
        for arm in RANGE:
            print(
                "sweep",
                size,
                step,
                "averaged" if area else "sharp",
                arm,
                *sweep.metrics(row, arm),
            )
    for row in raw["singles"]:
        size, step, area = sweep.plan(row["index"])
        for arm in sweep.SPATIAL:
            print(
                "single",
                size,
                step,
                "averaged" if area else "sharp",
                arm,
                *sweep.metrics(row, arm),
            )
    for index in sweep.REPEAT:
        rows = [r for r in raw["fields"] if r["index"] == index]
        size, step, area = sweep.plan(index)
        for arm in EIGHTHS:
            print(
                "fields",
                size,
                step,
                "averaged" if area else "sharp",
                arm,
                *pooled(rows, arm),
            )
    print("identical triple and double-speed prefixes through onset", check_large(raw))
    print("per clock invocation then shared tally per frame")
    print(
        "frames, change reads, matches of 192 reads, shared flow reads, shared sites of 8 reads, startup tile reads, source registrations of 8 reads, differential sites of 12 reads, still-cycle reads"
    )
    print(cost(raw, data))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--quiet", action="store_true")
    cli.add_argument("--check-training", type=Path, metavar="BANK")
    args = cli.parse_args()
    raw = read(RECORD)
    data = verify(raw)
    supplementary(raw)
    if args.check_training:
        prior.compare.check_training(data, fresh.skip.load(args.check_training))
    if not args.quiet:
        report(raw, data)
