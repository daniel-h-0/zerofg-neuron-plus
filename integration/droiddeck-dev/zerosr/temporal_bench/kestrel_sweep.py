"""Check detail and temporal continuity through the transition near 1.5x.

Use the original high-detail sheet, the same 32 projections and both
directions on every grid. Include the neighbouring odd heights and use
the renderer's integer dimensions in both axes. Keep point and area
sampling separate, with matched on-time integer replies for both. Then
repeat the three primary sizes on all nine validation sheets so the
choice of a particularly textured sheet cannot hide a regression.
"""

import hashlib
import tempfile
from pathlib import Path

import numpy as np

import glide_results as glide
import natural_motion as pan
import recurrent_subpixel as sub
from recurrent_checks import digest, require

# Include both shoulders of the motion gate, the exact 1.5x point
# and the nearest integral height to it on either side.
HEIGHTS = (
    675,
    684,
    692,
    702,
    711,
    716,
    719,
    720,
    721,
    724,
    729,
    733,
    738,
    742,
    747,
    756,
    765,
)
COUNT = 4 * len(HEIGHTS)
SHEET = 4
SIZES = (702, 720, 738)
REPEAT = tuple(4 * HEIGHTS.index(h) + i for h in SIZES for i in range(4))
FIELDS = len(REPEAT) * pan.SHEETS


