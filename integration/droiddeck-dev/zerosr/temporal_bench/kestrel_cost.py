"""Count sampling work in the phase strip and shared camera observations.

A phase counter represents one invocation of the ordinary clock solve.
Tally reads are shared by the whole strip. These are source-level texture
calls, with no assumptions about compiler scheduling, caches or timing.
"""

import argparse
import json
from pathlib import Path
from unittest.mock import patch

import finch_fit
import kestrel_arrivals as arrivals
import lark_cost
import recurrent_kestrel as trial
from recurrent_checks import require

skip = lark_cost.skip
CASES = lark_cost.CASES
FULL = [(i, e) for i in (0, 1, 12, 13) for e in ("triple", "triple-speed")]
EARLY = [
    (i, e) for i in (0, 2, 3, 6) for e in ("ordinary", "one", "triple", "double-speed")
]
ARM = "kestrel_worker"
BASE = "lark_worker"


def stage(output, tools):
    """Route counters through unused channels into two more phase texels."""
    trial.stage(output, tools)
    c = output / "compositor"
    core = trial.core
    finch_fit.patch(c / core.v.PASS, [("phase[b], 13, 1", "phase[b], 15, 1")])
    finch_fit.patch(
        c / trial.layout.TALLY,
        [
            ("vec4 observation;", "vec4 observation;\nvec2 reads = vec2(0.);"),
            ("\n            vec2 uv=.07", "\n            reads.x++; vec2 uv=.07"),
            ("                support+=", "                reads.x++; support+="),
            (
                "vec3 camera=registration(seed,taps);",
                "reads.y = float(taps); vec3 camera=registration(seed,taps);",
            ),
            ("ago.x = float(cmd);", "ago.x = float(cmd); ago.yz = reads;"),
            (
                "                        ivec2 address=ivec2(uv*pc.size.xy);",
                "                        ago.w+=2.; ivec2 address=ivec2(uv*pc.size.xy);",
            ),
            # all.xy holds the tile mean. Count tile probes in all.z
            # and eight-read registrations in all.w. Each twelve-read
            # centered comparison contributes eight so divmod by 1024
            # separates the two exactly, even in the half-float tally.
            ("        vec2 site=(vec2((5*i)", "        all.z++; vec2 site=(vec2((5*i)"),
            ("        vec4 nearY=drifts", "        all.w++; vec4 nearY=drifts"),
            ("        vec4 y=drifts", "        all.w+=8.; vec4 y=drifts"),
        ],
    )
    trial.layout.compile_tally(c, tools)
    finch_fit.patch(
        c / core.PHASE,
        [
            (
                "float matchCost(vec2 shift) {",
                "float matches=0., points=0.;\nfloat matchCost(vec2 shift) {\n    matches++;",
            ),
            (
                "changed += float(samplePair.x != samplePair.y);",
                "points++; changed += float(samplePair.x != samplePair.y);",
            ),
            (
                "    o = at.x == 10 ?",
                """    if (at.x == 13) {
        vec2 reads = pc.st.x < .5 ? vec2(0.) :
            texelFetch(u_ago,ivec2(0,9),0).yz + texelFetch(u_ago,ivec2(1,9),0).yz;
        o = vec4(points,matches,reads);
        return;
    }
    if (at.x == 14) {
        o = vec4(0.);
        if (pc.st.x>.5) {
            o.w=texelFetch(u_ago,ivec2(0,9),0).w;
            o.y=texelFetch(u_all,ivec2(0,9),0).w;
            for(int i=2;i<=6;i++) {
                if (i==3) continue;
                vec2 scan=texelFetch(u_all,ivec2(i,9),0).zw;
                float center=floor(scan.y/1024.);
                o.xyz+=vec3(scan.x,scan.y-1024.*center,128.*center);
            }
        }
        return;
    }
    o = at.x == 10 ?""",
            ),
        ],
    )
    core.v.m.phase(c, tools, False)
    finch_fit.patch(
        output / "temporal_bench/chain_replay.c",
        [
            ("host_buffer(evidence ? 40 : 16,", "host_buffer(120,"),
            (".imageExtent = {2, 1, 1}", ".imageExtent = {15, 1, 1}"),
            (
                'if (voted) printf(" %d %.0f %.2f"',
                '''if (voted) fprintf(stderr,"work %d %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f\\n",f,
                half(vote[52]),half(vote[53]),half(vote[54]),half(vote[55]),
                half(vote[56]),half(vote[57]),half(vote[58]),half(vote[59]));
        if (voted) printf(" %d %.0f %.2f"''',
            ),
        ],
    )


def observe(arms, replay):
    programs = {path: name for name, (path, _) in arms.items()}
    run = skip.pan.qualify.run
    traces = {}

    def record(cmd, *args, **kw):
        out = run(cmd, *args, **kw)
        if Path(cmd[0]) in programs:
            key = programs[Path(cmd[0])]
            require(key not in traces)
            traces[key] = [
                list(map(int, line.split()[1:]))
                for line in out.stderr.splitlines()
                if line.startswith("work ")
            ]
        return out

    with patch.object(skip.pan.qualify, "run", record):
        results = replay(arms)
    require(traces.keys() == arms.keys())
    return [results, traces]


