"""Report paired agreement with held camera samples, grouped by game.

Run from temporal_bench with a camera-26.json file or the default archive.
Every pair receives equal weight within its game. Negative percentages
mean less discrepancy. This test has no high-resolution game reference.
"""

import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

from recording_pairs import _hashes

EVIDENCE = Path(__file__).resolve().parents[1] / "measurements/evidence/temporal"
SIZES = ("1280x720", "1136x639", "960x540")
GAMES = ("skyrim", "ac7")
MODES = ("single", "jitter")
ROUTES = ("gpu", "npu")
EXECUTORS = {
    "gpu": ("exact-new", "ch0"),
    "npu": ("exact-new", "ch0"),
    "full": ("exact-old", "exact-fix"),
    "npu13": ("exact-old", "exact-fix"),
    "same_gpu": ("resolve13", "resolvefixed13"),
    "same_npu": ("resolve13", "resolvefixed13"),
    "c9": ("opuschecked", "opusfixed"),
    "fsr": ("rt6",),
}
PROFILES = {
    mode + "-" + arm: {
        "exe": bins[i],
        "sharp": 0.2 if i or arm in ("full", "npu13", "fsr", "c9") else 0.0,
    }
    for arm, bins in EXECUTORS.items()
    for i, mode in enumerate(MODES[: len(bins)])
}
MEASURES = ("next", "cycle", "hold", "current", "change", "contrast")
COLUMNS = [method + "_" + k for method in ("lanczos", "bilinear") for k in MEASURES] + [
    "output"
]
BASES = ("release", "common", "spatial", "c9", "fsr", "gpu")


def label_hash(phase, mode):
    """Independently reconstruct the 23 replay labels, including the frame numbers."""
    shifts = (
        ("-0.125", "-0.375"),
        ("0.375", "-0.125"),
        ("-0.375", "0.125"),
        ("0.125", "0.375"),
    )
    digest = hashlib.sha256()
    for i in range(23):
        p = (phase + i) % 4
        frame = i if mode == "single" else i + phase
        dx, dy = ("0", "0") if mode == "single" else shifts[p]
        digest.update(f"{frame} {p} {dx} {dy}\n".encode())
    return digest.hexdigest()


def validate(data):
    if (
        data["version"] != 1
        or data["columns"] != COLUMNS
        or data["profiles"] != PROFILES
    ):
        raise ValueError("wrong score schema, sharpening or executable")
    _hashes(data["scorer"])
    engines = {spec["exe"] for spec in PROFILES.values()} | {"knot", "feature"}
    for name in engines:
        _hashes(data["tools"][name])
    for h in (540, 720):
        residual = data["tools"][f"residual-{h}"]
        if len(residual) != 3:
            raise ValueError("missing worker plan")
        _hashes(*residual)
    expected = set()
    for clip, source in data["inputs"].items():
        _hashes(source["burst"], source["archive"], source["mask"])
        counts = source["windows"]
        if (
            source["frames"] < 32
            or source["initial"] not in range(4)
            or len(counts) != (source["frames"] - 24) // 4 + 1
            or min(counts) < 0
            or max(counts) != source["tiles"]
            or 4 * counts.index(max(counts)) != source["at"]
        ):
            raise ValueError("selected the wrong camera interval")
        if source["tiles"] >= 16:
            if (
                source["game"] not in GAMES
                or source["original_rotation"] not in range(4)
                or source["original_locks"] not in range(25)
            ):
                raise ValueError("missing capture context")
            expected.update((clip, size) for size in SIZES)
    seen = set()
    for case in data["cases"]:
        key = (case["clip"], case["size"])
        if (
            key not in expected
            or case["source"] in seen
            or set(case["scores"]) != set(PROFILES)
        ):
            raise ValueError("duplicate, missing, unselected or unmatched replay")
        expected.remove(key)
        seen.add(case["source"])
        _hashes(
            case["source"],
            case["held"],
            case["metadata"],
            case["packets"]["npu"],
            case["packets"]["npu13"],
        )
        if not 0 <= case["repeat"] < case["copy"] <= 255:
            raise ValueError("failed repeated sample control")
        phase = data["inputs"][key[0]]["initial"]
        if case["labels"] != {mode: label_hash(phase, mode) for mode in MODES}:
            raise ValueError("unexpected replay labels for this starting phase")
        for score in case["scores"].values():
            if len(score) != len(COLUMNS) or not all(
                math.isfinite(x) and (k.endswith("_contrast") or x > 0)
                for k, x in zip(COLUMNS[:-1], score[:-1], strict=True)
            ):
                raise ValueError("invalid sample score")
            _hashes(score[-1])
    if not seen or expected:
        raise ValueError("missing camera comparison")


def pair(route, mode, base):
    if route not in ROUTES or mode not in MODES or base not in BASES:
        raise ValueError("unknown camera comparison")
    candidate = mode + "-" + route
    if base == "spatial":
        reference = "single-" + route
    elif base == "common":
        reference = mode + "-same_" + route
    elif base == "release":
        reference = mode + ("-full" if route == "gpu" else "-npu13")
    else:
        reference = mode + "-" + base
    if reference == candidate or reference not in PROFILES:
        raise ValueError("no distinct reference in this mode")
    return candidate, reference


def changes(
    data, game, size, route, mode, base="release", field="next", method="lanczos"
):
    column = COLUMNS.index(method + "_" + field)
    a, b = pair(route, mode, base)
    scores = []
    for row in data["cases"]:
        if data["inputs"][row["clip"]]["game"] != game or size not in (
            "all",
            row["size"],
        ):
            continue
        x, y = (row["scores"][tag][column] for tag in (a, b))
        scores.append((x - y) * 100 if field == "contrast" else (x / y - 1) * 100)
    if not scores:
        raise ValueError("no paired observations")
    return statistics.fmean(scores), sum(v < 0 for v in scores), len(scores)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("file", type=Path, nargs="?", default=EVIDENCE / "camera-26.json")
    p.add_argument("--size", choices=("all", *SIZES), default="all")
    p.add_argument("--base", choices=BASES, default="release")
    p.add_argument("--method", choices=("lanczos", "bilinear"), default="lanczos")
    a = p.parse_args()
    data = json.loads(a.file.read_bytes())
    validate(data)
    print(
        "game input route next% cycle% last% current% change% contrast_pp lower_next/pairs"
    )
    for game in GAMES:
        for mode in MODES:
            if (mode == "single" and a.base == "spatial") or (
                mode == "jitter" and a.base == "fsr"
            ):
                continue
            for route in ROUTES:
                if route == a.base:
                    continue
                scores = [
                    changes(data, game, a.size, route, mode, a.base, k, a.method)
                    for k in MEASURES
                ]
                print(
                    game,
                    mode,
                    route,
                    *(f"{v:+.2f}" for v, _, _ in scores),
                    f"{scores[0][1]}/{scores[0][2]}",
                )


if __name__ == "__main__":
    main()
