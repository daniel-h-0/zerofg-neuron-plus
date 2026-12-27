"""Check loader dispatch and refusal without a device or worker on Linux."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def check(cpp, clip, size, output):
    here = Path(__file__).resolve().parent
    env = {k: v for k, v in os.environ.items() if k not in {
        "ZPROFILE", "ZHOOKS", "ZLIBRARY", "REPLAY_DRIVER", "LIVE_REPLAY",
        "ZWORKER", "ZINDEX", "ZSIZES", "ZCYCLE", "ZLAST", "PACE", "ZOVERLAP",
        "ZIMPORT", "VULKAN",
    }}
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        direct, loaded = root / "direct", root / "loaded"
        for program in (direct, loaded):
            subprocess.run(["sh", here / "build_chain.sh", cpp, program], cwd=root, check=True,
                           env=dict(env, LIVE_REPLAY="1", REPLAY_DRIVER=str(int(program == loaded))))
        labels = clip / "labels.txt"
        frames = len(labels.read_text().splitlines())
        w, h = map(int, output.split("x"))

        def run(exe, **extra):
            return subprocess.run([exe, clip / "in.rgba", labels, exe.name + ".rgba",
                                   "size=" + size, "out=" + output, "grid=any", "sharp=0"],
                                  text=True, capture_output=True, env=env | extra, cwd=root)

        for exe in (direct, loaded):
            result = run(exe)
            if (result.returncode or len(result.stdout.splitlines()) != frames or frames < 16 or
                    (root / (exe.name + ".rgba")).stat().st_size != frames * w * h * 4 or
                    (exe == loaded and not any(x.startswith("driver ") for x in result.stderr.splitlines())) or
                    any(x in result.stdout + result.stderr for x in ("VUID-", "SYNC-HAZARD"))):
                raise ValueError(f"{exe.name} replay failed\n{result.stderr[-800:]}")
        with direct.with_suffix(".rgba").open("rb") as a, loaded.with_suffix(".rgba").open("rb") as b:
            while block := a.read(1 << 20):
                if b.read(len(block)) != block:
                    raise ValueError("dynamic dispatch changed the picture")
        profile = dict(ZPROFILE=tmp, ZHOOKS=tmp, ZLIBRARY="libvulkan_unused.so")
        for missing in (None, *profile):
            # Linux rejects a custom Android driver, even a complete request.
            result = run(loaded, **{k: v for k, v in profile.items() if k != missing})
            if result.returncode != 1 or "failed:" not in result.stderr or result.stdout:
                raise ValueError(f"unexpected profile handling with {missing} missing")
        print(f"{frames} identical frames, four invalid requests refused")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("cpp", "clip"):
        parser.add_argument(name, type=lambda value: Path(value).resolve())
    parser.add_argument("--size", default="1280x720")
    parser.add_argument("--out", default="1920x1080")
    args = parser.parse_args()
    check(args.cpp, args.clip, args.size, args.out)
