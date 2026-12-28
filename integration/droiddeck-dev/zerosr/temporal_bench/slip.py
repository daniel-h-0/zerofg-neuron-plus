"""slip.py [--grid MODE] [--initial | --at N | --drop N]
        [--pictures EVENT | --window N [--window-lead K]] ROOT CHAIN... [-- STREAM...]

A game that hitches changes by how many frames a picture lags its label. Each stream runs
once as it is and three times with the labels 1, 2 and 3 frames too new from frame 18 on,
or from the very beginning with --initial. --at moves the slip. --drop tests only
correct labels, withholding each nonzero multiple of N. --pictures changes the pictures
under the original labels, without announcing a jump. --window updates part of the screen.
Add --window-lead to test recovery with that same partial view. Count CPU and shader corrections.
Prints how many frames each ROOT/bin/CHAIN then showed under a wrong phase (jsr_acc_phase.frag).
Without STREAMs, all of them. The scores of score.py do not show this: their labels never slip.
The first column matters as much: motion taken for a slip costs the whole picture its history."""
import argparse
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from readback import rotation

AT = 18
# Row relative to the event -> delay in the source stream until changed.
PICTURES = {
    "repeat": {0: 1},
    "double": {0: 1, 1: 2},
    "skip": {0: -1},
    "skip2": {0: -2},
    "hold": {0: 1, 1: 0},
    "catch": {0: 1, 6: 0},
    "queue": {0: 1, 5: 2, 10: 1, 13: 0},
}
FRAME_BYTES = 1280 * 720 * 4


def rotations(stdout, count, at=AT):
    """A missing vote in the middle must not move the slip to a different source."""
    frames = [line.split() for line in stdout.splitlines()]
    if len(frames) != count or count <= at or any(len(f) not in (5, 8) for f in frames):
        raise ValueError("incomplete slip trace")
    first = next((i for i, f in enumerate(frames) if len(f) == 8), count)
    if first >= at or any(len(f) != 8 for f in frames[first:]):
        raise ValueError("late or missing phase votes")
    return [rotation(f) for f in frames[first:]], at - first


def run(chain, stream, slip, grid="off", initial=False, at=AT, drop=0):
    labels = stream / "labels.txt"
    options = [f"grid={grid}"]
    if grid != "off":
        options.append("sharp=0.20")
    if slip:
        options.append(f"lead={slip}" if initial else f"slip={at}:{slip}")
    if drop:
        options.append(f"drop={drop}")
    with tempfile.TemporaryDirectory() as d:
        r = subprocess.run([str(chain.resolve()), str(stream / 'in.rgba'), str(labels), os.devnull, *options],
                           cwd=d, capture_output=True, text=True, check=False,
                           env=dict({'VK_ICD_FILENAMES': '/usr/share/vulkan/icd.d/nvidia_icd.json'}, **os.environ))
    if r.returncode:
        raise SystemExit(f'{chain.name} on {stream.name}: {r.stderr[-400:]}')
    # Check the actual identities even when a recording starts at a
    # nonzero ledger index. The slip is indexed by row, drops by label.
    expected = []
    for i, line in enumerate(labels.read_text().splitlines()):
        frame, pid = map(int, line.split()[:2])
        shift = slip if initial or i >= at else 0
        if drop and frame and frame % drop == 0:
            continue
        expected.append((frame + shift, (pid + shift) % 4))
    count = len(expected)
    actual = [tuple(map(int, line.split()[:2])) for line in r.stdout.splitlines()]
    if actual != expected:
        raise ValueError(f"{chain.name} on {stream.name}: wrong replay order or phase label")
    if grid != "off" and f"Grid dispatches or matched responses: {count}" not in r.stderr.splitlines():
        raise ValueError(f"{chain.name} on {stream.name}: incomplete grid coverage")
    # There is no change point in a drop test. The retained stream may
    # be shorter than the default slip index but must reach a vote.
    phase, start = rotations(r.stdout, count, min(at, count - 1) if drop else at)
    return phase, 0 if initial or drop else start


def last_event_row(at, event):
    changes = PICTURES[event]
    return at + max(changes) + max(0, -min(changes.values()))


def picture_rows(count, at, event):
    """Which picture arrived for each row of the original ledger?"""
    if event not in PICTURES or not 0 < at < count:
        raise ValueError("invalid picture event or index")
    changes = PICTURES[event]
    if last_event_row(at, event) >= count:
        raise ValueError("stream ends before the event completes")
    delay, rows = 0, []
    for i in range(count):
        delay = changes.get(i - at, delay)
        if i - delay >= count:
            break
        rows.append(i - delay)
    return rows


