"""Pack the local comparison and its original PNGs into one offline file."""

import argparse
import base64
import json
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


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="New .html file to create")
    views = parser.add_mutually_exclusive_group()
    views.add_argument("--grid", action="store_true", help="pack the 32-pixel patch comparison")
    views.add_argument("--seams", action="store_true", help="pack modes 65 and 66")
    views.add_argument("--turns", action="store_true", help="pack modes 66 to 68 and midpoint baselines")
    views.add_argument("--clock", action="store_true", help="pack mode 69 with real-pair durations")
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
    result = pack(root)
    with args.output.open("x", encoding="utf-8", newline="\n") as output:
        output.write(result)
