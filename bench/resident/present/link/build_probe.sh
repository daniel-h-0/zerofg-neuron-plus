#!/usr/bin/env bash
# Output directory of a link + depth build, then the same ZeroFG source,
# Android archive, adrenotools source and loader build as the main build.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
out=$(realpath "$1")
bin="${ANDROID_NDK_HOME:?select the Android NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin"
height=${RESIDENT_HEIGHT:-720}
[[ "$height" = 720 || "$height" = 1080 ]] || exit 2
python3 -B "$src/make_probe.py" "$out"
inc=(-DRESIDENT_PRESENTER -DRESIDENT_SURFACE -DVK_USE_PLATFORM_ANDROID_KHR
     -DRESIDENT_HEIGHT="$height" -I"$out" -I"$2/host/portable/include")
cc="$bin/aarch64-linux-android33-clang++"
"$cc" -std=c++20 -O2 -fPIE "${inc[@]}" -DVK_NO_PROTOTYPES -DFMT_HEADER_ONLY \
    -I"${FMT_INCLUDE:?fmt include path}" -c "$out/probe.cc" -o "$out/probe.o"
"$cc" -std=c++20 -O3 -fPIE "${inc[@]}" -DRESIDENT_HOST_ONLY -I"$src/../../.." -I"$2/include" \
    -DZEROFG_ADRENOTOOLS -I"$4/include" -I"$src" -I"$src/../surface" "$out/probe_main.cpp" \
    "$out/app/libzerofg_hexagon.a" "$out/host.o" "$out/portable_device.o" "$out/probe.o" \
    "$out/zerofg_main_surface_egress.o" -lmediandk "$3" "$5/libadrenotools.a" \
    "$5/lib/linkernsbypass/liblinkernsbypass.a" -pie -static-libstdc++ -landroid -ldl -llog -o "$out/probe"
