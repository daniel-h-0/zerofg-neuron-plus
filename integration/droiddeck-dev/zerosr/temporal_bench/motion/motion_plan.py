"""Seed, split and capture layout shared by the sampler and offline fit."""

import numpy as np

FRAMES = 19
WIDTH = 44
PHASE_WIDTH = 88
CASES = 224
KINDS = ("raw", "coverage", "raw", "blur", "grain", "raw", "temporal", "coverage")


ROWS = 3 * WIDTH + 8


def setup(index):
    # Stagger the filters so that neither scene family nor trajectory
    # identifies a filter. Validation and training use disjoint clip seeds.
    if not 0 <= index < CASES:
        raise ValueError("unknown sample index")
    seed = 852371 + 127 * index
    rng = np.random.default_rng(seed)
    w, h = [(640, 360), (768, 432), (672, 378), (896, 504), (800, 450)][index % 5]
    ratio = (1.5, 1.2, 2.0, 1.73, 1.09, 1.5, 1.3333, 1.5, 2.07)[(index // 3 + index) % 9]
    iw, ih = round(w / ratio / 4) * 4, round(h / ratio / 2) * 2
    kind = KINDS[(index + index // 8 * 3) % 8]
    scene = ("mix", "scrub")[(index + index // 6) % 2]
    sequence = (
        "walk",
        "turn",
        "pan",
        "strafe",
        "tour",
        "stopgo",
        "walk",
        "pan",
        "cut",
        "turn",
        "strafe",
        "rest",
        "walk",
    )[index % 13]
    options = {
        "kind": kind,
        "seed": seed,
        "input": [iw, ih],
        "output": [w, h],
        "fps": int(rng.integers(21, 83)),
        "scene": scene,
        "sequence": sequence,
        "hud": str(rng.choice(["hidden", "fixed", "hidden", "blink", "shifted", "hidden"])),
        "bias": float(rng.choice([0.0, 0.0, -0.4, -0.8])),
        "wind": float(rng.uniform(0.2, 1.5)),
        "sharp": float(rng.choice([0.0, 0.2, 0.0, 0.4, 0.0])),
        "linear": bool(rng.integers(0, 3)) or kind == "temporal",
        "validation": index // 8 % 7 == 2,
    }
    return options, rng
