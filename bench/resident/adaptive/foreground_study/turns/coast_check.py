"""Offline witness for a clocked, default-cache-only replay."""
from pathlib import Path
import argparse
import sys

joint = Path(__file__).resolve().parents[1] / "joint"
sys.path.insert(0, str(joint))
import app_witness as app
import serial_cost


def check(cases, logs, repetitions):
    details = {}
    if len(logs) != 4 or set(cases) != {"720", "1080"} or not 1 <= repetitions <= 50:
        raise ValueError("Invalid default-only run shape")
    identities = set()
    for path in logs:
        group = set()
        for line in path.read_text(errors="replace").splitlines():
            fields = line.split()
            if not fields:
                continue
            if fields[0].startswith("pair_") or fields[0] in {"early", "leading", "stages"}:
                raise ValueError("Unexpected second cache or progressive witness")
            if fields[0] not in {"detail", "time", "decision", "complete", "frame"}:
                continue
            arm, height = fields[1:3]
            if arm not in app.ARMS or height not in cases:
                raise ValueError("Unknown source")
            group.add((arm, height))
            if fields[0] != "detail":
                continue
            _, _, _, key, lease, rep, elapsed, *stages = fields
            identity = arm, height, key, int(rep)
            ticks = list(map(int, stages))
            if lease != "0" or identity in details or len(ticks) != 6 or min(ticks) < 0:
                raise ValueError("Invalid default-cache detail")
            details[identity] = int(elapsed), ticks
        if len(group) != 1 or identities & group:
            raise ValueError("Mixed or duplicated log")
        identities.update(group)
    samples, last = app.inspect(cases, logs, emit=lambda *args: None)
    rows = []
    for idx, (rt, owner, _) in samples.items():
        arm, height, key, rep = idx
        record = cases[height][key]
        measured = details.pop(idx, None)
        if not measured or measured[0] < rt or sum(measured[1]) != last[idx]:
            raise ValueError("Duration or stage mismatch")
        ns, ticks = measured
        rows.append(dict(arm=arm, height=int(height), cache="default", pair=key,
                         start=record["start"], fps=record["fps"], gap=record["gap"],
                         continued=record["continued"], repetition=rep,
                         call_ms=ns/1e6, trip_ms=rt/1e6, owner_ms=owner/1e6,
                         **{k+"_ticks": v for k, v in zip(app.STAGES, ticks, strict=True)}))
    if details or len(rows) != 2 * sum(map(len, cases.values())) * repetitions:
        raise ValueError("Missing calls or extra durations")
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["check"])
    parser.add_argument("expected", type=Path)
    parser.add_argument("logs", type=Path, nargs="+")
    parser.add_argument("--samples", type=int, required=True)
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--pairs", type=Path)
    parser.add_argument("--queue", type=Path, help="write serialized cost per default-cache call")
    parser.add_argument("--reserve-ms", type=float, default=0)
    parser.add_argument("--expected-sha256", required=True)
    opts = parser.parse_args()
    metadata = app.read_expected(opts.expected, opts.expected_sha256)
    for records in metadata.values():
        for row in records.values():
            app.available(1000/row["fps"], opts.reserve_ms)
    result = check(metadata, opts.logs, opts.samples)
    if opts.csv:
        app.write_table(opts.csv, result)
    if opts.pairs:
        app.write_table(opts.pairs, app.paired(metadata, result, opts.reserve_ms))
    if opts.queue:
        app.write_table(opts.queue, list(serial_cost.replay(metadata, result, opts.reserve_ms)))
    app.report(result, opts.reserve_ms)
