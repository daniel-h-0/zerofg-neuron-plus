"""Recover the earlier integer-center export in fresh scratch for the startup comparisons."""
import argparse
from pathlib import Path

from cache_probe import restore_whole


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('export', 'out'):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    args = parser.parse_args()
    restore_whole(args.export, args.out)
