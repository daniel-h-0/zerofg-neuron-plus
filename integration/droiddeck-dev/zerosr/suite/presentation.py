"""Audit overlapping SurfaceFlinger --latency snapshots of one DroidDeck game layer."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import re
import struct
from statistics import fmean


def timeline(text):
    """Return actual presentations in ns, rejecting gaps in ring coverage."""
    names = re.findall(r"^NAME (.+)$", text, re.M)
    if len(names) != 1 or not re.fullmatch(r"droiddeck_wayland_game#\d+", names[0]):
        raise ValueError("expected one game layer")
    parts = re.split(r"^END$", text, flags=re.M)
    if len(parts) != 2:
        raise ValueError("missing or ambiguous end of capture")
    snapshots = re.split(r"^MARK ", parts[0], flags=re.M)[1:]
    if len(snapshots) < 2:
        raise ValueError("need overlapping snapshots")
    previous = set()
    initial_end = None
    merged = set()
    period = None
    for index, block in enumerate(snapshots, 1):
        lines = block.strip().splitlines()
        if len(lines) < 3 or lines[0] != str(index):
            raise ValueError("missing snapshot")
        current = int(lines[1])
        if current <= 0 or period not in (None, current):
            raise ValueError("invalid or changing display period")
        period = current
        batch = set()
        for line in lines[2:]:
            _, actual, _ = map(int, line.split())
            if actual in (0, 2**63 - 1):
                continue
            if not 0 < actual < 2**63 - 1:
                raise ValueError("invalid present timestamp")
            batch.add(actual)
        if not batch or (previous and not batch.intersection(previous)):
            raise ValueError("no overlap between consecutive latency rings")
        if index == 1:
            initial_end = max(batch)
        if previous and max(batch) < max(previous):
            raise ValueError("clock reversal")
        merged.update(batch)
        previous = batch
    if len(merged) < 2 or max(merged) == initial_end:
        raise ValueError("no evidence of a progressing display")
    return period, sorted(merged), parts[1]


def worker(lines, start_ms, stop_ms):
    """Keep only complete 60-output queue batches inside the display window."""
    rows = []
    counts = ("gen", "matched", "locked", "adj", "paired")
    means = ("wait", "fence", "sr", "fg", "delivery")
    for line in lines.splitlines():
        if "LIVE t=" not in line:
            continue
        fields = line.split("LIVE ", 1)[1].split()
        values = dict(field.split("=") for field in fields)
        if len(values) != len(fields) or set(values) != set(counts + means + ("t", "span", "age", "gap")):
            raise ValueError("unrecognized worker record")
        row = {k: int(v) if k in counts else float(v) for k, v in values.items()}
        if (any(not math.isfinite(v) or v < 0 for v in row.values()) or
                any(row[k] > 60 for k in counts) or
                max(row[k] for k in ("matched", "locked", "adj")) > row["paired"] or
                row["span"] <= 0):
            raise ValueError("invalid worker counters")
        if row["t"] - row["span"] < start_ms or row["t"] > stop_ms:
            continue
        if rows and row["t"] - row["span"] < rows[-1]["t"]:
            raise ValueError("out-of-order or duplicate worker batch")
        rows.append(row)
    if not rows:
        return None
    totals = {k: sum(r[k] for r in rows) for k in counts}
    age = sum(r["paired"] * r["age"] for r in rows)
    return {"real_outputs": 60 * len(rows), **totals,
            "mean_ms": {k: round(fmean(r[k] for r in rows), 3) for k in means},
            "mean_paired_age_ms": round(age / totals["paired"], 3) if totals["paired"] else None}


def ledger_format(buf):
    """Match the layer's jitter_ledger_format before reading the source clock."""
    version, flags = struct.unpack_from("<II", buf, 8)
    high = flags >> 8
    if version == 1:
        return not high
    tags, = struct.unpack_from("<I", buf, 380)
    if version != 2 or not high or not flags & 1 or not tags & (1 << 31) or not tags & 0x3f000000:
        return False
    return not any(high >> i & 7 and tags >> i & 7 for i in range(0, 24, 3))


def source_window(text, stamps):
    """Compare Vulkan present calls and displayed buffers over the same interval.

    The two v1 snapshots bracket the timed polls, excluding the first
    SurfaceFlinger ring's prehistory. A later receipt may extend the file.
    """
    records = re.findall(r"^SOURCE (.*)$", text, re.M)
    if not records:
        return None, stamps
    if len(records) != 2:
        raise ValueError("expected two source samples")

    def decode(record):
        if not re.fullmatch(r"[0-9a-fA-F]{768}", record):
            raise ValueError("invalid source ledger length or format")
        buf = bytes.fromhex(record)
        seq, magic = struct.unpack_from("<II", buf)
        if (not seq or seq & 1 or seq != struct.unpack_from("<I", buf, 376)[0] or
                magic != 0x544A4954 or not ledger_format(buf)):
            raise ValueError("invalid source ledger header or sequence")
        w, h, pid, _, head = struct.unpack_from("<IIIIQ", buf, 32)
        frame, ns = struct.unpack_from("<QQ", buf, 56 + 40 * (head % 8))
        if not all((w, h, pid, ns)) or frame != head:
            raise ValueError("invalid source slot")
        return (w, h, pid), seq, frame, ns

    ident, seq, frame, start = decode(records[0])
    other, end_seq, last, end = decode(records[1])
    if ident != other or last <= frame or end <= start or end_seq - seq != 2 * (last - frame):
        raise ValueError("source changed, stalled or reset")
    shared = [ns for ns in stamps if start <= ns <= end]
    if (len(shared) < 2 or start < stamps[0] or stamps[-1] - end > 250_000_000 or
            shared[0] - start > 250_000_000 or end - shared[-1] > 250_000_000):
        raise ValueError("source ledger outside display window")
    return {"width": ident[0], "height": ident[1],
            "source_intervals": last - frame, "seconds": round((end - start) / 1e9, 6),
            "source_per_second": round(1e9 * (last - frame) / (end - start), 3)}, shared


def summarize(text):
    period, stamps, tail = timeline(text)
    source, stamps = source_window(text, stamps)
    gaps = [b - a for a, b in zip(stamps, stamps[1:])]
    ticks = Counter((gap + period // 2) // period for gap in gaps)
    if 0 in ticks:
        raise ValueError("sub-refresh presentation interval")
    return {**({"source": source} if source else {}), "period_ns": period, "presents": len(stamps),
            "seconds": round(sum(gaps) / 1e9, 4),
            "presents_per_second": round(1e9 * len(gaps) / sum(gaps), 3),
            "intervals_in_refreshes": dict(sorted(ticks.items())),
            "longest_ms": round(max(gaps) / 1e6, 3),
            "worker": worker(tail, stamps[0] / 1e6, stamps[-1] / 1e6)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    print(json.dumps(summarize(parser.parse_args().trace.read_text(encoding="utf-8")), indent=2))
