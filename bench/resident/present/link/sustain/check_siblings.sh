#!/usr/bin/env bash
# Build using the exact four Android guard fragments in a patched presenter.
set -euo pipefail
[[ $# == 1 ]] || { echo "expected patched ZeroFG source root" >&2; exit 2; }
src=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -f "$out"/{member,request,result,destroy}.inc "$out/siblings"; rmdir "$out"' EXIT
python3 -B - "$1/host/presenter" "$out" <<'PY'
from pathlib import Path
import sys

src, out = map(Path, sys.argv[1:])
stem = src / "zerofg_main_surface_egress"
for label, ext, token in (
    ("member", ".h", "struct SiblingTarget {"),
    ("request", ".cc", "sibling.Follow(sibling_target_);"),
    ("result", ".cc", "sibling_target_ = (present_result"),
    ("destroy", ".cc", "sibling_target_ = {};"),
):
    text = stem.with_suffix(ext).read_text(encoding="utf-8")
    if text.count(token) != 1:
        raise ValueError(f"missing or ambiguous {label}")
    at = text.index(token)
    start = text.rindex("#if XE_PLATFORM_ANDROID\n", 0, at)
    end = text.index("\n", text.index("#endif  // XE_PLATFORM_ANDROID", at))
    (out / f"{label}.inc").write_text(text[start:end] + "\n", encoding="utf-8")
PY
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -O2 -I"$out" "$src/check_siblings.cpp" -o "$out/siblings"
"$out/siblings"