def small(imgs, worker, probe, g, i):
    bank = lark_cost.fresh if g in lark_cost.fresh.BANKS else lark_cost.control
    return observe(
        {ARM: (probe, "worker")},
        lambda arms: skip.replay_schedule(imgs, worker, arms, *bank.schedule(g, i)),
    )


def large(imgs, worker, ref, probe, i, event, *, cold=False):
    return observe(
        {BASE: (ref, "worker"), ARM: (probe, "worker")},
        lambda arms: arrivals.replay(imgs, worker, arms, i, event, cold=cold),
    )


def measure(bank, worker, ref, probe):
    imgs = skip.load(bank)
    short = [small(imgs, worker, probe, g, i) for g, i in CASES]
    full = skip.pan.load_validation(bank)
    long = [large(full, worker, ref, probe, i, e) for i, e in FULL]
    startup = [large(full, worker, ref, probe, i, e, cold=True) for i, e in EARLY]
    return {"patch": short, "full": long, "early": startup}


def counts(frames, arm, *, broad):
    require(arm in (BASE, ARM))
    require(len(frames) == 25)
    sums = [0] * 9
    for t, entry in enumerate(frames, 7):
        require(len(entry) == (3 if arm == BASE else 9))
        require(all(type(v) is int for v in entry))
        require(entry[0] == t)
        if arm == BASE:
            _, points, matches = entry
            flow = sites = window = fits = centered = still = 0
            require(not points % 4)
        else:
            _, points, matches, flow, sites, window, fits, centered, still = entry
            require(still == 0 or (broad and still in range(8, 33, 2)))
            # Four lanes independently screen 24 tiles. The first fit
            # uses the older pair, one to three others use the current
            # exposure. A centered comparison is optional in lane two.
            require(window == 0 or (broad and window == 96))
            # The separate onset solve (lane zero) is possible only
            # after a stationary observation. The long registration
            # requires an established moving track in the same slot.
            onset = fits == 56
            if onset:
                require(broad and not (window or centered or still))
            else:
                require(fits in (0, 304, 456, 608))
                require(centered in (0, 128))
                require(not fits or window)
                require(not centered or fits)
            require(not points % 2)
            # Forty patch reads, or sixteen then optionally another
            # 112 on a large frame. The jump test takes eight more.
            # A rejected early scan cannot trigger a camera solve.
            support = flow % 16 == 8 if broad else flow == 48
            sample = flow - (8 if support else 0)
            require(sample in ((0, 16, 128) if broad else (0, 40)))
            require(sample or not support)
            normal = (64 if broad else 128) if sample in (40, 128) else 0
            jump = 128 if support else 0
            require(sites in (0, normal, jump, normal + jump))
            if onset:
                require(sample == 128 and sites == normal and not support)
        require(points == 0 or 20 <= points <= 40)
        require(0 <= matches <= 12)
        sums = [
            a + b
            for a, b in zip(
                sums,
                [1, points, matches, flow, sites, window, fits, centered, still],
                strict=True,
            )
        ]
    return sums


def check(work, data, reference, arrivals_by_index, early):
    """All instrumented runs must match complete uninstrumented records."""
    require(set(work) == {"patch", "full", "early"})
    totals = {}
    for key, cases in (("patch", CASES), ("full", FULL), ("early", EARLY)):
        full = key != "patch"
        total = {arm: [0] * 9 for arm in (BASE, ARM)}
        for n, ((g, i), (result, traces)) in enumerate(
            zip(cases, work[key], strict=True)
        ):
            ref = (
                (early if key == "early" else arrivals_by_index)[g][i]
                if full
                else data[g][i]
            )
            require(set(traces) == ({BASE, ARM} if full else {ARM}))
            require(
                result == {**ref, "results": {k: ref["results"][k] for k in traces}}
            )
            observed = dict(traces)
            if not full:
                rg, ri, _, base = reference[n]
                require((rg, ri) == (g, i))
                observed[BASE] = base[BASE]
            for name, frames in observed.items():
                vals = counts(frames, name, broad=full)
                total[name] = [a + b for a, b in zip(total[name], vals, strict=True)]
        totals[key] = total
    return totals


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    commands = p.add_subparsers(dest="action", required=True)
    a = commands.add_parser("stage")
    a.add_argument("output", type=Path)
    a.add_argument("--tools", type=Path, required=True)
    a = commands.add_parser("replay")
    for key in ("bank", "worker", "lark", "trial"):
        a.add_argument(key, type=Path)
    args = p.parse_args()
    if args.action == "stage":
        stage(args.output, args.tools)
    else:
        import kestrel_results as results

        raw = results.read(results.RECORD)
        data = results.verify(raw)
        require(skip.pan.digest(args.worker) == results.programs()["worker"])
        observed = measure(
            args.bank, args.worker, args.lark.resolve(), args.trial.resolve()
        )
        require(observed == raw["work"])
        print(json.dumps(results.cost(raw, data), sort_keys=True))
