"""Exercise the real Vulkan chain with the registered-motion trial on and off.

Use 24 or more consecutive RGSS4 frames and normal temporal verification.
The control is a stock build. Older controls ignore the extra key. Each
subprocess owns its config, ledger and output. Equivalence is byte exact.
"""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile


def run(executable, scene, *options):
    with tempfile.TemporaryDirectory() as work:
        out = Path(work) / "out.rgba"
        command = [executable, scene / "in.rgba", scene / "labels.txt", out,
                   "grid=any", "temporal=1", "sharp=0", *options]
        result = subprocess.run(command, cwd=work, capture_output=True, text=True)
        errors = result.stdout + result.stderr
        if result.returncode or re.search(r"Validation Error|VUID-|SYNC-HAZARD", errors):
            raise RuntimeError(f"{options}: {errors}")
        n = len((scene / "labels.txt").read_text().splitlines())
        if n < 24 or out.stat().st_size != n * 1920 * 1080 * 4:
            raise ValueError(f"expected at least 24 complete frames, got {out.stat().st_size} bytes")
        with out.open("rb") as stream:
            picture = hashlib.file_digest(stream, "sha256").hexdigest()
        count = re.findall(r"^post_motion_sources=(\d+)$", result.stderr, re.M)
        if len(count) > 1:
            raise ValueError("duplicate post_motion_sources")
        return picture, int(count[0]) if count else None


def verify(control, candidate, scene):
    baseline, count = run(control, scene)
    if count is not None:
        raise ValueError("control must use the stock default")
    if run(candidate, scene, "post_motion=0") != (baseline, None):
        raise ValueError("disabled trial changed stock output")
    picture, active = run(candidate, scene, "post_motion=1")
    if not active or picture == baseline:
        raise ValueError("expected a changed output and at least one complete cycle")
    # An eligible draw is counted once. Passes and repeated submissions
    # inside a GPU timing loop never add another source.
    if run(candidate, scene, "post_motion=1", "loops=1") != (picture, active):
        raise ValueError("resubmission altered the result or source count")
    print(f"stock {baseline}  registered {picture}  sources {active}", flush=True)
    for key in ("temporal=0", "pattern=5", "grid=lite", "grid=off", "mode=2",
                "tsr=0", "verify_jitter=0", "verify_jitter=2", "phase_lag=1",
                "sign=-1", "auto_flip_y=0"):
        before, _ = run(control, scene, key)
        after, active = run(candidate, scene, key, "post_motion=1")
        if active != 0 or before != after:
            raise ValueError(f"trial leaked into {key} ({active} eligible)")
        print(f"unchanged {key} {after}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("control", "candidate", "scene"):
        parser.add_argument(name, type=lambda value: Path(value).resolve(strict=True))
    verify(**vars(parser.parse_args()))