def picture_errors(chain, stream, grid, at, event):
    """Repeat or omit input pictures while the submitted labels keep advancing."""
    lines = (stream / "labels.txt").read_text().splitlines()
    phases = [int(row.split()[1]) for row in lines]
    rows = picture_rows(len(lines), at, event)
    source = stream / "in.rgba"
    if source.stat().st_size != len(lines) * FRAME_BYTES or any(p not in range(4) for p in phases):
        raise ValueError(f"{stream.name}: expected a labelled 1280x720 stream")
    with tempfile.TemporaryDirectory() as folder:
        temp = Path(folder)
        (temp / "labels.txt").write_text("\n".join(lines[:len(rows)]) + "\n")
        with source.open("rb") as inp, (temp / "in.rgba").open("wb") as out:
            for row in rows:
                inp.seek(row * FRAME_BYTES)
                out.write(inp.read(FRAME_BYTES))
        votes, first = run(chain, temp, 0, grid=grid, at=at)
    # Real ledger numbers can jump. Derive the target from the actual
    # picture's phase, never from the index difference alone.
    expected = [(phases[row] - phases[i]) % 4 for i, row in enumerate(rows)]
    return [v != target for v, target in zip(votes[first:], expected[at:], strict=True)]


def visible(window):
    """Which source pixels can change behind the overlay?"""
    import numpy as np

    y, x = np.ogrid[:720, :1280]
    if 1 <= window <= 5:
        cy, cx = (np.random.default_rng(1501 * window).random(2) - .5) * .6
        radius = (.006, .018, .05, .09, .14)[window - 1]
        return ((y - 360) / 720 - cy)**2 + ((x - 640) / 1280 - cx)**2 < radius**2
    if window == 6:
        return np.broadcast_to(y % 144 < 9, (720, 1280))
    if window == 7:
        return np.broadcast_to(x % 160 < 9, (720, 1280))
    if window == 8:
        return np.broadcast_to((y > 230) & (y < 490), (720, 1280))
    if window == 9:
        return np.broadcast_to(x < 325, (720, 1280))
    if window == 10:
        return (y % 144 < 16) | (x % 160 < 12)
    if window == 11:
        return (x < 640) & (y < 550)
    if window == 12:
        return (x >= 510) & (y >= 40)
    if window == 13:
        return (y >= 104) & (y < 655) & (x >= 80) & (x < 1200)
    if window == 14:
        return np.broadcast_to(x >= 225, (720, 1280))
    raise ValueError("invalid overlay window")


def window_errors(chain, stream, grid, window, lead=0, at=AT):
    """Count false corrections separately from recovery after a deliberate slip."""
    import numpy as np

    labels = (stream / "labels.txt").read_bytes()
    source = stream / "in.rgba"
    count = len(labels.splitlines())
    if count < 2 or source.stat().st_size != count * FRAME_BYTES:
        raise ValueError(f"{stream.name}: expected a labelled 1280x720 stream")
    if lead not in range(4) or (lead and not 0 < at < count):
        raise ValueError("invalid window lead or index")
    # Select whole RGBA pixels at once. The byte order also fixes the
    # constant surround to (10, 10, 10, 255) on any host.
    pictures = np.memmap(source, "<u4", "r", shape=(count, 720, 1280))
    background = np.uint32(0xff0a0a0a) if window in (1, 3, 5, 7, 9, 13) else pictures[0]
    mask = visible(window)
    with tempfile.TemporaryDirectory() as folder:
        temp = Path(folder)
        (temp / "labels.txt").write_bytes(labels)
        with (temp / "in.rgba").open("wb") as out:
            for picture in pictures:
                np.where(mask, picture, background).astype("<u4", copy=False).tofile(out)
        votes, start = run(chain, temp, lead, grid=grid, at=at if lead else count - 1)
    if not lead:
        start = 0
    return [v != 0 for v in votes[:start]], [v != (-lead) % 4 for v in votes[start:]]


