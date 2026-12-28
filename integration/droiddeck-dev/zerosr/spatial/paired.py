"""Compare a pair of routes on the same clips, always separating recorded and rendered data.

Each row is an unweighted mean of within-clip changes. Image and motion
are percentage changes in RMS error, detail is a percentage-point change
in aligned contrast. Device data also includes absolute changes in local
SSIM and chroma RMS. Recorded clips use successive screen-space errors.
The renders use motion-compensated error and a different detail measure.
"""

import argparse
import json
import math
import re
import statistics
from pathlib import Path

DIRECT = {"rgss": "raw", "mixed": "aa"}
LABEL = {"raw": "single", "aa": "single+AA", "rgss": "jitter", "mixed": "jitter+AA"}
ROUTES = ("gpu", "npu", "full", "lite", "npu13", "fsr")
CONTROLS = ("isolated_full", "isolated_base")
HOST_REFERENCES = (*CONTROLS, "previous")
HOST_FIELDS = ["err", "flick2", "detail", "flick", "output_sha256"]
DEVICE_FIELDS = ["err", "flick2", "detail", "ssim", "chroma_rms"]


def hashes(values):
    if not all(isinstance(v, str) and re.fullmatch("[a-f0-9]{64}", v) for v in values):
        raise ValueError("Expected SHA-256 identifiers")


def references(files):
    names = ("truth.rgba", "id.bin", "flow.bin")
    witnesses = ("instance.u32", "coverage.r8")
    if any(k in files for k in witnesses):
        names += witnesses
    hashes(files.get(k) for k in names)
    return names


def cases(samples, host):
    """Group the four sampling modes and verify the reference for self-comparisons."""
    if samples["fields"] != (HOST_FIELDS if host else DEVICE_FIELDS):
        raise ValueError("Unexpected score columns or wrong platform")
    if not samples["cases"]:
        raise ValueError("Empty run")
    video_fields = samples.get("video_fields", [])
    if video_fields and (not host or len(set(video_fields)) != len(video_fields)):
        raise ValueError("Unexpected video columns")
    groups = {}
    for row in samples["cases"]:
        key = (row["group"], row["scene"], row["seed"], row["size"])
        if host:
            if key in groups or row["group"] == "archive" or row["frames"] <= 14:
                raise ValueError(f"Invalid host series at {key}")
            references(row["reference"])
        modes = groups.setdefault(key, {})
        entries = row["tests"].items() if host else [(row["mode"], row)]
        for name, record in entries:
            if name in modes or name not in LABEL:
                raise ValueError(f"Duplicate or unknown sampling mode at {key} {name}")
            if host:
                hashes([record["source"], record["labels"]])
                n = row["frames"]
                state = (n - 7, n - 13) if name in DIRECT else (0, 0)
                if (record["locked"], record["checked"]) != state:
                    raise ValueError(f"Unexpected lock or phase count at {key} {name}")
                if "npu13" in record["results"] or "npu" in record["results"]:
                    raise ValueError(
                        "Host integer reference must be called npu_reference"
                    )
            else:
                if record["scored"] <= 0 or "npu_reference" in record["results"]:
                    raise ValueError(f"Bad device result at {key} {name}")
                hashes(
                    record["hashes"][k] for k in ("in.rgba", "labels.txt", "truth.rgba")
                )
                for values in record["audit"].values():
                    if len(values) != 3:
                        raise ValueError(
                            f"Missing image, trace or execution log at {key} {name}"
                        )
                    hashes(values)
                rejected = record.get("rejected", {})
                if set(record["audit"]) != set(record["results"]) | set(
                    rejected
                ) or any(
                    k in record["results"] or not lost or name not in DIRECT
                    for k, lost in rejected.items()
                ):
                    raise ValueError(f"Inconsistent audit at {key} {name}")
            if not record["results"]:
                raise ValueError(f"No accepted routes at {key} {name}")
            if video_fields or "video" in record:
                video = record.get("video", {})
                if video.keys() != record["results"].keys() or not video_fields:
                    raise ValueError(f"Unpaired video scores at {key} {name}")
                for scores in video.values():
                    if len(scores) != len(video_fields) or not all(
                        map(math.isfinite, scores)
                    ):
                        raise ValueError(f"Invalid video scores at {key} {name}")
            for values in record["results"].values():
                validate(values, host)
            modes[name] = record

    for key, modes in groups.items():
        if not modes:
            raise ValueError(f"Missing sampling modes at {key}")
        for a, b in DIRECT.items():
            if (a in modes) != (b in modes):
                raise ValueError(f"Missing paired input at {key} {a}")
        if not host:
            refs = set()
            for record in modes.values():
                files = record["hashes"]
                names = ("truth.rgba",) if key[0] == "archive" else references(files)
                refs.add((record["scored"], *(files[k] for k in names)))
            if len(refs) != 1:
                raise ValueError(f"Inconsistent references at {key}")
        yield key, modes


