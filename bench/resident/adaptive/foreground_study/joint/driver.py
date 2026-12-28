#!/usr/bin/env python3
"""Pass consecutive RGBA8 endpoints to a mode 70 host worker."""
from pathlib import Path
import subprocess
import sys


def main():
    if len(sys.argv) != 6:
        raise SystemExit('usage: neuron INPUT OUTPUT HEIGHT FRAMES FACTOR')
    src, dst = map(Path, sys.argv[1:3])
    height, count, factor = map(int, sys.argv[3:])
    frame = (height*16//9)*height*4
    if (height not in (720, 1080) or factor not in (2, 3, 4) or
            count < 2 or src.stat().st_size != count*frame):
        raise ValueError('invalid input')
    worker = Path(__file__).resolve().parent / f'worker-{height}'
    with src.open('rb') as real, dst.open('xb') as generated:
        subprocess.run([worker, 'generate', str(factor), '70'], stdin=real,
                       stdout=generated, check=True)
    if dst.stat().st_size != frame*(count-1)*(factor-1):
        raise ValueError('incomplete output')


if __name__ == '__main__':
    main()
