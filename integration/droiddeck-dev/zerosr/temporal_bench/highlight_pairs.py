"""Check the highlight replays against the R3 and sparse phase archives."""

import argparse
import hashlib
import json
from pathlib import Path

import lighting_pairs as lights
import numpy as np
import phase_trace
import slow_surface as slow
import surface_follow as follow
import surface_pairs
import surface_tiles as tiles
from recording_pairs import _hashes
from surface_pairs import nonnegative

MODELS = ("full", "gpu-before", "npu-before", "gpu-new", "npu-new")
AUTOMATIC = ("before", "unguarded", "after")


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def check_slow(data, placement, before):
    """Check all inputs before grouping by motion class or development split."""
    tests = data["slow"]
    names = {
        f"{seed}-{w}x{h}": seed for seed, sizes in slow.CASES.items() for w, h in sizes
    }
    chains = {
        "full": placement["files"]["full_jitter"],
        "before": before["systems"]["sparse"]["executable"],
        "new": data["files"]["chain"],
    }
    if set(tests) != set(MODELS) or len(set(chains.values())) != 3:
        raise ValueError("missing or repeated build")
    sources, references, packets = {}, {}, {}
    for arm, trial in tests.items():
        worker = placement["files"]["worker"] if arm.startswith("npu") else None
        if (
            trial["chain"] != chains[arm.split("-")[-1]]
            or trial["worker"] != worker
            or trial["labels"] != digest(slow.LABELS.encode())
            or trial["fields"] != list(slow.FIELDS)
            or trial["regions"] != list(slow.REGIONS)
            or trial["cases"].keys() != names.keys()
        ):
            raise ValueError("wrong slow motion setup")
        for name, case in trial["cases"].items():
            _hashes(case["source"], case["reference"], case["output"])
            if worker:
                _hashes(case["packet"])
                packets.setdefault(name, case["packet"])
            if (
                case["source"] != sources.setdefault(name, case["source"])
                or case["reference"]
                != references.setdefault(names[name], case["reference"])
                or case["packet"] != (packets[name] if worker else None)
                or len(case["metrics"]) != len(slow.REGIONS)
            ):
                raise ValueError("unpaired slow motion case")
            for cell in case["metrics"]:
                nonnegative(cell, len(slow.FIELDS))
    for mapping in (sources, packets, references):
        if len(set(mapping.values())) != len(mapping):
            raise ValueError("repeated slow motion input")


def check_phases(data, previous):

    small = data["small"]
    cases = {str(i): c for i, c in enumerate(previous["small"]) if "target" in c}
    if cases.keys() != small.keys():
        raise ValueError("sparse scene missing")
    for i, (output, metrics) in small.items():
        _hashes(output)
        ref, old = cases[i]["scores"]["sparse"]
        if len(metrics) != len(old) or (output == ref and metrics != old):
            raise ValueError("invalid sparse lighting scores")
        for region in metrics:
            nonnegative(region, len(slow.FIELDS))
    pairs = data["automatic"]
    if set(pairs) != {c["clip"] for c in previous["panels"]}:
        raise ValueError("wrong set of automatic replays")
    for original in previous["panels"]:
        sample = pairs[original["clip"]]
        _hashes(sample["maps"])
        for arm in ("gpu", "npu_reference"):
            rows = sample[arm]
            if set(rows) != set(AUTOMATIC):
                raise ValueError("missing camera control")
            labels = original["votes"]["sparse"]
            seen = {}
            for route, (output, votes, scores) in rows.items():
                _hashes(output)
                nonnegative(scores, 4)
                if len(votes) != len(labels) or not set(votes) <= set("0123"):
                    raise ValueError("invalid phase sequence")
                if route != "unguarded" and votes != labels:
                    raise ValueError("automatic phases changed")
                if scores != seen.setdefault(output, scores):
                    raise ValueError("different scores for identical output")


def check_locations(data, previous):
    runs = data["local"]["sizes"]
    if runs.keys() != previous["sizes"].keys():
        raise ValueError("different gallery sizes")
    for size, result in runs.items():
        parent = previous["sizes"][size]
        report = result["surface"]
        spots = result["worst_before"]
        if report.keys() != parent.keys() or set(spots) != {
            k for k in parent if k.startswith("surround-")
        }:
            raise ValueError("missing gallery regions")
        for key, comparison in report.items():
            prior = parent[key]
            if (
                comparison["count"] != prior["count"]
                or comparison["clips"] != prior["clips"]
            ):
                raise ValueError("different selection")
            for arm in follow.ROUTES:
                name = arm + "/jitter-full"
                old = prior["pairs"][name]
                pair = comparison["pairs"][name]
                change = comparison["pairs"][arm + "/" + arm]
                if pair["rms"][0] != old["rms"][0] or change["rms"] != [
                    old["rms"][1],
                    pair["rms"][1],
                ]:
                    raise ValueError("mismatched controls")
                for row in (pair, change):
                    nonnegative(row["rms"], 2)
                    nonnegative([row[k] for k in ("lower", "equal", "higher")], 3)
                    if (
                        row["lower"] + row["equal"] + row["higher"] != prior["count"]
                        or not 0 <= row["over_0.25"] <= row["over_0.1"] <= row["higher"]
                    ):
                        raise ValueError("incorrect tail count")
                if key in spots:
                    spot = spots[key][arm]
                    index = tiles.FIELDS.index(key.split("-")[-1])
                    wanted = old["largest_delta"]
                    for k in ("jitter-full", arm, "after-" + arm):
                        nonnegative(spot["metrics"][k], len(tiles.FIELDS))
                    if (
                        spot["clip"] != wanted["clip"]
                        or spot["xy"] != wanted["xy"]
                        or [spot["metrics"][k][index] for k in ("jitter-full", arm)]
                        != wanted["rms"]
                    ):
                        raise ValueError("different problem location")


