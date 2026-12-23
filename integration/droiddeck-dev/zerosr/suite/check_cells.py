"""Compare a saved HTP image replay with a matching -DirectCells replay.

Verify payloads, alignment, driver and coverage. Report differences in retained
frames by hash without copying any input or output pixels into the receipt.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
from statistics import median

from turnip_metrics import summarize


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as file:
        while chunk := file.read(1024 * 1024):
            sha.update(chunk)
    return sha.hexdigest()


def driver(root):
    # Keep only the Turnip release string and binary digest.
    line = (root / "driver.txt").read_text(encoding="utf8").strip()
    match = re.fullmatch(r".*/DD-Turnip_v(\d+\.\d+\.\d+(?:-thor)?)/libvulkan_freedreno\.so ([a-f0-9]{64})", line)
    if not match:
        raise ValueError("expected one hashed DD-Turnip driver")
    return match.groups()


def payload(root, size, count, profiles):
    folder = (root / "payload").resolve()
    stamps = {}
    for line in (folder / "sums").read_text(encoding="utf8").splitlines():
        sha, name = line.split("  ", 1)
        if (name in stamps or not re.fullmatch(r"[a-zA-Z0-9_+./-]+", name)
                or any(part in ("", ".", "..") for part in name.split("/"))):
            raise ValueError("invalid or repeated payload name")
        path = (folder / name).resolve()
        if not path.is_relative_to(folder) or digest(path) != sha:
            raise ValueError("changed payload")
        stamps[name] = sha
    if "turnip_replay" not in stamps:
        raise ValueError("missing replay binary")
    replay = stamps.pop("turnip_replay")
    model = "zerosr15" if size == "1280x720" else "zerosr20"
    required = {"npu_sr/zsr_npud", f"npu_sr/ctx/{model}_opt3.ctx"}
    required.update(name + ".conf" for name in profiles)
    if any(name.startswith("npu") for name in profiles):
        required.update(("neuron_fg/owner1080", "neuron_fg/1080/libresident_skel.so"))
    inputs = {f"in_{i:02d}.rgba" for i in range(count)}
    width, height = map(int, size.split("x"))
    if (not required.issubset(stamps) or inputs != {k for k in stamps if k.endswith(".rgba")}
            or any((folder / f).stat().st_size != width * height * 4 for f in inputs)):
        raise ValueError("wrong or missing input, model, configuration or worker")
    common = "".join(f"{sha}  {name}\n" for name, sha in sorted(stamps.items()))
    # The F1 window receipt hashes the first 32 individual SHA-256 hex strings in order.
    first = "".join(stamps[f"in_{i:02d}.rgba"] for i in range(min(count, 32)))
    return replay, hashlib.sha256(common.encode("ascii")).hexdigest(), hashlib.sha256(first.encode()).hexdigest()


def timing(path, direct):
    stats = summarize(path)  # also checks phase, timing sums, source IDs and coverage
    text = path.read_text(encoding="utf8")
    count = stats.get("frames", stats.get("pairs"))
    if not stats["paced"] or not stats["used"] or not stats["sample_grid"]:
        raise ValueError("requires paced HTP and a corrected sample")
    active = re.findall(r"ZeroSR direct R8 active=(\d+)", text)
    draws = re.findall(r"ZeroSR direct R8 draws=(\d+) conflicts=(\d+)", text)
    if direct:
        if (active != ["1"] or len(draws) != 1 or draws[0][1] != "0"
                or int(draws[0][0]) < stats["used"]):
            raise ValueError("direct reads unavailable, incomplete or conflicting")
    elif active or draws:
        raise ValueError("expected the image control")
    n = stats.get("sequence", 1)
    if n > 1 and stats["grid_bits"] != (1 << n) - 1:
        raise ValueError("retained window contains a missed correction")
    outputs = {}
    roles = ("real", "mid") if "pairs" in stats else ("real",)
    for role in roles:
        raw = path.with_name(f"{stats['profile']}-{role}.rgba")
        if raw.stat().st_size != n * 1920 * 1080 * 4:
            raise ValueError("incomplete output")
        outputs[role] = digest(raw)
    rows = [line.split(",") for line in text.splitlines() if re.match(r"^\d+,", line)]
    times = {name: round(median(float(r[i]) for r in rows), 5)
             for i, name in ((2, "worker"), (3, "output"), (4, "total"))}
    times.update(used=stats["used"], due95=stats["due95"])
    if direct:
        times.update(draws_including_warmup=int(draws[0][0]), conflicts=0)
    key = (stats["driver"], stats["input_size"], stats["inputs"], count, n,
           stats["profile"], stats["temporal_detail"])
    return key, times, outputs


def compare(image, cells):
    version, binary = driver(image)
    if (version, binary) != driver(cells):
        raise ValueError("driver mismatch")
    profiles = sorted(p.stem for p in image.glob("*.log"))
    if (not profiles or profiles != sorted(p.stem for p in cells.glob("*.log"))
            or any(not re.fullmatch(r"(?:sr)?npu60j?", p) for p in profiles)):
        raise ValueError("expected matching HTP replay profiles")
    cases = {}
    geometry = None
    for profile in profiles:
        a, before, base = timing(image / (profile + ".log"), False)
        b, after, direct = timing(cells / (profile + ".log"), True)
        if a != b or a[5] != profile or (geometry and geometry != a[:5]):
            raise ValueError("mismatched geometry, profile, sample count or driver build")
        geometry = a[:5]
        row = dict(temporal_detail=a[6], image=before, cells=after, equal=base == direct,
                   image_sha256=base)
        if base != direct:
            row.update(cells_sha256=direct)
        cases[profile] = row
    _, size, inputs, samples, retained = geometry
    control, expected, first = payload(image, size, inputs, profiles)
    trial, actual, second = payload(cells, size, inputs, profiles)
    if control == trial or expected != actual or first != second:
        raise ValueError("requires two renderer builds with identical inputs and workers")
    return dict(driver=version, driver_sha256=binary, input_size=size, inputs=inputs,
                measured=samples, retained_per_role=retained, common_sha256=expected,
                first_inputs_sha256=first,
                image_replay_sha256=control, cells_replay_sha256=trial, profiles=cases)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="completed ordinary replay directory")
    parser.add_argument("cells", type=Path, help="matching -DirectCells replay directory")
    parser.add_argument("--verify", type=Path, help="match these saved receipts against an existing comparison")
    args = parser.parse_args()
    result = compare(args.image, args.cells)
    if args.verify and result not in json.loads(args.verify.read_text(encoding="utf8"))["comparisons"]:
        parser.error("measurements differ from the supplied evidence")
    print(json.dumps(result, indent=2))
