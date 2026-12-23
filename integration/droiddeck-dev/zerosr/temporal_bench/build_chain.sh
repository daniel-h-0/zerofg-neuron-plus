#!/bin/sh
# build_chain.sh DROIDDECK_CPP OUT [COMMIT]: build chain_replay against a patched
# DroidDeck tree (…/app/src/main/cpp), with this workspace's compositor headers
# from the working tree, or from COMMIT to replay an earlier resolve. For the Thor:
# CC=…/aarch64-linux-android33-clang VULKAN=-lvulkan.
set -eu
here=$(cd "$(dirname "$0")" && pwd); src=$1; out=$2; rev=${3:-}
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work/stub/android"; cp -r "$src/waylandcomp/src" "$work/src"; cp -r "$src/waylandcomp/generated" "$src/shaders" "$work/"
echo 'typedef struct ANativeWindow ANativeWindow;' >"$work/stub/android/native_window.h"
echo 'typedef struct AHardwareBuffer AHardwareBuffer;' >"$work/stub/android/hardware_buffer.h"
if [ -n "$rev" ]; then
    top=$(git -C "$here" rev-parse --show-toplevel); at=tools/thor-npu/zerosr/compositor
    git -C "$top" cat-file -e "$rev:$at" 2>/dev/null || at=tools/thor-npu/ideas/jitter_trial/compositor   # its place until 22 December 2026
    git -C "$top" archive "$rev" "$at" | tar -x -C "$work"
    new=$(find "$work" -type d -name compositor | head -1)
else new="$here/../compositor"; fi
for h in "$new"/*.h; do n=$(basename "$h"); for d in "$work/src" "$work/generated" "$work/shaders"; do [ -e "$d/$n" ] && cp "$h" "$d/$n"; done; [ -e "$work/src/$n" ] || cp "$h" "$work/src/$n"; done
"${CC:-cc}" -std=gnu11 -O2 -fno-strict-aliasing -pthread -w -I"$work/stub" -I"$work/src" -I"$work/generated" -I"$work/shaders" "$here/chain_replay.c" -o "$out" ${VULKAN:--l:libvulkan.so.1} -lm
