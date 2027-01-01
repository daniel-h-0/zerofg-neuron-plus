"""Repeat one Kestrel panel and require the published pixels, votes and scores.

Pass only the named executables needed by a panel. Names and hashes are
in the verified record. Select a single index or a round-robin shard for
the long runs. The legacy and grain panels always run in full.
"""

import argparse
import hashlib
import tempfile
from pathlib import Path

import kestrel_results as audit
import wren_grain

require = audit.require
motion = audit.motion
pan, sub = motion.pan, motion.sub
NAMES = ("lark", "kestrel")
MODES = audit.trial.VARIANTS[1:]
PANELS = {
    "legacy": ("kestrel",),
    "patches": NAMES,
    "detail": (*MODES, "full"),
    "grain": NAMES,
    "packets": NAMES,
    "eighths": (*NAMES, "balanced", "full"),
    "arrivals": NAMES,
    "early": NAMES,
    "singles": (*NAMES, "balanced", "full", *audit.sweep.CONTROLS),
    "sweep": (*NAMES, "balanced"),
    "fields": (*NAMES, "balanced", "full"),
}


def arms(paths):
    roster = {}
    for key, exe in paths.items():
        if key in audit.sweep.CONTROLS:
            roster[key] = (exe, "matched")
        elif key == "full":
            roster[key] = (exe, key)
        else:
            for route in ("gpu", "worker"):
                roster[key + "_" + route] = (exe, route)
    return roster


def reference(bank, row):
    """Hash logical C-order samples, including strided subpixel targets."""
    sheet_idx = row["case"][0]
    sheet = pan.source(bank, sheet_idx)
    require(hashlib.sha256(sheet.tobytes()).hexdigest() == row["source"])
    trajectory = sub.positions(row["step"])
    xy = trajectory[pan.STATIC :]
    truth = sub.reference(sheet, xy)
    require(hashlib.sha256(truth.tobytes()).hexdigest() == row["truth"])
    return sheet, trajectory, xy, truth


def detail(bank, worker, idx, row, paths):
    sheet_idx, area = row["case"]
    sheet, trajectory, xy, truth = reference(bank, row)
    size = row.get("size", [1280, 720])
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        inputs = pan.paint(
            sheet,
            sheet_idx,
            3,
            area,
            True,
            root,
            worker,
            trajectory=trajectory,
            input_size=size,
            area=area,
        )
        require(inputs == row["inputs"])
        for name, (exe, route) in arms(paths).items():
            if name == "full" and idx < 4:
                # Already present before this experiment.
                continue
            out = root / "output"
            out.unlink(missing_ok=True)
            expected = row["results"][name]
            phase = pan.run(exe, root, 3, True, route, input_size=size)
            require(
                expected
                == {
                    "phase": phase,
                    "picture": pan.digest(out),
                    "metrics": sub.score(out, truth, xy),
                }
            )


def patches():
    # Earlier controls through Finch are covered by replay_trial.
    for module in (audit.prior.prior.fresh, audit.prior.fresh, audit.fresh):
        for name in module.BANKS:
            n = module.COUNTS[name] if module is audit.fresh else module.COUNT
            for index in range(n):
                yield module, name, index


def selection(panel, n, only=None, shard=None):
    if only is not None and shard is not None:
        raise ValueError("select an index or a shard")
    if panel in ("legacy", "grain") and (only is not None or shard is not None):
        raise ValueError("panel does not accept partial runs")
    if only is not None:
        if type(only) is not int or only not in range(n):
            raise ValueError("index outside panel")
        return range(only, only + 1)
    if shard is not None:
        first, count = shard
        if not 0 <= first < count <= n:
            raise ValueError("invalid replay shard")
        return range(first, n, count)
    return range(n)


