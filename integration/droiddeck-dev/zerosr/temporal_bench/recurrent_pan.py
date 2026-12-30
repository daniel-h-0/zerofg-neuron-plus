"""Validate or reproduce the 1080p moving-sheet experiment from the raw inputs.

The phase strings are observed outputs. A phase fix is allowed to change
them but the two deliveries of one filter must still agree. Use the native
32-frame sequence and the exact 192-patch interiors from natural_motion.
"""

import argparse
import json
import re
from pathlib import Path

import numpy as np

RECORD = (
    Path(__file__).resolve().parents[1]
    / "measurements/evidence/temporal/recurrent-30/pan.json"
)
ROUTES = ("gpu", "worker")
VARIANTS = (
    "r8",
    "motion",
    "combined",
    "detail",
    "travel",
    "narrow",
    "cycle",
    "firm",
    "balanced",
)


def roles(side, covered):
    return {
        "full": ("full", "full"),
        **{
            f"{k}_{r}": (k, r)
            for k in VARIANTS
            if (k != "motion" or (side == 3 and not covered))
            and (k != "travel" or side == 3)
            and (k != "narrow" or side == 4)
            for r in ROUTES
        },
    }


def check(row):
    def require(v):
        if not v:
            raise ValueError(f"invalid observation on {row['case']}")

    def digest(x):
        require(isinstance(x, str) and re.fullmatch(r"[0-9a-f]{64}", x))

    i, side, covered = row["case"]
    require(i in range(9) and side in (3, 4) and type(covered) is bool)
    require(set(row["inputs"]) == {"input", "labels", "replies"})
    for x in [row["source"], row["truth"], *row["inputs"].values()]:
        digest(x)
    results = row["results"]
    require(results.keys() == roles(side, covered).keys())
    for k, x in results.items():
        digest(x["picture"])
        require(re.fullmatch(r"[0-3]{25}", x["phase"]))
        z = np.asarray(x["metrics"], float)
        require(
            z.shape == (20, 6)
            and np.isfinite(z).all()
            and (z[:, [0, 1, 2, 3, 5]] >= 0).all()
        )
        require((z[:, 3] == z[0, 3]).all() and z[0, 3] > 0)
        require(z[0, 3] == results["full"]["metrics"][0][3])
        # The high-frequency error must close on the corresponding two energies and cross term.
        require(
            np.allclose(z[:, 2], z[:, 3] - 2 * z[:, 4] + z[:, 5], rtol=1e-6, atol=1e-6)
        )
        if k.endswith("_worker"):
            require(x["phase"] == results[k.replace("_worker", "_gpu")]["phase"])
        if k.startswith("motion_"):
            require(x["phase"] == results[k.replace("motion_", "r8_")]["phase"])
    return results


def verify(record):
    if record["version"] != 2:
        raise ValueError("unexpected study version")
    pins = record["programs"]
    if (
        set(pins) != {"full", "worker", *VARIANTS}
        or not all(re.fullmatch("[0-9a-f]{64}", x) for x in pins.values())
        or len(set(pins.values())) != len(pins)
    ):
        raise ValueError("unexpected program identities")
    found = set()
    refs = {}
    for row in record["rows"]:
        i, side, covered = row["case"]
        key = (i, side, covered)
        identity = (row["source"], row["truth"])
        if key in found or identity != refs.setdefault(i, identity):
            raise ValueError("duplicate or mismatched sheet")
        found.add(key)
        check(row)
    if found != {
        (i, s, a) for i in range(9) for s, a in ((3, False), (3, True), (4, False))
    }:
        raise ValueError("incomplete comparison")
    return record


def scores(rows, lo=8, hi=20):
    if not rows or not 0 <= lo < hi <= 20:
        raise ValueError("empty interval")
    results = [check(row) for row in rows]
    if any(r.keys() != results[0].keys() for r in results):
        raise ValueError("different arms")
    out = {}
    for k in results[0]:
        raw = np.array([r[k]["metrics"] for r in results], np.float64)
        per = raw[:, lo:hi].mean(1)
        mean = per.mean(0)
        out[k] = (np.sqrt(mean[:3]), mean[4] / mean[3], per[:, :2])
    return out


def summary(record):
    for side, area in [(3, False), (3, True), (4, False)]:
        rows = [r for r in record["rows"] if r["case"][1:] == [side, area]]
        for name, a, b in (("at rest", 0, 8), ("pan", 8, 20), ("late pan", 12, 20)):
            data = scores(rows, a, b)
            base, _, per = data["full"]
            for k, (x, c, obs) in data.items():
                print(
                    side / 2,
                    "averaged" if area else "direct",
                    name,
                    k,
                    "RMS",
                    *x.round(4),
                    "contrast",
                    round(c, 4),
                    "change %",
                    *((x / base - 1) * 100).round(3),
                    "wins",
                    *(obs < per).sum(0),
                )


def replay(record, bank, programs, indices):
    import natural_motion as p

    tiles = p.load_validation(bank)
    for row in record["rows"]:
        i, side, covered = row["case"]
        if i not in indices:
            continue
        arms = {
            key: (programs[exe], kind)
            for key, (exe, kind) in roles(side, covered).items()
        }
        x = p.trial(
            p.source(tiles, i), i, side, covered, True, arms, programs["worker"]
        )
        if dict(case=row["case"], **x) != row:
            raise ValueError(f"changed replay {row['case']}")
        print("verified", row["case"], flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--record", type=Path, default=RECORD)
    p.add_argument("--sheet", type=int, action="append", choices=range(9))
    keys = ("bank", "worker", "full", *VARIANTS)
    for k in keys:
        p.add_argument("--" + k, type=Path)
    a = p.parse_args()
    record = verify(json.loads(a.record.read_bytes()))
    if any(getattr(a, k) for k in keys) or a.sheet:
        if not all(getattr(a, k) for k in keys):
            p.error("supply all programs and bank")
        replay(record, a.bank, vars(a), a.sheet or range(9))
    else:
        summary(record)
