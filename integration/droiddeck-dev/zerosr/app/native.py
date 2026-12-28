"""Apply private-worker transport to a *disposable* build_overlay source tree."""
import argparse
from pathlib import Path

HERE = Path(__file__).resolve().parent
SUITE = HERE.parent / "suite"
ROOT = "/data/user/0/com.droiddeck.launcher.zero/files/jitter-trial/"
LAB_ROOT = "/data/user/0/com.droiddeck.launcher/files/zero-lab-02/"


def between(s, a, b, body):
    start = s.index(a)
    return s[:start] + body + s[s.index(b, start):]


def once(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f"expected one {old!r}")
    return s.replace(old, new)


STARTUP = {"srDriverCache": "JSR_POST_DRIVER_CACHE", "srLazyFallback": "JSR_POST_LAZY_FALLBACK"}


def app_config(root, receipt):
    """Bind the two optional compilation choices to the same header as the data root."""
    result = '#pragma once\n#define ZERO_ROOT "' + root + '"\n'
    for name, define in STARTUP.items():
        if name in receipt:
            if receipt[name] is not True:
                raise ValueError("invalid startup switch " + name)
            result += f"#define {define} 1\n"
    return result


def patch(src, lab=False, driver_cache=False, lazy=False):
    src = src.resolve()
    if "staging" not in src.parts or src.parts[-2:] != ("waylandcomp", "src"):
        raise ValueError("use build_overlay with a fresh staging output")
    root = LAB_ROOT if lab else ROOT
    # Both Android hosts and the replay compile exactly the same implementation.
    # Supply a fixed application root and the private worker adapter at build time.
    for name in ("zero_child.h", "zero_metrics.h"):
        (src / name).write_bytes((HERE / name).read_bytes())
    startup = {}
    if driver_cache:
        startup["srDriverCache"] = True
    if lazy:
        startup["srLazyFallback"] = True
    (src / "zero_app_config.h").write_text(app_config(root, startup), encoding="utf8", newline="\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("src", type=Path)
    parser.add_argument("--lab", action="store_true")
    parser.add_argument("--sr-driver-cache", action="store_true")
    parser.add_argument("--sr-lazy-fallback", action="store_true")
    args = parser.parse_args()
    patch(args.src, args.lab, args.sr_driver_cache, args.sr_lazy_fallback)
