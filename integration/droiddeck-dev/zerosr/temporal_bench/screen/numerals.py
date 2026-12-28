"""Compare changing screen numerals with identical projection-following controls.

Input is a 24-frame 720p RGSS4 render with native 1080p truth and hud=hidden.
Both footprints are integrated independently. The benchmark never supplies a mask
or the reference images to the compositor.
"""

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import tempfile
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from screen_features import PHASES

SEGMENTS = (0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F)
MODES = ("steady", "count", "step", "pulse", "shift", "project")
WIDTH, HEIGHT = 88, 36
SOURCE = (24, 720, 1280, 4)
TARGET = (24, 1080, 1920, 4)


@dataclass(frozen=True)
class Counter:
    x: int
    y: int
    mode: str
    ink: str
    value: int
    stroke: float
    opacity: float
    phase: int

    def rect(self, scale):
        x, y = int(scale * self.x), int(scale * self.y)
        return np.s_[y : y + int(HEIGHT * scale), x : x + int(WIDTH * scale)]

    def mask(self, frame, scale, jitter=(0.0, 0.0)):
        """Integrate disjoint horizontal and vertical rectangles over unit pixels."""
        height, width = int(HEIGHT * scale), int(WIDTH * scale)
        if self.mode == "pulse" and ((frame + self.phase) // 3) % 2 == 0:
            return np.zeros((height, width), dtype="f")
        drift = (frame + self.phase) % 7 - 3 if self.mode == "step" else 0
        dx, dy = jitter if self.mode in ("shift", "project") else (0.0, 0.0)
        x, y = 11.25 + drift + dx, 9.75 + dy
        value = self.value + (frame if self.mode in ("count", "step", "project") else 0)
        rectangles = []
        w, h, s = 10, 7, self.stroke
        for i, digit in enumerate(f"{value % 10000:04d}"):
            a = x + 16 * i + (5 if i > 1 else 0)
            parts = (
                (a, y, w, s),
                (a + w - s, y + s, s, h - s),
                (a + w - s, y + h + s, s, h - s),
                (a, y + 2 * h, w, s),
                (a, y + h + s, s, h - s),
                (a, y + s, s, h - s),
                (a, y + h, w, s),
            )
            rectangles.extend(p for k, p in enumerate(parts) if SEGMENTS[int(digit)] & (1 << k))
        rectangles.extend(((x + 30, y + 4, s, s), (x + 30, y + 10, s, s)))
        left, top, wide, tall = (np.asarray(rectangles, dtype="f") * scale).T

        def spans(start, end, size):
            pixel = np.arange(size, dtype="f")[:, None]
            return np.maximum(0, np.minimum(pixel + 1, end) - np.maximum(pixel, start))

        area = spans(top, top + tall, height) @ spans(left, left + wide, width).T
        return area * self.opacity

    def compose(self, image, frame, scale, jitter=(0.0, 0.0)):
        coverage = self.mask(frame, scale, jitter)
        color = np.array((12, 18, 28) if self.ink == "dark" else (234, 248, 250), dtype="f")
        alpha = coverage[:, :, None]
        dst = np.rint(image * (1 - alpha) + color * alpha).clip(0, 255).astype("u1")
        return dst, coverage


def layout(seed):
    rng = np.random.default_rng(seed)
    result = []
    for side, ink in enumerate(("light", "dark")):
        for row in range(6):
            for i, mode in enumerate(rng.permutation(MODES)):
                x = side * 640 + 2 * int(rng.integers(3, 10)) + 104 * i
                y = 10 + 120 * row + 2 * int(rng.integers(0, 32))
                width, opacity = rng.uniform(0.72, 2.16), rng.uniform(0.55, 1.0)
                value, phase = int(rng.integers(100, 9000)), int(rng.integers(0, 9))
                result.append(Counter(x, y, str(mode), ink, value, width, opacity, phase))
    return result


def validate(src):
    labels = np.loadtxt(src / "labels.txt")
    frames = np.arange(24)
    expected = np.column_stack((frames, frames % 4, PHASES[frames % 4]))
    if not np.array_equal(labels, expected):
        raise ValueError("expected 24 consecutive 720p RGSS4 sources, starting on phase zero")
    for name, shape in (("in.rgba", SOURCE), ("truth.rgba", TARGET), ("coverage.r8", TARGET[:-1])):
        if (src / name).stat().st_size != int(np.prod(shape)):
            raise ValueError(f"unexpected {name} length")
    if np.memmap(src / "coverage.r8", "u1", "r").any():
        raise ValueError("expected a hidden overlay in the background sequence")
    return labels


def prepare(src, counters, work):
    labels = validate(src)
    shutil.copyfile(src / "labels.txt", work / "labels.txt")
    raw = np.memmap(src / "in.rgba", "u1", "r", shape=SOURCE)
    truth = np.memmap(src / "truth.rgba", "u1", "r", shape=TARGET)
    # Preserve the same detailed world in both halves. Leave room for dark and light ink.
    bright = np.rint(np.arange(256) * 0.57 + 109).astype("u1")
    dark = np.rint(np.arange(256) * 0.57).astype("u1")
    expected, coverage = [], []
    with (work / "in.rgba").open("xb") as output:
        for frame, rgb in enumerate(raw):
            image = rgb.copy()
            image[:, :640, :3] = dark[image[:, :640, :3]]
            image[:, 640:, :3] = bright[image[:, 640:, :3]]
            patches, masks = [], []
            for counter in counters:
                area = image[counter.rect(1)][:, :, :3]
                area[:], _ = counter.compose(area, frame, 1, labels[frame, 2:])
                lut = bright if counter.ink == "dark" else dark
                ref = lut[truth[frame][counter.rect(1.5)][:, :, :3]]
                target, alpha = counter.compose(ref, frame, 1.5)
                patches.append(target)
                masks.append(alpha)
            expected.append(patches)
            coverage.append(masks)
            image.tofile(output)
    return np.asarray(expected, "u1"), np.asarray(coverage, "f")


def measure(output, counters, truth, alpha):
    raw = np.memmap(output, "u1", "r", shape=TARGET)
    return measure_frames(raw, counters, truth, alpha)


def measure_frames(raw, counters, truth, alpha):
    """Pool sample counts, absolute RGB and change error, severe pixels and square error."""
    result = {}
    for i, counter in enumerate(counters):
        a, p = alpha[14:, i], alpha[13:-1, i]
        area = (slice(13, None), *counter.rect(1.5), slice(0, 3))
        residual = raw[area].astype("i2") - truth[13:, i]
        err, temporal = abs(residual[1:]), abs(residual[1:] - residual[:-1])
        masks = {
            "on": a > 0.25,
            "fresh": (a > 0.25) & (p == 0),
            "vacated": (a == 0) & (p > 0.25),
            "ring": (p == 0) & (a == 0),
        }
        for zone, mask in masks.items():
            row = result.setdefault(f"{counter.ink}/{counter.mode}/{zone}", [0] * 5)
            count = int(mask.sum())
            if count:
                sample = err[mask]
                row[0] += count
                row[1] += int(sample.sum())
                row[2] += int(temporal[mask].sum())
                row[3] += int((sample.max(1) >= 64).sum())
                row[4] += int((sample.astype("i4") ** 2).sum())
    return result


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def replay(chain, folder, counters, truth, alpha):
    binary = digest(chain)
    with tempfile.TemporaryDirectory(dir=folder) as stage:
        output = Path(stage) / "real.rgba"
        command = [
            chain,
            folder / "in.rgba",
            folder / "labels.txt",
            output,
            "size=1280x720",
            "out=1920x1080",
            "temporal=1",
            "grid=any",
            "sharp=.2",
            "ms=33",
            "post_motion=1",
        ]
        run = subprocess.run(command, text=True, cwd=stage, capture_output=True, check=True)
        if re.search("Validation Error|VUID-|SYNC-HAZARD", run.stdout + run.stderr):
            raise ValueError("Vulkan validation failure")
        for key, count in (
            ("post_motion_sources=", "14"),
            ("Grid dispatches or matched responses: ", "24"),
        ):
            if re.findall(rf"^{key}(\d+)$", run.stderr, re.MULTILINE) != [count]:
                raise ValueError(f"unexpected coverage for {key}")
        trace = [r.split() for r in run.stdout.splitlines()]
        if len(trace) != 24 or any(
            len(row) < 4 or (int(row[0]), int(row[1]), int(row[3])) != (i, i % 4, max(0, i - 6))
            for i, row in enumerate(trace)
        ):
            raise ValueError("wrong source sequence or temporal lock")
        if output.stat().st_size != int(np.prod(TARGET)) or digest(chain) != binary:
            raise ValueError("unexpected output length or changed executable")
        return {
            "chain": binary,
            "output": digest(output),
            "scores": measure(output, counters, truth, alpha),
        }


def compare(src, before, after, seed):
    counters = layout(seed)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        truth, alpha = prepare(src, counters, folder)
        return {
            "seed": seed,
            "input": digest(folder / "in.rgba"),
            "labels": digest(folder / "labels.txt"),
            "truth": hashlib.sha256(truth).hexdigest(),
            "reference_coverage": hashlib.sha256(alpha).hexdigest(),
            "fields": ["pixels", "rgb_abs", "rgb_change_abs", "severe64", "rgb_square"],
            "before": replay(before, folder, counters, truth, alpha),
            "after": replay(after, folder, counters, truth, alpha),
        }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("src", "before", "after"):
        parser.add_argument(name, type=lambda v: Path(v).resolve(strict=True))
    parser.add_argument("--seed", type=int, required=True)
    print(json.dumps(compare(**vars(parser.parse_args())), sort_keys=True, indent=2))
