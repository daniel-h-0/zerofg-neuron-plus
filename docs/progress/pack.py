"""Pack a comparison and its local images or measurements into one offline file."""

import argparse
import base64
import json
import re
from pathlib import Path


def pack(root):
    html = (root / "index.html").read_text(encoding="utf-8")
    measurements = json.loads((root / "measurements.json").read_text(encoding="utf-8"))
    for entry in measurements["crops"]:
        for name in entry["files"]:
            if Path(name).name != name or not name.endswith(".png"):
                raise ValueError(f"Expected a local PNG, got {name}")
            token = json.dumps(name)
            if html.count(token) != 1:
                raise ValueError(f"Expected one occurrence of {name}")
            payload = base64.b64encode((root / name).read_bytes()).decode("ascii")
            html = html.replace(token, json.dumps("data:image/png;base64," + payload))
    return html


def pack_reference(root):
    page = (root / "report.html").read_text(encoding="utf-8")
    data = (root / "f1.csv").read_text(encoding="utf-8")
    # This report has a fixed schedule. Keep the inline payload plain and inert.
    token = "__REFERENCE_CSV__"
    if page.count(token) != 1 or not re.fullmatch(r"[a-z0-9_,\n]+", data):
        raise ValueError("Unexpected F1 template or table")
    lines = data.splitlines()
    if len(lines) != 177 or any(len(row.split(",")) != 25 for row in lines):
        raise ValueError("Incomplete F1 table")
    return page.replace(token, data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="New .html file to create")
    views = parser.add_mutually_exclusive_group()
    views.add_argument("--grid", action="store_true", help="pack the 32-pixel patch comparison")
    views.add_argument("--seams", action="store_true", help="pack modes 65 and 66")
    views.add_argument("--turns", action="store_true", help="pack modes 66 to 68 and midpoint baselines")
    views.add_argument("--clock", action="store_true", help="pack mode 69 with real-pair durations")
    views.add_argument("--reference", action="store_true", help="pack the F1 cadence report")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent
    if args.grid:
        root = root / "grid"
    elif args.seams:
        root = root / "seams"
    elif args.turns:
        root = root / "turns"
    elif args.clock:
        root = root / "clock"
    result = pack_reference(root / "reference") if args.reference else pack(root)
    with args.output.open("x", encoding="utf-8", newline="\n") as output:
        output.write(result)
