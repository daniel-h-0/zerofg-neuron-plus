"""Stage the optional shared-motion experiment beside a ZeroSR checkout."""
import argparse
from pathlib import Path
import tempfile

from prepare_engine import prepare


def stage_motion(output, zerosr):
    if output.exists() or output.is_symlink():
        raise FileExistsError(f"choose a new directory: {output}")
    zerosr = zerosr.resolve()
    for name in ("motion_pair.h", "neuron_pair.h", "neuron_motion.cpp", "vulkan/verify.py"):
        if not (zerosr / name).is_file():
            raise FileNotFoundError(zerosr / name)

    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        root = Path(tmp)
        (root / "ideas").mkdir()
        (root / "ideas/neural_upscale").symlink_to(zerosr, target_is_directory=True)
        prepare(root / "zerofg", motion=True)
        root.rename(output)
    print(f"Motion bench ready in {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("zerosr", type=Path)
    args = parser.parse_args()
    stage_motion(args.output, args.zerosr)