def load(path, folder=None):
    data = json.loads(path.read_bytes())
    if folder is None:
        folder = path.parent

    def prior(name, sha):
        blob = (folder / name).read_bytes()
        if digest(blob) != sha:
            raise ValueError("unexpected parent " + name)
        return json.loads(blob)

    base = prior("placement-26.json", data["placement"])
    before = prior("sparse-26.json", data["sparse"])
    original = prior("surface-local-27.json", data["local"]["baseline"])
    if (
        before["parent"] != data["placement"]
        or original["placement"] != data["placement"]
    ):
        raise ValueError("different R3 parents")
    _hashes(*data["unguarded"].values())
    if data["unguarded"]["chain"] in {
        data["files"]["chain"],
        before["systems"]["sparse"]["executable"],
    }:
        raise ValueError("repeated development control")
    lights.checked(data, base, revision="r5")
    check_slow(data, base, before)
    phase_trace.audit_data(data, folder)
    check_phases(data, before)
    check_local(data, base, original)
    return data


def check_local(data, base, original):
    """Verify both reported patches and every cohort against the same inputs."""
    entries = data["local"]
    _hashes(entries["media"])
    for old, new in zip(base["regions"], entries["regions"], strict=True):
        if any(old[k] != new[k] for k in ("clip", "size", "box")) or set(
            new["scores"]
        ) != set(follow.ROUTES):
            raise ValueError("different reported patches")
        for row in new["scores"].values():
            nonnegative(row, 6)
    check_locations(data, original)


def recording_scores(archive, placement, controls, arm):
    """Keep input geometry paired for both the history and single-frame tests."""
    names = []
    rows = {k: [] for k in ("single", "full_single", "full_jitter", "r3", "trial")}
    changes = archive["replays"]["recorded"]["changes"]
    offset = ("gpu", "npu").index(arm)
    for i, item in enumerate(placement["recorded"]):
        key = item["clip"], item["size"]
        names.append(key)
        full = controls[key]
        for mode, trial, lab in (
            ("raw", "single", "full_single"),
            ("rgss", "r3", "full_jitter"),
        ):
            for name, values in (
                (trial, item[mode]["scores"][arm]),
                (lab, full[mode]["full"][0]),
            ):
                rows[name].append([values[j] for j in (0, 1, 2, 5)])
        change = changes.get(str(2 * i + offset))
        rows["trial"].append(change[:-1] if change else rows["r3"][-1])
    return names, {k: np.asarray(v) for k, v in rows.items()}


def recordings(data, folder):
    print("Resampled recordings. Percent per pair, then mean across sizes and clips.")
    print("Image / change / motion / aligned detail. First three are errors.")
    parent, controls, _ = surface_pairs.load(folder / "placement-26.json", folder)
    for arm in ("gpu", "npu"):
        names, rows = recording_scores(data, parent, controls, arm)
        for trial, ref in (
            ("single", "full_single"),
            ("trial", "full_jitter"),
            ("trial", "r3"),
            ("trial", "single"),
        ):
            change = 100 * (rows[trial] / rows[ref] - 1)
            worst = int(np.argmax(change[:, 0]))
            print(
                arm,
                trial,
                "vs",
                ref,
                "mean",
                change.mean(0).round(4),
                "image wins",
                (change[:, 0] < 0).sum(),
                "of",
                len(names),
                "worst image pair",
                *names[worst],
                change[worst].round(4),
            )


def summarize(data):
    for name, trial in data["replays"].items():
        print(name, len(trial["changes"]), "changed from R3 of", lights.COUNTS[name])
    for subset, seeds in [("all", tuple(slow.CASES)), ("last", (1731, 1497))]:
        print(subset, "region", *MODELS)
        for i, region in enumerate(slow.REGIONS):

            def error(key, i=i, seeds=seeds):
                cases = data["slow"][key]["cases"]
                return np.mean(
                    [
                        v["metrics"][i][:2]
                        for k, v in cases.items()
                        if int(k.split("-")[0]) in seeds
                    ],
                    axis=0,
                )

            print(region, *("/".join(f"{x:.4f}" for x in error(m)) for m in MODELS))
    for size in ("852x480", "640x360"):
        for arm in ("gpu", "npu_reference"):
            runs = [v[arm] for k, v in data["automatic"].items() if k.endswith(size)]
            for test in AUTOMATIC[1:]:
                a, b = [np.array([r[t][2] for r in runs]) for t in ("before", test)]
                delta = 100 * (b[:, :3] / a[:, :3] - 1)
                print(
                    size,
                    arm,
                    test,
                    "mean %",
                    delta.mean(0).round(4),
                    "max %",
                    delta.max(0).round(4),
                )


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("path", type=Path)
    path = p.parse_args().path
    archive = load(path)
    summarize(archive)
    recordings(archive, path.parent)
