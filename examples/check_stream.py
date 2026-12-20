"""Run against one scalar footage binary. No files or third-party modules needed."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def check(exe, height):
    n = height * (height * 16 // 9) * 4
    frames = [bytes((i, 47, 169, 255)) * (n // 4) for i in (0, 14, 211)]
    raw = b"".join(frames)

    def run(*args, data=raw, fail=False):
        r = subprocess.run([exe, *map(str, args)], input=data, capture_output=True, timeout=120)
        if bool(r.returncode) != fail:
            raise AssertionError((args, r.returncode, r.stderr[:512]))
        return r.stdout

    for factor in (2, 3, 4):
        for mode in (69, 71):
            phases = run("generate", factor, mode)
            out = run("--stream", factor, mode)
            step = n * (factor - 1)
            want = b"".join(x + phases[i*step:(i+1)*step] for i, x in enumerate(frames[:-1]))
            if len(phases) != 2 * step or out != want + frames[-1] * factor:
                raise AssertionError((factor, mode, "incorrect ordering or endpoint hold"))
    if run("--stream", 2, 69, data=frames[0]) != frames[0]*2:
        raise AssertionError("one frame")
    with tempfile.TemporaryDirectory() as tmp:
        times = Path(tmp) / "intervals.txt"
        times.write_text("16700000 16600000")
        out = run("--stream", 2, 71, times)
        if out[n:2*n] + out[3*n:4*n] != run("clocked", 2, 71, times):
            raise AssertionError("timestamped output")
        for bad in ("0 1", "1", "1 2 3", "4294967296 1"):
            times.write_text(bad)
            run("--stream", 2, 71, times, fail=True)
    for data in (b"", raw[:-1], raw+b"a"):
        run("--stream", 2, 71, data=data, fail=True)
    for factor, mode in ((1, 69), (5, 69), (3, 999)):
        run("--stream", factor, mode, fail=True)
    print(f"{height}p endpoint order, cadence, timestamps and input refusals passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("height", type=int, choices=(720, 1080))
    args = parser.parse_args()
    check(args.exe.resolve(), args.height)
