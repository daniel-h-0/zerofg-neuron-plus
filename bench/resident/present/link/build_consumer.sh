#!/usr/bin/env bash
# Build just the app-side library, with an NDK and a ZeroFG host checkout.
# Usage: build_consumer.sh output zerofg
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
kit=$(realpath "$2")
bin="${ANDROID_NDK_HOME:?select the Android NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin"
mkdir -p "$1"
out=$(realpath "$1")
mkdir -p "$out/kit/xenia/ui/vulkan"
cp "$kit/host/presenter"/zerofg_*.h "$out/kit/xenia/ui/vulkan/"
cp "$src/consumer.hpp" "$out/"
cc=("$bin/aarch64-linux-android33-clang++" -std=c++20 -O3 -fPIC
    -DVK_USE_PLATFORM_ANDROID_KHR -I"$kit/host/portable/include" -I"$out/kit")
"${cc[@]}" -DRESIDENT_HOST_ONLY -I"$src/../../.." -I"$kit/include" \
    -c "$src/consumer.cpp" -o "$out/consumer.o"
# Always create a single-member archive. Replacing a member in place
# would retain unrelated objects from an earlier build in this directory.
archive=$(mktemp -d "$out/build.XXXXXXXX")
trap 'rm -f "$archive/lib.a"; rmdir "$archive"' EXIT
"$bin/llvm-ar" rcsD "$archive/lib.a" "$out/consumer.o"
mv -f "$archive/lib.a" "$out/libzerofg_hexagon.a"
"$bin/llvm-nm" --undefined-only -C "$out/libzerofg_hexagon.a" > "$out/consumer.imports"
# The worker and the caller supply all accelerator and Vulkan entry points.
if grep -E 'libcdsprpc|fastrpc_|remote_(session|handle)|rpcmem_|resident_|adrenotools_|zerofg::| U (vk[A-Z]|dlopen|dlsym)' "$out/consumer.imports"; then
    echo "unexpected runtime dependency in client" >&2
    exit 1
fi
# Compile a separate consumer with only the public header and the kit.
"${cc[@]}" -I"$out" -c "$src/check_consumer.cpp" -o "$out/check_consumer.o"
