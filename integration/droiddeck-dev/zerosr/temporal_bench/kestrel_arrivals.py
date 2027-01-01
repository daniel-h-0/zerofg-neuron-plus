"""Full-resolution first arrivals, including two observationally identical jumps.

Keep camera samples, input size and displacement equal within each pair.
A lost picture changes only the projection clock. A faster pan changes
only displacement. All arms receive the same continuous ledger, and the
renderer gets no indication of either event. Report the development
schedules separately from the frozen challenge.
"""

import hashlib
import tempfile
from pathlib import Path

import crest_results as crest
import kestrel_motion as motion
import numpy as np
import prism_results
import recurrent_skip as skip
from recurrent_checks import digest, require

pan = motion.pan
EVENTS = ("double", "double-speed", "triple", "triple-speed", "mid-speed")
# Match the original development onsets, including the two-frame drain.
START = (26, 30, 24, 29, 28, 25, 22, 23)


# Begin moving before the clock locks. The first six start at the same
# coordinates as the resize sequences. Two more use a different crop of
# the failing reverse start. The rest change sheet or velocity as well.
# Each tuple gives the sheet, input height, eighth-pixel velocity,
# starting displacement from the centre and first disputed arrival.
COLD = (
    (4, 702, 10, -4, 0, 0, 10),
    (4, 738, -10, 4, 0, 0, 11),
    (4, 702, -10, 4, 0, 0, 12),
    (4, 738, 10, -4, 0, 0, 13),
    (4, 720, 10, -4, 0, 0, 10),
    (4, 720, -10, 4, 0, 0, 10),
    (4, 720, -10, 4, -3, 6, 10),
    (4, 720, -10, 4, 4, -3, 11),
    (6, 702, -9, 3, 1, -2, 11),
    (6, 720, 9, -3, 0, 0, 12),
    (7, 738, -11, 5, 0, 0, 13),
    (7, 720, 11, -5, 0, 0, 10),
)
EARLY = ("ordinary", "one", "one-speed", *EVENTS)


