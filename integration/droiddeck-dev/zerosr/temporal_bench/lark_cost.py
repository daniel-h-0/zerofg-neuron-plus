"""Count source-level sample work per phase invocation on a fixed replay subset."""

import argparse
import json
from pathlib import Path
from unittest.mock import patch

import finch_fit
import lark_control as fresh
import recurrent_lark as lark
import wren_control as control

skip = control.skip
# Both skip lengths and clocks for each step, including the disputed pair.
CASES = [
    (g, i + j)
    for g in control.BANKS
    for i in (0, 18, 36, 54, 8, 42, 28, 62)
    for j in (0, 1)
] + [(g, i) for i in range(fresh.COUNT) for g in fresh.BANKS]


def stage(output, tools, method):
    """Add a twelfth diagnostic texel, never consumed by reconstruction."""
    {"wren": lark.wren, "lark": lark}[method].stage(output, tools)
    base = lark.flint.base
    c = output / "compositor"
    finch_fit.patch(c / base.PASS, [("phase[b], 11, 1", "phase[b], 12, 1")])
    finch_fit.patch(
        c / base.m.PHASE,
        [
            (
                "float matchCost(vec2 shift) {",
                "float matches = 0., points = 0.;\nfloat matchCost(vec2 shift) {\n    matches++;",
            ),
            (
                "changed += float(samplePair.x != samplePair.y);",
                "points++; changed += float(samplePair.x != samplePair.y);",
            ),
            (
                "    o = at.x == 10 ?",
                "    if (at.x == 11) { o = vec4(points,matches,0.,0.); return; }\n    o = at.x == 10 ?",
            ),
        ],
    )
    base.m.phase(c, tools, False)
    finch_fit.patch(
        output / "temporal_bench/chain_replay.c",
        [
            ("host_buffer(evidence ? 40 : 16,", "host_buffer(96,"),
            (".imageExtent = {2, 1, 1}", ".imageExtent = {12, 1, 1}"),
            (
                'if (voted) printf(" %d %.0f %.2f"',
                '''if (voted) fprintf(stderr,"work %d %.0f %.0f\\n",f,half(vote[44]),half(vote[45]));
        if (voted) printf(" %d %.0f %.2f"''',
            ),
        ],
    )


def replay(imgs, worker, wren, trial):
    run = skip.pan.qualify.run
    programs = {wren: "wren_worker", trial: "lark_worker"}
    if len(programs) != 2:
        raise ValueError("need distinct trace programs")
    traces = {}

    def observe(cmd, *args, **kwargs):
        result = run(cmd, *args, **kwargs)
        if Path(cmd[0]) in programs:
            traces[programs[Path(cmd[0])]] = [
                list(map(int, line.split()[1:]))
                for line in result.stderr.splitlines()
                if line.startswith("work ")
            ]
        return result

    rows = []
    arms = {k: (f, "worker") for f, k in programs.items()}
    for g, i in CASES:
        traces.clear()
        bank = fresh if g in fresh.BANKS else control
        with patch.object(skip.pan.qualify, "run", observe):
            row = skip.replay_schedule(imgs, worker, arms, *bank.schedule(g, i))
        rows.append([g, i, row, dict(traces)])
    return rows


def check(rows, data):
    totals = {"wren_worker": [0, 0, 0], "lark_worker": [0, 0, 0]}
    for (g, i, row, counts), case in zip(rows, CASES, strict=True):
        ref = data[g][i]
        if (
            (g, i) != case
            or set(counts) != set(totals)
            or row != {**ref, "results": {k: ref["results"][k] for k in totals}}
        ):
            raise ValueError("probe disagrees with uninstrumented replay")
        for arm, t in totals.items():
            frames = counts[arm]
            if [v[0] for v in frames] != list(range(7, 32)):
                raise ValueError("missing phase measurements")
            for _, points, matches in frames:
                if type(points) is not int or points not in (
                    (0, 40) if arm == "wren_worker" else (0, 20, 24, 28, 32, 36, 40)
                ):
                    raise ValueError("invalid sample count")
                if type(matches) is not int or not 0 <= matches <= 12:
                    raise ValueError("invalid match count")
                t[0] += 1
                t[1] += points
                t[2] += matches
    return totals


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    commands = p.add_subparsers(dest="action", required=True)
    a = commands.add_parser("stage")
    a.add_argument("method", choices=("wren", "lark"))
    a.add_argument("output", type=Path)
    a.add_argument("--tools", type=Path, required=True)
    a = commands.add_parser("replay")
    for key in ("bank", "worker", "wren", "trial"):
        a.add_argument(key, type=Path)
    args = p.parse_args()
    if args.action == "stage":
        stage(args.output, args.tools, args.method)
    else:
        import lark_results as results

        raw = results.read(results.RECORD)
        data = results.verify(raw)
        results.require(skip.pan.digest(args.worker) == results.programs()["worker"])
        rows = replay(
            skip.load(args.bank),
            args.worker.resolve(),
            args.wren.resolve(),
            args.trial.resolve(),
        )
        results.require(rows == raw["work"])
        print(json.dumps(check(rows, data), sort_keys=True))
