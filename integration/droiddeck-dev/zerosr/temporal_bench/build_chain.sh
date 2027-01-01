#!/bin/sh
# build_chain.sh DROIDDECK_CPP OUT [COMMIT]: build chain_replay against a patched
# DroidDeck tree (…/app/src/main/cpp), with this checkout's compositor headers
# from the working tree, or from COMMIT (Zero 07 or later) to replay an earlier resolve. For the Thor:
# CC=…/aarch64-linux-android33-clang VULKAN=-lvulkan.
set -eu
here=$(cd "$(dirname "$0")" && pwd); src=$1; out=$2; rev=${3:-}
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work/stub/android"; cp -r "$src/waylandcomp/src" "$work/src"; cp -r "$src/waylandcomp/generated" "$src/shaders" "$work/"
echo 'typedef struct ANativeWindow ANativeWindow;' >"$work/stub/android/native_window.h"
echo 'typedef struct AHardwareBuffer AHardwareBuffer;' >"$work/stub/android/hardware_buffer.h"
if [ -n "$rev" ]; then
    top=$(git -C "$here" rev-parse --show-toplevel)
    at=integration/droiddeck-dev/zerosr
    git -C "$top" archive "$rev" "$at/compositor" | tar -x -C "$work"
    new="$work/$at/compositor"
    for wire in "$at/npu_sr/zsr_npu_proto.h" "$at/layer/jitter_shm.h"; do
        if git -C "$top" cat-file -e "$rev:$wire" 2>/dev/null; then
            git -C "$top" archive "$rev" "$wire" | tar -x -C "$work"
        fi
    done
else new="$here/../compositor"; fi
for h in "$new"/*.h; do n=$(basename "$h"); for d in "$work/src" "$work/generated" "$work/shaders"; do [ -e "$d/$n" ] && cp "$h" "$d/$n"; done; [ -e "$work/src/$n" ] || cp "$h" "$work/src/$n"; done
# A staged DroidDeck tree may carry an older worker layout.
wire="$new/../npu_sr/zsr_npu_proto.h"
if [ -f "$wire" ]; then cp "$wire" "$work/src/"; fi
# A staged compositor can also predate the extended image ledger.
# Older snapshots without the layer keep their original staged header.
ledger="$new/../layer/jitter_shm.h"
if [ -f "$ledger" ]; then
    cp "$ledger" "$work/src/"
elif grep -q JITTER_IMAGE_LIMIT "$new/jitter_sequence.h" 2>/dev/null; then
    echo "ZeroSR replay requires layer/jitter_shm.h from the selected revision" >&2
    exit 2
fi
options=
if [ "${LIVE_REPLAY:-0}" = 1 ]; then options=-DDD_ZERO_REPLAY; fi
case "${ZERO_POST_MOTION:-0}" in
    0) ;;
    1) options="$options -DZERO_POST_MOTION=1" ;;
    *) echo 'ZERO_POST_MOTION must be 0 or 1' >&2; exit 2 ;;
esac
case "${ZERO_REPLAY_CACHED:-0}" in
    0) ;;
    1) [ "${REPLAY_DRIVER:-0}" != 1 ] || { echo 'cached downloads require desktop Vulkan' >&2; exit 2; }
       options="$options -DZERO_REPLAY_CACHED=1" ;;
    *) echo 'ZERO_REPLAY_CACHED must be 0 or 1' >&2; exit 2 ;;
esac
set -- "$here/chain_replay.c"
if [ "${REPLAY_DRIVER:-0}" = 1 ]; then
    set -- "$@" -DDD_ZERO_DRIVER "$here/../app/gpu/driver.c" -I"$src/adrenotools/include"
    : "${VULKAN:=-ldl}"
fi
"${CC:-cc}" $options -std=gnu11 -O2 -fno-strict-aliasing -pthread -w -I"$work/stub" -I"$work/src" -I"$work/generated" -I"$work/shaders" "$@" -o "$out" ${VULKAN:--l:libvulkan.so.1} -lm