def replay(
    panel, bank, worker, paths, raw, data, *, only=None, shard=None, allow_rebuilt=False
):
    require(set(paths) == set(PANELS[panel]))
    for name, path in {"worker": worker, **paths}.items():
        current = pan.digest(path)
        expected = raw["programs"][name]
        if current != expected:
            if not allow_rebuilt:
                raise ValueError(
                    f"different {name} executable, expected {expected}, received {current}"
                )
            print("Rebuilt", name, current, "published", expected, flush=True)
    if panel in ("legacy", "grain"):
        selection(panel, 1, only, shard)
        if panel == "grain":
            wren_grain.replay_rows(
                bank, worker, paths, audit.directions(data), raw["grain"]
            )
        else:
            audit.prior.compare.replay_trial(
                bank, worker, paths["kestrel"], data, paths, audit.BOTH
            )
        return
    if panel == "patches":
        skip = audit.fresh.skip
        cases = list(patches())
        indices = selection(panel, len(cases), only, shard)
        images = skip.load(bank)
        programs = {k + "_worker": (v, "worker") for k, v in paths.items()}
        for i in indices:
            module, g, j = cases[i]
            actual = skip.replay_schedule(
                images, worker, programs, *module.schedule(g, j)
            )
            row = data[g][j]
            require(
                actual == {**row, "results": {a: row["results"][a] for a in programs}}
            )
            print(g, j, flush=True)
        return
    indices = selection(panel, len(raw[panel]), only, shard)
    images = pan.load_validation(bank)
    for i in indices:
        if panel == "detail":
            detail(images, worker, i, audit.detail_cases(data)[i], paths)
        elif panel == "packets":
            programs = {k + "_worker": v for k, v in paths.items()}
            actual = audit.replies.run(
                images, worker, audit.packet_cases(data)[i], programs
            )
            require(actual == raw[panel][i])
        elif panel == "eighths":
            require(motion.replay(images, worker, arms(paths), i) == raw[panel][i])
        elif panel == "fields":
            require(audit.sweep.repeat(images, worker, arms(paths), i) == raw[panel][i])
        elif panel == "singles":
            idx = audit.sweep.REPEAT[i]
            require(audit.sweep.spatial(images, worker, paths, idx) == raw[panel][i])
        elif panel == "sweep":
            require(audit.sweep.run(images, worker, arms(paths), i) == raw[panel][i])
        elif panel in ("arrivals", "early"):
            cold = panel == "early"
            for event in audit.arrivals.EARLY if cold else audit.arrivals.EVENTS:
                actual = audit.arrivals.replay(
                    images, worker, arms(paths), i, event, cold=cold
                )
                require(actual == raw[panel][i][event])
        else:
            raise ValueError("unknown replay")
        print(panel, i, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("panel", choices=PANELS)
    parser.add_argument(
        "--allow-rebuilt",
        action="store_true",
        help="report changed executable hashes and still require exact replay output",
    )
    parser.add_argument("bank", type=Path)
    parser.add_argument("worker", type=Path)
    for key in sorted(set().union(*PANELS.values())):
        parser.add_argument("--" + key, type=Path, dest=key)
    pick = parser.add_mutually_exclusive_group()
    pick.add_argument("--only", type=int, help="zero-based case number")
    pick.add_argument(
        "--shard",
        type=int,
        nargs=2,
        metavar=("INDEX", "COUNT"),
        help="zero-based shard, then shard count",
    )
    args = parser.parse_args()
    want = PANELS[args.panel]
    if any(getattr(args, k) is None for k in want):
        parser.error("required programs " + ", ".join("--" + k for k in want))
    if any(
        getattr(args, k) is not None and k not in want
        for k in set().union(*PANELS.values())
    ):
        parser.error("unexpected program for " + args.panel)
    paths = {k: getattr(args, k).resolve() for k in want}
    raw = audit.read(audit.RECORD)
    replay(
        args.panel,
        args.bank,
        args.worker.resolve(),
        paths,
        raw,
        audit.verify(raw),
        only=args.only,
        shard=args.shard,
        allow_rebuilt=args.allow_rebuilt,
    )
    print(
        "Verified",
        args.panel,
        "outputs" if args.allow_rebuilt else "executables and outputs",
    )


if __name__ == "__main__":
    main()
