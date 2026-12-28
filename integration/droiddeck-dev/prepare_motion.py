"""Stage the optional shared-motion experiment beside a ZeroSR checkout."""
import argparse
from pathlib import Path
import tempfile

from prepare_engine import prepare


# The engine files look for ZeroSR where it is in the development workspace:
# ideas/neural_upscale. What that folder calls each part, and the part's name in the ZeroSR repository.
PARTS = {"motion_pair.h": "shared_motion/motion_pair.h", "neuron_pair.h": "shared_motion/neuron_pair.h",
         "neuron_motion.cpp": "shared_motion/neuron_motion.cpp", "direct15": "networks", "vulkan": "vulkan"}


def stage_motion(output, zerosr, *, foreground=False):
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"choose a new directory: {output}")
    zerosr = zerosr.resolve()
    for name in PARTS.values():
        if not (zerosr / name).exists():
            raise FileNotFoundError(zerosr / name)

    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        root = Path(tmp)
        lab = root / "ideas/neural_upscale"
        lab.mkdir(parents=True)
        for name, part in PARTS.items():
            (lab / name).symlink_to(zerosr / part)
        prepare(root / "zerofg", motion=True, foreground=foreground)
        root.rename(output)
    print(f"Motion bench ready in {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("zerosr", type=Path)
    parser.add_argument("--foreground-trial", action="store_true",
                        help="stage the experimental foreground worker in the shared-motion bench")
    args = parser.parse_args()
    stage_motion(args.output, args.zerosr, foreground=args.foreground_trial)
