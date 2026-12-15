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
    args = parser.parse_args()
    result = pack(Path(__file__).resolve().parent)
    with args.output.open("x", encoding="utf-8", newline="\n") as output:
        output.write(result)
