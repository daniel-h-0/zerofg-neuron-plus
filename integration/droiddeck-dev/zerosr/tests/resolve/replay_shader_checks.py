"""Bind the recorded fade and missed-response replays to their exact shader variants."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

ZERO = Path(__file__).resolve().parents[2]
FILES = ZERO / "measurements/evidence/temporal"
HEADER = "zsr_missed_frag.h"


def stock(text):
    """Recover the unextended branches and preserve their original line endings."""
    return re.sub(rb"#ifdef JSR_POST\n(.*?\n)#endif\n",
                  lambda m: m[1].partition(b"#else\n")[2], text, flags=re.S)


def unshifted(text):
    """Undo just the two additions to the push block and the pixel coordinate."""
    for change in (b" highp vec2 shift;", b" + pc.shift"):
        if text.count(change) != 1:
            raise ValueError("startup shift changed")
        text = text.replace(change, b"")
    return text


def digest(data):
    return sha256(data).hexdigest()


def record(folder, tools=None):
    half = (folder / "jsr_acc_half.frag").read_bytes()
    base = (folder / "zsr_out.frag").read_bytes()
    cell = (folder / "zsr_cell.glsl").read_bytes()
    missed = json.loads((FILES / "missed-26.json").read_bytes())["files"][HEADER]
    points = json.loads((FILES / "extinction-27.json").read_bytes())["files"]
    stock_src = stock(half)
    if (digest(stock_src) != points["shader"] or
            digest((folder / "jsr_acc_half_frag.h").read_bytes()) != points["header"]):
        raise ValueError("history branch no longer matches the fade study")
    prior = unshifted(base)
    current = digest((folder / HEADER).read_bytes())
    if tools:
        from check import header
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "zsr_cell.glsl").write_bytes(cell)
            for data, expected in ((prior, missed), (base, current)):
                frag = root / "zsr_out.frag"
                frag.write_bytes(data)
                out = root / "missed.spv"
                subprocess.run([tools / "glslc", "-O", "-DZSR_MISSED=1", frag, "-o", out], check=True)
                subprocess.run([tools / "spirv-val", "--target-env", "vulkan1.0", out], check=True)
                if digest(header("zsr_missed.frag", out.read_bytes()).encode()) != expected:
                    raise ValueError("recompiled missed-response header differs")
    return dict(missed_before=missed, missed_after=current, unshifted=digest(prior),
                source=digest(base), cell=digest(cell), history=points["header"],
                stock_source=digest(stock_src))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tools", type=Path, required=True, help="NDK shader-tools directory")
    args = parser.parse_args()
    print(json.dumps(record(ZERO / "compositor", args.tools), indent=2))
