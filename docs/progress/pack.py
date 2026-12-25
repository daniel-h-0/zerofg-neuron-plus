"""Pack a comparison and its local images or measurements into one offline file."""

import argparse
import base64
import json
import re
from pathlib import Path


# What each page reads from its measurements.json. The pages keep a copy, because
# a browser does not let a page opened from a folder fetch a file beside it.
FIELDS = {
    "grid": ("key", "scene", "selection", "route", "frame", "x", "y", "left", "top",
             "files", "sums", "frame_abs", "changed_pixels"),
    "seams": ("frame", "x", "y", "files", "mae", "point", "rgb"),
    "turns": ("key", "title", "note", "frame", "x", "y", "labels", "files", "sums", "frame_sums"),
    "clock": ("key", "title", "frame", "x", "y", "labels", "files", "sums", "frame_sums",
              "inputs", "pair", "intervals", "active"),
}


def update(root):
    """Return the page with its generated data taken from measurements.json."""
    html = (root / "index.html").read_text(encoding="utf-8")
    if root.name not in FIELDS:
        return html
    data = json.loads((root / "measurements.json").read_text(encoding="utf-8"))

    def row(entry, fields):
        return json.dumps({k: entry[k] for k in fields}, ensure_ascii=False, separators=(",", ":"))

    text = "const crops=[\n" + ",\n".join(row(c, FIELDS[root.name]) for c in data["crops"]) + "\n];\n"
    if root.name == "grid":
        fields = ("mode", "rgb", "temporal_rms", "grid_rms")
        text += "const scores={\n" + ",\n".join(
            f"{json.dumps(k)}:[" + ",\n".join(row(r, fields) for r in v["results"]) + "]"
            for k, v in data["scores"].items()) + "\n};\n"
    first, last = "// Generated from measurements.json by pack.py --update.\n", "// End of generated data.\n"
    if html.count(first) != 1 or html.count(last) != 1:
        raise ValueError(f"Expected one block of generated data in {root.name}")
    return html[:html.index(first)] + first + text + html[html.index(last):]


def pack(root):
    html = update(root)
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
    parser.add_argument("output", type=Path, nargs="?", help="New .html file to create")
    views = parser.add_mutually_exclusive_group()
    views.add_argument("--grid", action="store_true", help="pack the 32-pixel patch comparison")
    views.add_argument("--seams", action="store_true", help="pack modes 65 and 66")
    views.add_argument("--turns", action="store_true", help="pack modes 66 to 68 and midpoint baselines")
    views.add_argument("--clock", action="store_true", help="pack mode 69 with real-pair durations")
    views.add_argument("--reference", action="store_true", help="pack the F1 cadence report")
    views.add_argument("--update", action="store_true",
                       help="write the numbers of measurements.json into the pages of this folder again")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent
    if args.update == bool(args.output):
        parser.error("give an output file, or --update without one")
    if args.update:
        for name in FIELDS:
            page = update(root / name)
            (root / name / "index.html").write_text(page, encoding="utf-8", newline="\n")
        raise SystemExit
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
