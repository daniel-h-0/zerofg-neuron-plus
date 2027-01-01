"""Stage the Kestrel compositor or a controlled ablation for offline replay.

The native trial is the combined build. Both ablations keep its optical
estimator, phase logic, Wren residual and low-range correction intact.
"""

import argparse
import hashlib
import json
import tempfile
from pathlib import Path

import kestrel_angle as angle
import kestrel_clock as clock
import kestrel_core as core
import kestrel_display as display
import kestrel_layout as layout
import kestrel_probe as probe
import kestrel_window as window

RECORD = Path(__file__).with_suffix(".json")
VARIANTS = ("kestrel", "no-network", "no-retention")


def fit_digest():
    raw = (
        json.dumps(
            [
                probe.profile()["fit"],
                angle.profile()["weights"],
                angle.band_profile()["weights"],
            ],
            sort_keys=True,
            allow_nan=False,
        )
        + "\n"
    )
    return hashlib.sha256(raw.encode()).hexdigest()


def profile(variant="kestrel"):
    obj = json.loads(RECORD.read_bytes())
    if (
        variant not in VARIANTS
        or set(obj) != {"fit", *VARIANTS}
        or obj["fit"] != fit_digest()
    ):
        raise ValueError("unknown Kestrel experiment or changed training fit")
    return obj[variant]


def compose(variant="kestrel"):
    if variant not in VARIANTS:
        raise ValueError("unknown Kestrel variant")
    files = core.lark.sources(core.lark.profile())
    clock.compose(files)
    window.compose(files)
    display.compose(
        files,
        probe.profile()["fit"],
        angle.profile()["weights"],
        scale=angle.band_profile()["weights"],
        network=variant != "no-network",
        history=variant != "no-retention",
    )
    return files


def sources(record, variant="kestrel"):
    files = compose(variant)
    if core.v.r.pins(files) != record["source"]:
        raise ValueError("changed Kestrel replay sources")
    return files


def build(trial, tools, files):
    core.lark.flint.beam.stage(trial, tools)
    folder = trial / "compositor"
    hashes = core.v.compile_files("kestrel", folder, tools, files)
    hashes["tally"] = layout.compile_tally(folder, tools)
    return hashes


def stage(output, tools, variant="kestrel"):
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    record = profile(variant)
    files = sources(record, variant)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        trial = Path(tmp) / "trial"
        hashes = build(trial, tools, files)
        if hashes != record["shaders"]:
            raise ValueError("changed Kestrel shaders")
        trial.rename(output)
    return hashes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tools", type=Path, required=True)
    parser.add_argument("--variant", choices=VARIANTS, default="kestrel")
    args = parser.parse_args()
    print(json.dumps(stage(args.output, args.tools, args.variant), sort_keys=True))
