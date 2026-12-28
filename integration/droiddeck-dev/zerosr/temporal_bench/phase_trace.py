"""Recover the original 2,582 stress replays and compare every phase decision.

A missing entry in 'exceptions' means that every rotation was correct.
A missing entry in 'changes' means that both builds made the same decisions.
Both defaults are verified by reconstructing the full digests in schedule order.
"""

import argparse
import hashlib
import json
from pathlib import Path

from slip import picture_rows

LOCK = 7
FIELDS = (
    "streams",
    "votes",
    "wrong",
    "wrong_first",
    "wrong_after_six",
    "wrong_last_half",
    "wrong_end",
    "any_wrong",
    "prior_votes",
    "prior_wrong",
)


def schedule(inputs, old):
    """Follow the original digest order, including interleaved picture faults."""
    streams = {Path(k).name: v[3] for k, v in inputs["streams"].items()}
    for part in ("original", "extra", "window", "window_shift"):
        names = list(streams) if part in ("original", "extra") else inputs[part]
        for option in old[part]:
            at, advance, drop = 0, 0, 0
            if part == "window_shift":
                at, advance = 18, 1
            elif option.startswith("slip="):
                at, advance = map(int, option[5:].split(":"))
            elif option.startswith("drop="):
                drop = int(option[5:])
            elif option.startswith("lead="):
                advance = int(option[5:])
            for name in names:
                target = "".join(
                    str(-advance % 4) if i >= at else "0"
                    for i, n in enumerate(streams[name])
                    if not (drop and n and n % drop == 0)
                )
                yield part, option, name, at, target[LOCK:]
    for event in old["event"]:
        for i, part in enumerate(("event", "other1", "other2", "other3")):
            for name, ids in streams.items():
                short = len(ids) == 30 and event == "queue"
                at = (16, 11, 13, 14)[i] if short else (16, 11, 17, 22)[i]
                rows = picture_rows(len(ids), at, event)
                target = "".join(str((ids[t] - n) % 4) for t, n in zip(rows, ids))
                yield part, event, name, at, target[LOCK:]


def score(sequence, target, at):
    if len(sequence) != len(target) or not set(sequence) <= set("0123"):
        raise ValueError("missing or invalid phase")
    cut = max(0, at - LOCK)
    errors = [a != b for a, b in zip(sequence, target, strict=True)]
    before, after = errors[:cut], errors[cut:]
    if not after:
        raise ValueError("no post-event decisions")
    return [
        1,
        len(after),
        sum(after),
        int(after[0]),
        sum(after[6:]),
        sum(after[len(after) // 2 :]),
        int(after[-1]),
        int(any(after)),
        len(before),
        sum(before),
    ]


def collect(inputs, old, exceptions, changes=None):
    h = hashlib.sha256()
    key = None
    table, streams = {}, {}
    for i, (part, option, name, at, target) in enumerate(schedule(inputs, old)):
        if key != (part, option):
            key = (part, option)
            h.update(f"{part}:{option}\n".encode())
        index = str(i)
        a = exceptions.get(index, target)
        b = changes.get(index, a) if changes is not None else a
        if (
            a == target
            and index in exceptions
            or changes is not None
            and index in changes
            and a == b
        ):
            raise ValueError("redundant trace entry")
        result = score(b, target, at)
        h.update(bytes([LOCK, len(b), *map(int, b)]))
        row, failed = table.setdefault(part, {}).setdefault(
            option, [[0] * len(FIELDS), []]
        )
        for j, v in enumerate(result):
            row[j] += v
        if result[6]:
            failed.append(name)
        streams[index] = (part, option, name, target, b)
    if (
        exceptions.keys() - streams.keys()
        or changes
        and changes.keys() - streams.keys()
    ):
        raise ValueError("unknown trace")
    return h.hexdigest(), table, streams


def compare(inputs, system, report):
    if tuple(inputs["fields"]) != FIELDS:
        raise ValueError("different phase counters")
    original = system["results"]
    args = inputs, original, report["exceptions"]
    digest, table, frozen = collect(*args)
    if digest != system["rotations"] or table != original:
        raise ValueError("different baseline decisions")
    digest, table, trial = collect(*args, report["changes"])
    if digest != report["rotations"]:
        raise ValueError("different candidate decisions")
    altered = []
    for i in sorted(report["changes"], key=int):
        group, key, name, target, result = trial[i]
        for frame, (a, b, y) in enumerate(
            zip(frozen[i][4], result, target, strict=True), LOCK
        ):
            if a != b:
                altered.append((group, key, name, frame, a, b, y))
    return table, altered


def totals(table):
    counts = [0] * len(FIELDS)
    for entries in table.values():
        for row, _ in entries.values():
            for j, n in enumerate(row):
                counts[j] += n
    return dict(zip(FIELDS, counts, strict=True))


def audit(path, folder=None):
    return audit_data(json.loads(path.read_bytes()), folder or path.parent)


def audit_data(data, folder):
    def parent(name, sha):
        raw = (folder / name).read_bytes()
        if hashlib.sha256(raw).hexdigest() != sha:
            raise ValueError("unexpected phase archive")
        return json.loads(raw)

    before = parent("sparse-26.json", data["sparse"])
    recovery = parent("phase-recovery-26.json", before["recovery"])
    inputs = parent("phase-26.json", recovery["phase"])
    return compare(inputs, before["systems"]["sparse"], data["phases"])


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("path", type=Path)
    values, changes = audit(p.parse_args().path)
    print(totals(values))
    print("Group, event, recording, frame, before, after, expected")
    for change in changes:
        print(*change)