def validate(row, host):
    values = row[:-1] if host else row
    if len(row) != 5 or not all(map(math.isfinite, values)) or min(row[:2]) <= 0:
        raise ValueError("Invalid score or nonpositive RMS")
    if host:
        hashes([row[-1]])


def common_delta(trial, ref):
    return (
        100 * (trial[0] / ref[0] - 1),
        100 * (trial[1] / ref[1] - 1),
        100 * (trial[2] - ref[2]),
    )


def delta(trial, ref, host):
    validate(trial, host)
    validate(ref, host)
    change = common_delta(trial, ref)
    if not host:
        change += (trial[3] - ref[3], trial[4] - ref[4])
    return change


def names(route, control, host):
    if route not in ROUTES or control not in (
        "lab",
        "single",
        *ROUTES,
        *HOST_REFERENCES,
    ):
        raise ValueError("Unknown route")
    if control in HOST_REFERENCES and not host:
        raise ValueError("The additional controls require host readbacks")
    if host and "npu13" in (route, control):
        raise ValueError("No Lab 13 HTP scores on the host")
    if control == "lab":
        if route not in ("gpu", "npu"):
            raise ValueError("Use --against single to compare a Lab 13 route to itself")
        control = "npu13" if route == "npu" and not host else "full"
    if control == "single":
        control = route

    def label(name):
        return "npu_reference" if host and name == "npu" else name

    return label(route), label(control)


def pairs(groups, route, control, mode, *, host=False, select=None, video=False):
    if control == "single" and mode not in DIRECT:
        raise ValueError(
            "Choose a jittered sampling mode to compare with single frames"
        )
    trial_name, ref_name = names(route, control, host)
    before = DIRECT[mode] if control == "single" else mode
    for key, samples in groups:
        if mode not in samples or (select and key[0] not in select):
            continue
        trial, ref = samples[mode], samples[before]
        if ref_name in ref.get("rejected", {}) or trial_name in trial.get(
            "rejected", {}
        ):
            continue
        if trial_name not in trial["results"] or ref_name not in ref["results"]:
            # Lite and FSR are auxiliary controls measured on a subset on the device.
            if not host and any(
                n in ("lite", "fsr") and n not in r["results"]
                for n, r in [(trial_name, trial), (ref_name, ref)]
            ):
                continue
            raise ValueError(f"Missing result at {key} {mode}")
        change = delta(trial["results"][trial_name], ref["results"][ref_name], host)
        if video:
            a, b = trial["video"][trial_name], ref["video"][ref_name]
            change += tuple(x - y for x, y in zip(a, b, strict=True))
        yield key, change


def summary(rows):
    """Do not combine unrelated definitions of motion error in a single mean."""
    rows = list(rows)
    if not rows:
        return None
    if len({key[0] == "archive" for key, _ in rows}) != 1:
        raise ValueError(
            "Keep archive changes separate from motion-compensated renders"
        )
    cols = list(zip(*(row for _, row in rows), strict=True))
    return {
        "n": len(rows),
        "mean": [statistics.fmean(c) for c in cols],
        "wins": [sum(x < 0 for x in c) for c in cols[:2]],
        "worst": [max(c) for c in cols[:2]],
    }


def match_device(host, device):
    """Join only identical rendered sequences, independent of the two sets' group names.

    The uploaded and local series can have different seed prefixes. The
    content hashes, dimensions and scored interval have to agree exactly.
    A device row is never dropped from the comparison to obtain a match.
    """
    if host.get("first") != 14 or device.get("first") != 14:
        raise ValueError("Both runs must score from frame 14")
    if not host.get("output") or host["output"] != device.get("output"):
        raise ValueError("Different outputs")
    # Validate lock, phase and score fields before building the join.
    list(cases(host, True))
    index = {}
    for row in host["cases"]:
        for mode, record in row["tests"].items():
            key = (row["scene"], row["size"], mode, record["source"], record["labels"])
            if key in index:
                raise ValueError("Ambiguous host input")
            index[key] = (row["frames"] - 14, row["reference"], record)

    joined = []
    used = set()
    for identity, modes in cases(device, False):
        group, scene, _, size = identity
        if group == "archive":
            raise ValueError("Use rendered inputs for the device baseline")
        for mode, record in modes.items():
            files = record["hashes"]
            key = (scene, size, mode, files["in.rgba"], files["labels.txt"])
            if key not in index or key in used:
                raise ValueError(f"Missing or duplicate input at {identity} {mode}")
            used.add(key)
            count, reference, prediction = index[key]
            keys = references(reference)
            if count != record["scored"] or keys != references(files) or any(
                reference[k] != files[k] for k in keys
            ):
                raise ValueError(
                    f"Different scored frames or truth at {identity} {mode}"
                )
            joined.append((identity, mode, prediction["results"], record["results"]))
    return joined


