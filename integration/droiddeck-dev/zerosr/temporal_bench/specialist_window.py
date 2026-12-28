"""Use the two 1080p-only Lab 13 worker graphs on 720p recording windows.

Pad the already registered inputs symmetrically. After replay, extract the
original reference region without rescaling or shifting any pixel. This
probes model selection and reconstruction, not native 1080p game detail.
"""

import argparse
import sys
from dataclasses import dataclass

import numpy as np


@dataclass(frozen=True)
class Window:
    width: int
    height: int
    side: int

    @property
    def input_size(self):
        return 1920 * 2 // self.side, 1080 * 2 // self.side

    @property
    def output_size(self):
        return self.width * self.side // 2, self.height * self.side // 2

    def apply(self, frame, *, extract):
        w, h = self.input_size
        x, y = (w - self.width) // 2, (h - self.height) // 2
        if x % 2 or y % 2 or x * 2 + self.width != w or y * 2 + self.height != h:
            raise ValueError("registration would shift a folded cell")
        shape = (1080, 1920, 4) if extract else (self.height, self.width, 4)
        if frame.shape != shape or frame.dtype != np.uint8:
            raise ValueError("unexpected RGBA picture")
        if extract:
            x, y = x * self.side // 2, y * self.side // 2
            ow, oh = self.output_size
            return frame[y : y + oh, x : x + ow]
        return np.pad(frame, ((y, y), (x, x), (0, 0)), mode="symmetric")


WINDOWS = {"852x480": Window(852, 480, 3), "640x360": Window(640, 360, 4)}


def convert(window, src, dst, *, extract=False):
    w, h = (1920, 1080) if extract else (window.width, window.height)
    count = 0
    while raw := src.read(w * h * 4):
        frame = np.frombuffer(raw, dtype=np.uint8).reshape(h, w, 4)
        dst.write(window.apply(frame, extract=extract).tobytes())
        count += 1
    if not count:
        raise ValueError("empty sequence")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("size", choices=WINDOWS)
    parser.add_argument(
        "--extract", action="store_true", help="crop the RGBA8 replay output"
    )
    args = parser.parse_args()
    convert(
        WINDOWS[args.size], sys.stdin.buffer, sys.stdout.buffer, extract=args.extract
    )


if __name__ == "__main__":
    main()
