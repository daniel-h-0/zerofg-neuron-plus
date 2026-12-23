#!/usr/bin/env bash
# Compile the real scalar renderer and the generated RPC control flow.
set -euo pipefail
p=$(cd "$(dirname "$0")" && pwd)
res=$(realpath "$p/../../../..")
out=$(realpath "$1")
d="$out/work"
for arm in original A B; do
    flags=()
    src="$d/worker.cpp"
    case "$arm" in
        original) src="$res/worker.cpp";;
        A) flags=(-DEXPERIMENT=0);;
        B) flags=(-DEXPERIMENT=1);;
    esac
    if [[ -e "$d/sparse" && $arm != original ]]; then flags+=(-DZFG_SPARSE=1); fi
    if [[ -e "$d/detail" && $arm != original ]]; then flags+=(-DZFG_DETAIL=1); fi
    sed '/^#include "AEEStdErr.h"/,/^#include "resident.h"/d' "$src" > "$d/worker-body.inc"
    g++ -O2 -std=c++17 -DRESIDENT_HEIGHT=1080 -I"$d" -I"$p" -I"$res" \
        -Wall -Wextra -Werror -Wno-unused-function "${flags[@]}" "$p/host_test.cpp" -o "$d/$arm-host"
done
