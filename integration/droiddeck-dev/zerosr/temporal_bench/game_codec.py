"""Lossless small RGB movies for registered centered and rotated comparisons."""

import numpy as np
import trial_view as codec

# Keep the two old Full pictures and the two groups of five routes.
# In each group these are Full through R8, R8 GPU/NPU, and trial GPU/NPU.
# Store each close comparison as a difference from the earlier prediction.
PARENTS = (0, 0, 1, 3, 4, 4, 5, 2, 8, 9, 9, 10)


def extract(samples, shape):
    n, count, h, w, c = samples.shape
    width, height = shape
    if not (
        0 < width <= w
        and 0 < height <= h
        and count == 8
        and c == 3
        and n == 1 + len(PARENTS)
        and samples.dtype == np.uint8
    ):
        raise ValueError("invalid crop dimensions or routes")
    x, y = (w - width) // 2, (h - height) // 2
    return samples[:, :, y : y + height, x : x + width]


def pack(samples, shape):
    rows = extract(samples, shape)
    frames = []
    for v in rows.swapaxes(0, 1):
        delta = v.copy()
        delta[1:] -= v[list(PARENTS)]
        rgb = codec.encode(delta)
        if not np.array_equal(unpack(rgb, shape), v):
            raise ValueError("RGB round-trip changed pixels")
        frames.append(rgb)
    return frames


def unpack(packed, shape):
    data = codec.decode(packed, shape)
    if len(data) != len(PARENTS) + 1:
        raise ValueError("wrong view count")
    for j, parent in enumerate(PARENTS, 1):
        data[j] += data[parent]
    return data
