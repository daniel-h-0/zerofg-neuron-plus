"""Summarize completed paired runs. Every row is a wall-clock observation."""
import csv
import io
import math
from pathlib import Path
import re
import sys


def summarize(path):
    text = path.read_text()
    marks = re.findall(r"^PASS pairs=(\d+)$", text, re.M)
    if len(marks) != 1 or "FAIL:" in text:
        raise ValueError(f"incomplete run: {path}")
    lines = [x for x in text.splitlines() if re.match("^[0-9]+,", x)]
    fields = "i,execute_us,unfold_us,fg_ms,service_ms,prepare_ms,loop_ms".split(",")
    rows = list(csv.reader(io.StringIO("\n".join(lines))))
    if len(rows) != int(marks[0]) or not rows or any(
            len(r) != len(fields) or int(r[0]) != i or
            any(not math.isfinite(float(x)) or float(x) < 0 for x in r[1:])
            for i, r in enumerate(rows)):
        raise ValueError(f"missing or malformed samples: {path}")
    data = {k: sorted(float(r[i]) / (1000 if k.endswith("_us") else 1) for r in rows)
            for i, k in enumerate(fields) if i}
    stats = {"pairs": len(rows)}
    for k, a in data.items():
        for q in (50, 90, 95, 99):
            stats[f"{k.split('_')[0]}{q}"] = round(a[math.ceil(q * len(rows) / 100) - 1], 4)
    for name in ("service", "loop"):
        stats[f"{name}_late"] = sum(ms > 1000 / 60 for ms in data[f"{name}_ms"])
    # The generator processes pair (i+8, i+9) after eight warm-up pairs.
    # Keep the wrap costs in the headline statistics.
    marker = re.search(r"^both open .* frames=(\d+)$", text, re.M)
    if marker:
        frames = int(marker[1])
        if not 4 <= frames <= 32:
            raise ValueError("invalid source count")
        wraps = [r for i, r in enumerate(rows) if (i + 9) % frames == 0]
        stats["wraps"] = len(wraps)
        stats["wrap_late"] = sum(float(r[-1]) > 1000 / 60 for r in wraps)
    return stats


if __name__ == "__main__":
    columns = "pairs execute50 unfold50 fg50 service50 service95 service99 service_late prepare50 loop50 loop95 loop_late".split()
    columns += ["wraps", "wrap_late"]
    print("run", *columns, sep=",")
    for run in sys.argv[1:]:
        path = Path(run)
        for log in sorted([*path.glob("*.log"), *path.glob("[13]-?-??.txt")]):
            s = summarize(log)
            print(log.parent.name + "/" + log.stem, *(s.get(k, "") for k in columns), sep=",")
