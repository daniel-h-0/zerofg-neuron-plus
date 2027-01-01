"""Reproduce one published Merlin scene on its original Vulkan implementation.

Supply the integer worker and the two complete renderers. The three
diagnostic detail rows require the clock-only and display-only builds too.
"""

import argparse
from pathlib import Path

import merlin_results as results
import wren_grain
from recurrent_checks import require


def replay(bank, worker, paths, panel, index, event=None, *, allow_rebuilt=False):
    short = panel == "short"
    library = results.starts if short else results.pairs
    point = panel == "detail"
    if panel not in results.PANELS or type(index) is not int:
        raise ValueError("unknown panel or index")
    if panel == "grain":
        if index not in results.GRAIN or event is not None:
            raise ValueError("unknown grain row")
    elif point:
        if index not in results.PANS or event is not None:
            raise ValueError("unknown detail row")
    else:
        events = library.PROBES if short else library.EVENTS
        count = library.SCENES if short else library.CASES
        if index not in range(count) or event not in events:
            raise ValueError("unknown interruption or index")
    keys = results.versions(index) if point else results.CANDIDATES
    if set(paths) != set(keys):
        raise ValueError("expected " + ", ".join(keys))
    meta = results.manifest()
    builds = meta["programs"] if short else meta["cached"]
    for name, path in {"worker": worker, **paths}.items():
        expected = meta["programs"]["worker"] if name == "worker" else builds[name]
        actual = results.pairs.pan.digest(path)
        if actual != expected:
            if not allow_rebuilt:
                raise ValueError(
                    f"unexpected {name} executable, expected {expected}, received {actual}"
                )
            print(f"Checking reconstructed {name} program {actual}")
    data = results.read(panel)
    if not short:
        results.rtx.verify_runtime(meta["driver"])
    if panel == "grain":
        row = results.read("detail")[str(index)]
        stats = data[str(index)]
        results.verify_grain(stats, row["results"])
        wren_grain.replay_rows(bank, worker, paths, [row], [stats])
        return {key: row["results"][key]["picture"] for key in results.names(keys)}
    if point:
        row = data[str(index)]
    else:
        row = data[index][event]
    images = results.pairs.pan.load_validation(bank)
    if point:
        results.rtx.draw(row, worker, paths, images)
        return {name: arm["picture"] for name, arm in row["results"].items()}
    if short:
        programs = {k: (paths[k], "worker") for k in keys}
    else:
        programs = {
            k + "_" + route: (paths[k], route) for k in keys for route in results.ROUTES
        }
    drawn = library.replay(images, worker, programs, index, event)
    require(drawn == row)
    return {name: arm["picture"] for name, arm in drawn["results"].items()}


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("bank", type=Path)
    ap.add_argument("worker", type=Path)
    ap.add_argument("panel", choices=results.PANELS)
    ap.add_argument("index", type=int)
    ap.add_argument("event", nargs="?")
    for name in ("kestrel", *results.trial.VARIANTS):
        ap.add_argument("--" + name, type=Path, required=name in results.CANDIDATES)
    ap.add_argument(
        "--allow-rebuilt",
        action="store_true",
        help="allow different executable hashes, still require every recorded byte and metric",
    )
    args = ap.parse_args()
    paths = {
        k: getattr(args, k)
        for k in ("kestrel", *results.trial.VARIANTS)
        if getattr(args, k)
    }
    for key, value in replay(
        args.bank,
        args.worker,
        paths,
        args.panel,
        args.index,
        args.event,
        allow_rebuilt=args.allow_rebuilt,
    ).items():
        print(key, value)