def device_report(host, device, select, routes, each):
    """Keep the host estimate labelled separately from a measured device score."""
    names = {
        "gpu": ("gpu", "full"),
        "npu": ("npu_reference", "npu13"),
        "full": ("full", "full"),
    }
    joined = match_device(host, device)
    order = list(dict.fromkeys(key[0] for key, *_ in joined))
    if select and set(select) - set(order):
        raise ValueError(f"Choose from {', '.join(order)}")
    if set(routes) - names.keys():
        raise ValueError("Choose gpu, npu or full for a device baseline")
    print("host / measured device            n  image% motion%  detail   lower")
    for group in select or order:
        for mode, label in LABEL.items():
            records = [
                (key, a, b) for key, m, a, b in joined if key[0] == group and m == mode
            ]
            if not records:
                continue
            print(group, label)
            for route in routes:
                a, b = names[route]
                rows = []
                for key, test, ref in records:
                    if a not in test or b not in ref:
                        raise ValueError(f"Missing {a} or {b} at {key} {mode}")
                    rows.append((key, common_delta(test[a], ref[b])))
                stats = summary(rows)
                print(
                    f"{a + ' / ' + b:31} {len(rows):3}",
                    *(f"{v:+7.2f}" for v in stats["mean"]),
                    *(f"{v:3}" for v in stats["wins"]),
                )
                if each:
                    for (_, scene, seed, size), values in rows:
                        print(
                            f"  {scene} {seed} {size}", *(f"{x:+.4f}" for x in values)
                        )


def report(samples, host, control, select, routes, each=False):
    groups = list(cases(samples, host))
    video = samples.get("video_fields", [])
    order = list(dict.fromkeys(key[0] for key, _ in groups))
    if select and set(select) - set(order):
        raise ValueError(f"Choose from {', '.join(order)}")
    print(
        "sample     route / reference              n  image% motion%  detail"
        + ("" if host else "     SSIM colour")
        + "".join(f" {field:>8}" for field in video)
        + "     lower   worst image/motion"
    )
    for group in select or order:
        print(
            group,
            "(adjacent-frame change)" if group == "archive" else "(motion-compensated)",
        )
        for mode, sample in LABEL.items():
            if (control == "single" and mode not in DIRECT) or (
                control == "fsr" and mode in DIRECT
            ):
                continue
            for route in routes:
                if route == "fsr" and mode in DIRECT:
                    continue
                candidate, reference = names(route, control, host)
                pair = f"{candidate} / {reference}"
                if control == "single":
                    pair = f"{candidate} / single"
                rows = list(
                    pairs(
                        groups,
                        route,
                        control,
                        mode,
                        host=host,
                        select=[group],
                        video=bool(video),
                    )
                )
                stats = summary(rows)
                if not stats:
                    continue
                mean = stats["mean"]
                wins, worst = stats["wins"], stats["worst"]
                print(
                    f"{sample:10} {pair:29} {len(rows):3} {mean[0]:+7.2f} {mean[1]:+7.2f} {mean[2]:+7.2f}"
                    + ("" if host else f" {mean[3]:+.5f} {mean[4]:+.3f}")
                    + ("".join(f" {x:+8.2f}" for x in mean[3:]) if video else "")
                    + f" {wins[0]:3} {wins[1]:3} {worst[0]:+7.2f} {worst[1]:+7.2f}"
                )
                if each:
                    for (_, scene, seed, size), v in rows:
                        print(f"  {scene} {seed} {size}", *(f"{x:+.4f}" for x in v))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument(
        "--host",
        action="store_true",
        help="read the host shader and quantized reference results",
    )
    p.add_argument(
        "--against",
        choices=("lab", "single", *ROUTES, *HOST_REFERENCES),
        default="lab",
        help="lab compares each device route to its predecessor and each host route to Full",
    )
    p.add_argument("--groups", nargs="+")
    p.add_argument(
        "--device-baseline",
        type=Path,
        help="match every rendered Lab 13 device case to the same host inputs",
    )
    p.add_argument("--routes", nargs="+", choices=ROUTES, default=["gpu", "npu"])
    p.add_argument("--each", action="store_true")
    a = p.parse_args()
    data = json.loads(a.source.read_text())
    if a.device_baseline:
        if not a.host or a.against != "lab":
            p.error("--device-baseline requires --host and --against lab")
        device_report(
            data, json.loads(a.device_baseline.read_text()), a.groups, a.routes, a.each
        )
    else:
        report(data, a.host, a.against, a.groups, a.routes, a.each)
