"""Apply private-worker transport to a *disposable* build_overlay source tree."""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SUITE = HERE.parent
ROOT = "/data/user/0/com.droiddeck.launcher.zero/files/jitter-trial/"
LAB_ROOT = "/data/user/0/com.droiddeck.launcher/files/zero-lab-02/"


def between(s, a, b, body):
    start = s.index(a)
    return s[:start] + body + s[s.index(b, start):]


def once(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f"expected one {old!r}")
    return s.replace(old, new)


def patch(src, lab=False):
    src = src.resolve()
    if "staging" not in src.parts or src.parts[-2:] != ("waylandcomp", "src"):
        raise ValueError("use build_overlay with a fresh staging output")
    root = LAB_ROOT if lab else ROOT
    # Both Android hosts and the replay compile exactly the same implementation.
    # Supply a fixed application root and the private worker adapter at build time.
    if not (src / "zero_transport.h").read_bytes() == (HERE.parent.parent / "compositor/zero_transport.h").read_bytes():
        raise ValueError("unexpected Zero transport version")
    if (src / "zero_timeline.h").read_bytes() != (HERE.parent.parent / "compositor/zero_timeline.h").read_bytes():
        raise ValueError("unexpected Zero timeline version")
    for name in ("zero_child.h", "zero_metrics.h"):
        (src / name).write_bytes((HERE / name).read_bytes())
    (src / "zero_app_config.h").write_text(
        '#pragma once\n#define ZERO_ROOT "' + root + '"\n', encoding="utf8", newline="\n")


if __name__ == "__main__":
    patch(Path(sys.argv[1]), lab="--lab" in sys.argv[2:])
