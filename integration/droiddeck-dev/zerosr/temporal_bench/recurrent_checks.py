"""Audit the small development controls separately from the 1080p pan."""

import json
import re
from pathlib import Path

import numpy as np

RECORD = (
    Path(__file__).resolve().parents[1]
    / "measurements/evidence/temporal/recurrent-30/checks.json"
)
WIDTHS = (128, 192, 216, 232, 240, 252, 256, 260, 272, 280, 288, 320)
EVENTS = ("normal", "hold", "catch", "burst", "queue", "skip")
SIZES = {
    f"{net}_{route}"
    for net in ("r8", "combined", "detail", "narrow", "cycle", "firm", "balanced")
    for route in ("gpu", "worker")
}
ORDERS = {
    "r8_worker",
    "combined_worker",
    "guarded_worker",
    "cycle_worker",
    "firm_worker",
    "balanced_worker",
}
PARTS = {
    "full",
    *(
        k + "_worker"
        for k in ("r8", "constant", "display", "motion", "onset", "combined")
    ),
}


def require(value):
    if not value:
        raise ValueError("inconsistent motion control")


def digest(value):
    require(isinstance(value, str) and re.fullmatch("[a-f0-9]{64}", value))


def sample(row, keys):
    obs = row["results"]
    require(obs.keys() == keys)
    require(row["inputs"].keys() == {"input", "labels", "replies"})
    for v in row["inputs"].values():
        digest(v)
    offset = row["offset"]
    require(len(offset) == 32 and all(type(i) is int and 0 <= i < 34 for i in offset))
    if row["event"] == "normal":
        require(offset == list(range(32)))
    ref = None
    for name, r in obs.items():
        digest(r["picture"])
        if name != "full":
            digest(r["history"])
        require(re.fullmatch("[0-3]{25}", r["phase"]))
        require(
            [j for j, t in enumerate(r["phase"], 7) if int(t) != (offset[j] - j) % 4]
            == r["wrong"]
        )
        if row["event"] != "normal":
            require(r["metrics"] == {})
            continue
        a = np.asarray(r["metrics"], float)
        require(
            a.shape == (10,)
            and np.isfinite(a).all()
            and min(a[[0, 1, 2, 3, 5, 6, 7, 8]]) >= 0
        )
        ref = a[3] if ref is None else ref
        require(ref == a[3] and ref > 0 and max(a[7:9]) <= 1)
        require(np.isclose(a[2], a[3] - 2 * a[4] + a[5], rtol=1.0e-5, atol=1.0e-6))


def camera(row, keys):
    require(row["size"] == [384, 216] and row["output"] == [576, 324])
    require(row["results"].keys() == keys)
    require(
        row["ref"].keys() == {"id.bin", "flow.bin", "truth.rgba"}
        and row["inputs"].keys() == {"in.rgba", "labels.txt"}
    )
    for v in [*row["ref"].values(), *row["inputs"].values(), row["packet"]]:
        digest(v)
    ref = None
    for name, (picture, phase, scores, count, hist, sums, report) in row[
        "results"
    ].items():
        for v in [picture, report]:
            digest(v)
        if name != "full":
            digest(hist)
        require(re.fullmatch("[0-3]{29}", phase))
        a = np.asarray(sums, float)
        require(a.shape == (14,) and np.isfinite(a).all())
        n, m, err, raw, low, cov, power = a[:7]
        require(n == 576 * 324 * 22 and 0 < m <= n and m == count and power > 0)
        pair = (m, power)
        ref = pair if ref is None else ref
        require(pair == ref and min(err, raw, low, *a[7:]) >= 0)
        calc = np.array(
            [np.sqrt(err / n), np.sqrt(low / m), cov / power, np.sqrt(raw / m)]
        )
        require(np.shape(scores) == (4,) and np.max(abs(calc - scores)) < 5.02e-5)


