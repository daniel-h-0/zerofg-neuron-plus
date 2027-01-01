"""Build Merlin or isolate one change to the pinned Kestrel renderer."""

import argparse
import hashlib
import json
import tempfile
from pathlib import Path

import merlin_clock
import merlin_display
import merlin_registration
import recurrent_kestrel as kestrel

RECORD = Path(__file__).with_suffix(".json")
VARIANTS = ("merlin", "clock", "display")


def fit_digest():
    return hashlib.sha256(
        json.dumps(merlin_display.weights(), sort_keys=True, allow_nan=False).encode()
    ).hexdigest()


def compose(variant="merlin"):
    if variant not in VARIANTS:
        raise ValueError("unknown Merlin experiment")
    files = kestrel.sources(kestrel.profile())
    if variant != "display":
        merlin_registration.compose(files)
        merlin_clock.compose(files)
    if variant != "clock":
        merlin_display.compose(files, merlin_display.weights())
    return files


def profile(variant="merlin"):
    doc = json.loads(RECORD.read_bytes())
    if (
        variant not in VARIANTS
        or doc.keys() != {"fit", *VARIANTS}
        or doc["fit"] != fit_digest()
    ):
        raise ValueError("unknown variant or changed Merlin projection")
    return doc[variant]


def sources(record, variant="merlin"):
    files = compose(variant)
    if kestrel.core.v.r.pins(files) != record["source"]:
        raise ValueError("changed Merlin sources")
    return files


def stage(output, tools, variant="merlin"):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile(variant)
    files = sources(record, variant)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        hashes = kestrel.build(trial, tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Merlin shaders")
        trial.rename(output)
    return hashes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tools", type=Path, required=True)
    parser.add_argument("--variant", choices=VARIANTS, default="merlin")
    args = parser.parse_args()
    print(json.dumps(stage(args.output, args.tools, args.variant), sort_keys=True))
