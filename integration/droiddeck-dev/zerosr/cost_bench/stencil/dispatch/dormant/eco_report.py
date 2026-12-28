"""Verify the combined dispatch against both previous driver controls."""
import argparse
import json
from pathlib import Path

from eco_probe import MANIFEST, pins
from quiet_report import compare


def analyze(root):
    return compare(root, False, pins(), MANIFEST)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    print(json.dumps(analyze(parser.parse_args().root), indent=2))