def verify(obj):
    require(
        set(obj)
        == {"sizes", "components", "orders", "cameras", "directions", "fraction"}
    )
    expected = {
        "directions": {(i, 256, "normal") for i in range(16, 28)},
        "sizes": {(i, w, "normal") for i in (0, 1) for w in WIDTHS},
        "orders": {(i, (256, 252, 192)[i % 3], e) for i in range(2, 8) for e in EVENTS},
        "components": {(i, 256, "normal") for i in range(8, 16)},
    }
    for tag, cases in expected.items():
        for r in obj[tag]:
            info = r["info"]
            w, h = info["size"]
            i = info["index"]
            ident = (i, w, r["event"])
            require(ident in cases and h * 4 == w * 3 and len(set(info["ids"])) == 12)
            cases.remove(ident)
            if tag == "directions":
                require(
                    info["step"]
                    == [[0, 1], [0, -1], [1, 0], [-1, 0], [-1, 1], [2, 0]][(i - 16) % 6]
                )
                require(info["foot"] == (-1 if i < 22 else 1))
                sample(
                    r,
                    {
                        "full",
                        "r8_worker",
                        "combined_worker",
                        "detail_worker",
                        "cycle_worker",
                        "firm_worker",
                        "balanced_worker",
                    },
                )
            elif tag == "sizes":
                require(info["foot"] == i and info["step"] == [[1, 0], [0, -1]][i])
                sample(r, SIZES | ({"full"} if w in (192, 256) else set()))
                if w in (128, 192, 320):
                    obs = r["results"]
                    for k in SIZES:
                        require(obs[k] == obs["r8_" + k.split("_")[1]])
            else:
                sample(r, ORDERS if tag == "orders" else PARTS)
        require(not cases)
    cams = {
        (c, area)
        for c in ("town_stopgo", "forest_walk", "scrub_pan")
        for area in (False, True)
    }
    for r in obj["cameras"]:
        key = (r["camera"][0], r["area"])
        require(key in cams)
        cams.remove(key)
        camera(r, SIZES | {"full"})
    require(not cams)
    keys = {
        "full",
        "r8_worker",
        "r8_gpu",
        "balanced_worker",
        "balanced_gpu",
        "cycle_worker",
        "firm_worker",
        "combined_worker",
        "combined_gpu",
    }
    steps = [[0.5, 0], [0.75, 0], [1.25, 0], [0, -0.75], [-1.25, 0.5], [1.5, 0]]
    require(len(obj["fraction"]) == 12)
    seen = set()
    for i, row in enumerate(obj["fraction"]):
        x = row["info"]
        require(
            x["index"] == i
            and len(set(x["ids"])) == 12
            and seen.isdisjoint(x["ids"])
            and x["step"] == steps[i % 6]
            and x["size"] == [256, 192]
            and x["foot"] == (-1 if i < 6 else 1)
        )
        require(
            row["results"].keys() == keys
            and set(row["inputs"]) == {"labels", "replies", "input"}
        )
        seen.update(x["ids"])
        for v in [row["truth"], *row["inputs"].values()]:
            digest(v)
        for r in row["results"].values():
            digest(r["picture"])
            require(re.fullmatch("[0-3]{25}", r["phase"]))
            z = np.asarray(r["ms"], float)
            require(z.shape == (3,) and np.isfinite(z).all() and min(z) >= 0)
    return obj


def report(obj):
    def rms(rows, k):
        a = np.array([r["results"][k]["metrics"] for r in rows])
        return np.sqrt(a[:, :3])

    for group in [0, 1]:
        rows = sorted(
            (r for r in obj["sizes"] if r["info"]["index"] == group),
            key=lambda r: r["info"]["size"][0],
        )
        print("source width", WIDTHS)
        for k in sorted(SIZES - {"r8_gpu", "r8_worker"}):
            b = "r8_" + k.split("_")[1]
            print(
                group,
                k,
                "image / motion change % vs R8",
                ((rms(rows, k) / rms(rows, b) - 1) * 100).round(2).T[:2],
            )
    for foot in (-1, 1):
        rows = [r for r in obj["directions"] if r["info"]["foot"] == foot]
        for k in sorted(rows[0]["results"]):
            x = rms(rows, k)
            print(
                "directions",
                foot,
                k,
                np.sqrt(np.mean(x * x, axis=0)).round(4),
                "wins vs Full",
                (x < rms(rows, "full")).sum(0),
            )
    for foot in (-1, 1):
        rows = [r for r in obj["fraction"] if r["info"]["foot"] == foot]
        for k in sorted(rows[0]["results"]):
            print(
                "fraction",
                foot,
                k,
                np.sqrt(np.mean([r["results"][k]["ms"] for r in rows], axis=0)).round(
                    4
                ),
            )
    for e in EVENTS:
        rows = [r for r in obj["orders"] if r["event"] == e]
        print(
            e,
            {
                k: sum(len(r["results"][k]["wrong"]) for r in rows)
                for k in sorted(ORDERS)
            },
        )
    for foot in [-1, 1]:
        rows = [r for r in obj["components"] if r["info"]["foot"] == foot]
        for k in sorted(PARTS):
            print(
                "components",
                foot,
                k,
                np.sqrt(np.mean(rms(rows, k) ** 2, axis=0)).round(4),
            )
    for row in obj["cameras"]:
        for k, v in row["results"].items():
            print(row["camera"][0], row["area"], k, *v[2])


if __name__ == "__main__":
    report(verify(json.loads(RECORD.read_bytes())))
