#!/usr/bin/env bash
# Linux host. No installation or device operations.
set -euo pipefail
[[ $# == 2 && ( $1 == windows || $1 == android ) ]] || {
    echo "usage: bash distribution/build.sh windows|android NEW_DIRECTORY" >&2
    exit 2
}
mkdir -- "$2"
out=$(realpath "$2")
cd "$(dirname "$0")/.."
if [[ $1 == windows ]]; then
    for h in 720 1080;do
        for app in footage pair;do
            "${MINGW_CXX:-x86_64-w64-mingw32-g++-posix}" -std=c++17 -O2 -ffp-contract=off \
                -Wall -Wextra -Werror -static -s -pthread -Wl,--stack,16777216 \
                -DRESIDENT_HEIGHT=$h "examples/$app.cpp" -o "$out/$app$h.exe"
        done
    done
    cp distribution/Demo.cmd "$out/"
else
    ndk="${ANDROID_NDK_HOME:?Select a Linux NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin"
    sdk="${HEXAGON_SDK_ROOT:?Select the Linux Hexagon SDK}"
    source bench/resident/hexagon.sh
    objcopy="${tools[0]}/bin/hexagon-llvm-objcopy"
    [[ -x "$objcopy" ]] || { echo "Missing $objcopy" >&2; exit 2; }
    link=bench/resident/present/link
    work=$(mktemp -d)
    trap 'rm -rf -- "$work"' EXIT
    bash "$link/build_inline_checks.sh" "$work/inline"
    cp "$work/inline/"{libzfn.a,inline.h} distribution/NeuronPlus.cmake "$link/INLINE.md" "$out/"
    for h in 720 1080;do
        dest="$out/$h"
        mkdir "$dest"
        RESIDENT_HEIGHT=$h RESIDENT_WORKER_ONLY=1 bash bench/resident/build.sh "$work/$h" "$sdk"
        "$ndk/llvm-strip" --strip-unneeded -o "$dest/probe" "$work/inline/probe$h"
        "$ndk/llvm-strip" --strip-unneeded -o "$dest/owner" "$work/$h/owner"
        # The Hexagon linker records the whole build command and local SDK
        # paths in .comment. This section has no runtime flags or image data.
        "$objcopy" --strip-unneeded --remove-section=.comment "$work/$h/libresident_skel.so" "$dest/libresident_skel.so"
        "$ndk/llvm-readelf" -h "$dest/owner" | grep 'AArch64'
        if "$ndk/llvm-readelf" -d "$dest/owner" | grep -q 'libcdsprpc'; then
            echo "owner directly links libcdsprpc.so" >&2
            exit 1
        fi
        "$ndk/llvm-readelf" -h "$dest/libresident_skel.so" | grep -i 'hexagon'
        "$ndk/llvm-nm" -D "$dest/libresident_skel.so" | grep 'resident_skel_.*invoke'
    done
    printf '%s\n' "$arch" > "$out/ARCH.txt"
fi
cp distribution/"$1.md" "$out/README.md"
cp NOTICE.md "$out/"
(cd "$out"; find . -type f ! -name SHA256SUMS.txt -print0 | LC_ALL=C sort -z |
    xargs -0 sha256sum > SHA256SUMS.txt; sha256sum --check SHA256SUMS.txt)