def picture_report(root, chains, streams, args, pool):
    jobs = [(name, stream) for name in chains for stream in streams]

    def replay(job):
        name, stream = job
        chain = root / "bin" / name
        before = []
        if args.window:
            before, wrong = window_errors(chain, stream, args.grid, args.window, args.window_lead, args.at)
        else:
            wrong = picture_errors(chain, stream, args.grid, args.at, args.pictures)
        row = [len(wrong), sum(wrong), sum(wrong[6:]), int(wrong[-1])]
        return row + [len(before), sum(before)] if args.window_lead else row

    extra = " prior_votes prior_wrong" if args.window_lead else ""
    print("stream         chain            votes wrong after_six wrong_end" + extra)
    totals = {name: [0] * (6 if args.window_lead else 4) for name in chains}
    for (name, stream), row in zip(jobs, pool.map(replay, jobs), strict=True):
        print(f"{stream.name:14s} {name:14s}", *(f"{x:6d}" for x in row))
        totals[name] = [a + b for a, b in zip(totals[name], row, strict=True)]
    for name, row in totals.items():
        print(f"{'TOTAL':14s} {name:14s}", *(f"{x:6d}" for x in row))


def main():
    k = sys.argv.index('--') if '--' in sys.argv else len(sys.argv)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("chains", nargs="+")
    parser.add_argument("--grid", choices=("off", "lite", "full", "any"), default="off")
    parser.add_argument("--pictures", choices=PICTURES, help="keep the ledger and change the picture order")
    parser.add_argument("--window", type=int, choices=range(1, 15), help="test a partial-screen update")
    parser.add_argument("--window-lead", type=int, choices=(1, 2, 3), default=0,
                        help="advance the labels in a partial-screen test by this many frames")
    timing = parser.add_mutually_exclusive_group()
    timing.add_argument("--initial", action="store_true", help="start with the wrong label and score from the first vote")
    timing.add_argument("--at", type=int, help="zero-based row to start the slip (default 18)")
    timing.add_argument("--drop", type=int, help="withhold nonzero frame numbers divisible by N")
    args = parser.parse_args(sys.argv[1:k])
    if args.pictures and (args.initial or args.drop is not None or args.window):
        parser.error("--pictures accepts only --at as a timing option")
    if args.window_lead and not args.window:
        parser.error("--window-lead requires --window")
    if args.window and (args.initial or args.drop is not None or (args.at is not None and not args.window_lead)):
        parser.error("--window allows --at only with --window-lead")
    if args.at is None:
        args.at = AT
    if args.at < 1 or (args.drop is not None and args.drop < 2):
        parser.error("use a positive slip index or a drop interval of at least two")
    root, chains = args.root.resolve(), args.chains
    streams = sorted(p.parent for d in ('seq', 'live', 'real/seq') for p in (root / d).glob('*/labels.txt')
                     if p.parent.name != 'forest_cut' and not p.parent.name.endswith('_off'))      # nothing to find without jitter
    if sys.argv[k + 1:]:
        streams = [root / s for s in sys.argv[k + 1:]]
    else:
        last = last_event_row(args.at, args.pictures) if args.pictures else (1 if args.window and not args.window_lead else args.at)
        usable = [s for s in streams if len((s / "labels.txt").read_text().splitlines()) > last]
        if len(usable) < len(streams):
            print(f"Skipped {len(streams) - len(usable)} streams too short for the test.", file=sys.stderr)
        streams = usable
    shifts = range(1 if args.drop else 4)
    jobs = [(c, s, k) for c in chains for s in streams for k in shifts]
    if not streams:
        parser.error("no streams")
    with ThreadPoolExecutor(int(os.environ.get('THOR_JOBS', '1'))) as pool:
        if args.pictures or args.window:
            return picture_report(root, chains, streams, args, pool)
        done = dict(zip(jobs, pool.map(lambda j: run(root / 'bin' / j[0], j[1], j[2],
                                                     args.grid, args.initial, args.at, args.drop), jobs)))
    total, counts = {}, {}
    print(f'wrong frames with drops every {args.drop}' if args.drop else 'wrong frames: label right, 1, 2, 3 too new')
    for s in streams:
        for c in chains:
            row = []
            for k in shifts:
                phase, start = done[c, s, k]
                measured = phase[start:] if k else phase
                row.append(sum(p != (4 - k) % 4 for p in measured))
                total[c, k] = total.get((c, k), 0) + row[-1]
                counts[c, k] = counts.get((c, k), 0) + len(measured)
            print(f'{s.name:14s} {c:14s}', *(f'{n:4d}' for n in row))
    for c in chains:
        print(f'{"VOTES":14s} {c:14s}', *(f'{counts[c, k]:4d}' for k in shifts))
        print(f'{"TOTAL":14s} {c:14s}', *(f'{total[c, k]:4d}' for k in shifts))


if __name__ == '__main__':
    main()