def plan(index):
    if type(index) is not int or index not in range(COUNT):
        raise ValueError("unknown sweep row")
    height = HEIGHTS[index // 4]
    sign = 1 if index % 2 == 0 else -1
    return (
        [round(height * 16 / 9), height],
        [sign * 1.25, -sign * 0.5],
        bool(index % 4 >= 2),
    )


def run(bank, worker, programs, index, *, sheet_index=SHEET, jitter=True):
    size, step, area = plan(index)
    if type(sheet_index) is not int or sheet_index not in range(pan.SHEETS):
        raise ValueError("unknown validation sheet")
    sheet = pan.source(bank, sheet_index)
    trajectory = sub.positions(step)
    xy = trajectory[pan.STATIC :]
    truth = sub.reference(sheet, xy)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        inputs = pan.paint(
            sheet,
            sheet_index,
            3,
            area,
            jitter,
            root,
            worker,
            trajectory=trajectory,
            input_size=size,
            area=area,
        )
        (root / "luma").unlink()
        results = {}
        frames = root / "output"
        for name, (exe, route) in programs.items():
            frames.unlink(missing_ok=True)
            phase = pan.run(exe, root, 3, jitter, route, input_size=size)
            results[name] = {
                "phase": phase,
                "picture": pan.digest(frames),
                "metrics": sub.score(frames, truth, xy),
            }
    return {
        "index": index,
        "inputs": inputs,
        "truth": hashlib.sha256(truth.tobytes()).hexdigest(),
        "results": results,
    }


def field(index):
    """Map a repeat to its source sheet and to the original grid index."""
    if type(index) is not int or index not in range(FIELDS):
        raise ValueError("unknown field row")
    sheet, slot = divmod(index, len(REPEAT))
    return sheet, REPEAT[slot]


def repeat(bank, worker, programs, number):
    sheet, index = field(number)
    return dict(sheet=sheet, **run(bank, worker, programs, index, sheet_index=sheet))


def _check(rows, arms, *, repeats):
    expected = FIELDS if repeats else COUNT
    require(len(rows) == expected)
    arm_set = set(arms)
    require(
        arm_set
        and all(
            (repeats and name == "full") or name.rsplit("_", 1)[-1] in ("gpu", "worker")
            for name in arm_set
        )
    )
    keys = {"index", "inputs", "truth", "results"}
    if repeats:
        keys.add("sheet")
    sources = set()
    targets = {}
    ledger = rows[0]["inputs"]["labels"]
    for number, row in enumerate(rows):
        sheet, index = field(number) if repeats else (SHEET, number)
        require(
            set(row) == keys and type(row["index"]) is int and row["index"] == index
        )
        if repeats:
            require(type(row["sheet"]) is int and row["sheet"] == sheet)
        glide.check_votes(row, arms)
        digest(row["truth"])
        require(row["inputs"]["labels"] == ledger)
        source = row["inputs"]["input"]
        require(source not in sources)
        sources.add(source)
        seen = {}
        phases = {}
        for name, a in row["results"].items():
            require(set(a) == {"metrics", "phase", "picture"})
            model = name.rsplit("_", 1)[0]
            require(phases.setdefault(model, a["phase"]) == a["phase"])
            m = a["metrics"]
            require(len(m) == 6 and seen.setdefault(a["picture"], m) == m)
            for j, n in enumerate((12, 11, 8, 12, 12, 12)):
                glide.vector(m[j], n, signed=j == 4)
            require(min(m[5]) > 0)
            target = (row["truth"], m[5])
            require(targets.setdefault((sheet, index % 2), target) == target)
    require(len({t[0] for t in targets.values()}) == 2 * (pan.SHEETS if repeats else 1))


def verify(rows, arms, *, shared=None):
    """Verify all rows and match any repeated grids to the main controls."""
    _check(rows, arms, repeats=False)
    for index, row in enumerate(rows):
        size, step, area = plan(index)
        if shared is not None and (
            size[1] == 720 or (not area and size[1] in (702, 738))
        ):
            control = shared[(size[1], step[0], area)]
            require(
                row["inputs"] == control["inputs"] and row["truth"] == control["truth"]
            )
            require(
                all(row["results"][name] == control["results"][name] for name in arms)
            )


def verify_fields(rows, arms, grid):
    """Require the middle sheet to reproduce every corresponding sweep arm."""
    _check(rows, arms, repeats=True)
    require(len(grid) == COUNT)
    for index in REPEAT:
        row = rows[len(REPEAT) * SHEET + REPEAT.index(index)]
        shared = grid[index]
        require(row["inputs"] == shared["inputs"] and row["truth"] == shared["truth"])
        require(row["results"].keys() == shared["results"].keys() | {"full"})
        for name, value in shared["results"].items():
            require(row["results"][name] == value)


def metrics(row, name):
    m = np.array([np.mean(x) for x in row["results"][name]["metrics"]])
    return np.r_[
        np.sqrt(m[:4]), m[4] / m[5], np.sqrt(max(0.0, m[3] - (m[4] - m[5]) ** 2 / m[5]))
    ]


# Lab 13 Full ignores its sharpening slider on spatial draws. Test
# both values, then put Full through the R8 filter using the split
# and independent fetch binaries from trial-28/freeze.json.
CONTROLS = {
    "full_matched": "6af57af0e8037642994df517ce0df13b383b586e404c16d55b935a4756a95e9a",
    "full_direct": "00f02dc1bfddb85c2810077e25603900d4f370fa47ffffc29a200db018362ca8",
}
SPATIAL = (
    "full",
    "full_zero",
    *CONTROLS,
    *(f"{m}_{r}" for m in ("balanced", "lark", "kestrel") for r in ("gpu", "worker")),
)


def spatial(bank, worker, programs, index):
    """Replay the same underlying pan without camera jitter or history."""
    if type(index) is not int or index not in REPEAT:
        raise ValueError("unknown single-frame control")
    routes = {
        "full": (programs["full"], "full"),
        "full_zero": (programs["full"], "matched"),
        **{name: (programs[name], "matched") for name in CONTROLS},
    }
    for m in ("balanced", "lark", "kestrel"):
        for r in ("gpu", "worker"):
            routes[m + "_" + r] = (programs[m], r)
    return run(bank, worker, routes, index, jitter=False)


def zero_labels():
    ledger = "".join(f"{i} {i % 4} 0 0\n" for i in range(pan.FRAMES))
    return hashlib.sha256(ledger.encode()).hexdigest()


def verify_spatial(cases, grid):
    """The new temporal trial must leave the single-frame path byte exact."""
    labels = zero_labels()
    used = {r["inputs"]["input"] for r in grid}
    require(len(grid) == COUNT)
    for row, i in zip(cases, REPEAT, strict=True):
        ref = grid[i]
        require(set(row) == {"index", "inputs", "truth", "results"})
        require(type(row["index"]) is int and row["index"] == ref["index"] == i)
        require(row["truth"] == ref["truth"])
        pins = row["inputs"]
        require(set(pins) == {"labels", "input", "replies"})
        for value in pins.values():
            digest(value)
        require(pins["labels"] == labels and labels != ref["inputs"]["labels"])
        require(
            pins["input"] not in used and pins["replies"] != ref["inputs"]["replies"]
        )
        used.add(pins["input"])
        arms = row["results"]
        require(arms.keys() == set(SPATIAL))
        require(arms["full"] == arms["full_zero"])
        require(arms["full_matched"] == arms["full_direct"])
        energy = next(iter(ref["results"].values()))["metrics"][5]
        seen = {}
        for obs in arms.values():
            require(set(obs) == {"picture", "phase", "metrics"} and obs["phase"] == "")
            digest(obs["picture"])
            m = obs["metrics"]
            require(
                len(m) == 6
                and m[5] == energy
                and seen.setdefault(obs["picture"], m) == m
            )
            for j, n in enumerate((12, 11, 8, 12, 12, 12)):
                glide.vector(m[j], n, signed=j == 4)
        for route in ("gpu", "worker"):
            require(
                arms["balanced_" + route]
                == arms["lark_" + route]
                == arms["kestrel_" + route]
            )
