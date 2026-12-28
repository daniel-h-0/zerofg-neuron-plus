#!/usr/bin/env bash
# Build offline. No device, identity provider or runtime staging operations.
set -euo pipefail
umask 077
if [[ $# != 3 && $# != 5 ]]; then
    echo "usage: bash build.sh PRIOR_RESIDENT CURRENT_RESIDENT NEW_OUTPUT [PRIOR_BIN CURRENT_BIN]" >&2
    exit 2
fi
src="$(cd "$(dirname "$0")" && pwd)"
ref="$(realpath "$1")"
cur="$(realpath "$2")"
for tree in "$ref" "$cur"; do
    test -r "$tree/adaptive/remaining.h"
done
mkdir "$3"
out="$(realpath "$3")"
mkdir -p "$out"/{kit/{720,1080},host}
kit="$out/kit"
export TMPDIR="$out/host"
host=("${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror)
# Keep the factories independent of the arithmetic used to score the workers.
reference=("$src/reference.sh" -std=c++17 -Wall -Wextra -Werror)
"${reference[@]}" -DRESIDENT_HEIGHT=720 -I"$cur/adaptive" \
    "$src/check_projection.cpp" -o "$TMPDIR/check_projection"
"$TMPDIR/check_projection"
"${host[@]}" -DRESIDENT_HEIGHT=1080 -I"$ref/adaptive" "$src/strip.cpp" -lz -o "$TMPDIR/strip"
"$TMPDIR/strip" "$kit/1080/strip.gz"
for h in 720 1080; do
    flags=(-DRESIDENT_HEIGHT="$h")
    "${host[@]}" "${flags[@]}" -I"$ref/adaptive" -ffunction-sections -Wl,--gc-sections \
        "$src/yaw.cpp" -lz -o "$TMPDIR/yaw-$h"
    "$TMPDIR/yaw-$h" "$kit/$h/yaw.gz"
    for arm in prior candidate; do
        if [[ $arm == prior ]]; then tree="$ref"; else tree="$cur"; fi
        exe="$TMPDIR/$arm-$h"
        "${reference[@]}" "${flags[@]}" -I"$tree/adaptive" "$src/probe.cpp" -lz -o "$exe"
        "$exe" "$h" "$arm" host 0 1 "$kit/$h/yaw.gz" "$kit/$h/strip.gz" >"$exe.log"
    done
done
python3 "$src/report.py" --host "$TMPDIR"/*.log
if [[ $# == 3 ]]; then exit; fi
ndk="${ANDROID_NDK_HOME:?}/toolchains/llvm/prebuilt/linux-x86_64/bin"
"$ndk/aarch64-linux-android33-clang++" -std=c++20 -O2 -Wall -Wextra -Werror -fPIE \
    -DRESIDENT_HOST_ONLY -DZFN_PAIR_TIMING -I"$cur/present/link" "$src/probe.cpp" \
    -pie -static-libstdc++ -landroid -llog -lz -o "$kit/probe"
files=(probe run.sh 1080/strip.gz)
install -m700 "$src/run.sh" "$kit"
for h in 720 1080; do
    files+=("$h/yaw.gz")
    for arm in prior candidate; do
        if [[ $arm == prior ]]; then workers="$4"; else workers="$5"; fi
        target="$kit/$h/$arm"
        mkdir "$target"
        install -m700 "$workers/$h/owner" "$target"
        install -m600 "$workers/$h/libresident_skel.so" "$target"
        files+=("$h/$arm/owner" "$h/$arm/libresident_skel.so")
    done
done
cd "$kit"
chmod 700 probe
sha256sum "${files[@]}" >SHA256SUMS
sha256sum -c SHA256SUMS
sha256sum SHA256SUMS