def startup(index, event):
    if type(index) is not int or not 0 <= index < len(COLD) or event not in EARLY:
        raise ValueError("unknown startup")
    _, height, sx, sy, x, y, start = COLD[index]
    size = [height * 16 // 9, height]
    count = {"ordinary": 0, "one": 1, "double": 2, "mid": 2.5, "triple": 3}[
        event.removesuffix("-speed")
    ]
    ledger = np.arange(pan.FRAMES)
    trajectory = ledger + count * (ledger >= start)
    clock = ledger if event.endswith("-speed") else trajectory
    offset = np.asarray(pan.OFFSETS)
    shift = offset[clock % 4] - offset[ledger % 4]
    xy = (trajectory[:, None] - 24) * (np.array([sx, sy]) / 8.0) + np.array([x, y])
    projection = xy + shift * (np.array(pan.OUTPUT) / size)
    return size, False, start, clock.tolist(), xy, projection


def schedule(index, event):
    size, step, covered = motion.plan(index)
    if event not in EVENTS:
        raise ValueError("unknown arrival")
    start = (
        START[(index // 4) * 2 + index % 2]
        if index in motion.DEVELOPMENT
        else 21 + (3 * (index // 4) + index % 2) % 10
    )
    count = 2.5 if event == "mid-speed" else (2 if event.startswith("double") else 3)
    ledger = np.arange(pan.FRAMES)
    trajectory = ledger + count * (ledger >= start)
    clock = ledger if event.endswith("-speed") else trajectory
    # Sample at actual camera phases while leaving the transmitted labels
    # unchanged. This translation does not belong in the scoring target.
    offset = np.asarray(pan.OFFSETS)
    shift = offset[clock % 4] - offset[ledger % 4]
    xy = skip.positions(trajectory, step)
    projection = xy + shift * (np.array(pan.OUTPUT) / size)
    return size, covered, start, clock.tolist(), xy, projection


def signatures(path, size, start):
    w, h = size
    pictures = np.memmap(path, "u1", "r", shape=(pan.FRAMES, h, w, 4))
    return [
        hashlib.sha256(part).hexdigest()
        for part in (pictures[:start], pictures[start], pictures[start + 1])
    ]


def replay(bank, worker, programs, index, event, *, cold=False):
    if cold:
        size, covered, start, clock, xy, projection = startup(index, event)
        sheet = pan.source(bank, COLD[index][0])
    else:
        size, covered, start, clock, xy, projection = schedule(index, event)
        tiles = motion.order(index)
        layout = np.broadcast_to(bank[tiles], (pan.SHEETS, len(tiles), *bank.shape[1:]))
        sheet = pan.source(layout.reshape(bank.shape), 0)
    return replay_sheet(
        sheet,
        worker,
        programs,
        index,
        event,
        size,
        covered,
        start,
        clock,
        xy,
        projection,
    )


def replay_sheet(
    sheet, worker, programs, index, event, size, covered, start, clock, xy, projection
):
    """Render a matched experiment with a continuous submitted ledger."""
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        inputs = pan.paint(
            sheet,
            0,
            3,
            covered,
            True,
            path,
            worker,
            input_size=size,
            trajectory=projection,
            area=covered,
        )
        (path / "luma").unlink()
        prefix = signatures(path / "input", size, start)
        offsets = np.floor(xy[start:]).astype(int)
        target = motion.sub.reference(sheet, xy[start:])
        truth = hashlib.sha256(target.tobytes()).hexdigest()
        results = {}
        out = path / "output"
        for name, (exe, route) in programs.items():
            out.unlink(missing_ok=True)
            phase = pan.run(exe, path, 3, True, route, input_size=size)
            w, h = pan.OUTPUT
            frames = np.memmap(out, "u1", "r", shape=(pan.FRAMES, h, w, 4))
            errors = []
            for frame, pos, ref in zip(frames[start:], offsets, target, strict=True):
                y = frame[..., :3].astype("f4") @ np.array([0.25, 0.50, 0.25], "f4")
                d = pan.interior(motion.sub.tiles(y, pos) - ref)
                errors.append(float(np.mean(d * d, dtype="f8")))
            del frames
            results[name] = {
                "picture": pan.digest(out),
                "ms": errors,
                "phase": phase,
                "wrong": skip.wrong(phase, clock),
            }
    return {
        "index": index,
        "event": event,
        "offset": clock,
        "truth": truth,
        "signatures": prefix,
        "inputs": inputs,
        "results": results,
    }


def conflicts(rows, event):
    """Find incompatible clock votes on identical input through t and t+1.

    Use the verified labels and exact rendered pixels for every alternative,
    including partial accelerations. A repeat of the latest image alone
    is insufficient. This describes identifiability within this panel only.
    """
    row = rows[event]
    start = pan.FRAMES - len(next(iter(row["results"].values()))["ms"])
    require(7 <= start < pan.FRAMES - 1)
    matches = [[], []]
    for name, other in sorted(rows.items()):
        require(other["index"] == row["index"] and name == other["event"])
        require(other["inputs"]["labels"] == row["inputs"]["labels"])
        require(other["signatures"][0] == row["signatures"][0])
        require(len(other["signatures"]) == 3)
        require(
            all(len(r["ms"]) == pan.FRAMES - start for r in other["results"].values())
        )
        for delay in range(2):
            if other["signatures"][delay + 1] != row["signatures"][delay + 1]:
                break
            t = start + delay
            if (other["offset"][t] - row["offset"][t]) % 4:
                matches[delay].append(name)
    return matches


def recognition(panels, event, arm):
    """Report literal onset and the first distinguishable input separately."""
    total = right = shared = delayed = first = unresolved = clean = 0
    for rows in panels:
        onset, following = conflicts(rows, event)
        row = rows[event]
        result = row["results"][arm]
        t = pan.FRAMES - len(result["ms"])
        bad = skip.wrong(result["phase"], row["offset"])
        require(bad == result["wrong"])
        total += 1
        right += t not in bad
        shared += bool(onset)
        if onset and following:
            unresolved += 1
            continue
        first_tick = t + bool(onset)
        first += first_tick not in bad
        delayed += bool(onset) and first_tick not in bad
        clean += all(x < first_tick for x in bad)
    return {
        "count": total,
        "at_onset": right,
        "shared": shared,
        "undetermined": unresolved,
        "right_after_split": delayed,
        "at_first_distinct": first,
        "clean_from_distinct": clean,
    }


def verify(rows, index, arms, *, cold=False):
    """A causal vote must agree through the last identical input, even on a miss."""
    events = EARLY if cold else EVENTS
    plan = startup if cold else schedule
    require(set(rows) == set(events))
    seen = {}
    targets = {}
    by_movement = {}
    ledger = None
    for event in events:
        row = rows[event]
        require(
            set(row)
            == {"index", "event", "offset", "truth", "signatures", "inputs", "results"}
        )
        _, _, start, clock, xy, projection = plan(index, event)
        require((row["index"], row["event"], row["offset"]) == (index, event, clock))
        crest.check_recovery(row, arms, start)
        prism_results.check_scores(row["results"])
        digest(row["truth"])
        if ledger is None:
            ledger = row["inputs"]["labels"]
        require(ledger == row["inputs"]["labels"])
        track = xy.tobytes()
        require(targets.setdefault(track, row["truth"]) == row["truth"])
        require(by_movement.setdefault(row["truth"], track) == track)
        signatures = row["signatures"]
        require(isinstance(signatures, list) and len(signatures) == 3)
        for j, stop in enumerate((start, start + 1, start + 2)):
            digest(signatures[j])
            prefix = projection[:stop].tobytes()
            phases = tuple(row["results"][arm]["phase"][: stop - 7] for arm in arms)
            value = (tuple(signatures[: j + 1]), phases)
            require(seen.setdefault(prefix, value) == value)
            token = tuple(signatures[: j + 1])
            require(seen.setdefault(token, phases) == phases)
    require(len({r["inputs"]["input"] for r in rows.values()}) == len(events))
    for a, b in (("triple", "triple-speed"), ("double", "double-speed")):
        require(rows[a]["signatures"][1] != rows[b]["signatures"][1])
    return "double-speed" in conflicts(rows, "triple")[0]
