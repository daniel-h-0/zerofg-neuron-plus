#!/usr/bin/env bash
# Link a consumer against an extracted Android archive. No target required.
set -euo pipefail
[[ $# == 1 ]] || { echo "usage: bash distribution/check_android.sh EXTRACTED_KIT" >&2; exit 2; }
kit=$(realpath "$1")
ndk="${ANDROID_NDK_HOME:?Select a Linux NDK}"
bin="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"
(cd "$kit"; sha256sum -c SHA256SUMS.txt)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cat > "$tmp/CMakeLists.txt" <<'EOF'
cmake_minimum_required(VERSION 3.22)
project(Consumer LANGUAGES CXX)
include("${KIT}/NeuronPlus.cmake")
add_library(replay SHARED caller.cpp)
target_link_libraries(replay PRIVATE NeuronPlus::inline)
EOF
cat > "$tmp/caller.cpp" <<'EOF'
#include "inline.h"
extern "C" int submit(zfn_session* session, zfn_pair* pair) {
    return zfn_generate_clocked(session,pair,0,16666667,nullptr,nullptr);
}
EOF
configure() {
    cmake -G Ninja -S "$tmp" -B "$tmp/$1-$2" -DKIT="$kit" \
        -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$1" -DANDROID_PLATFORM=android-"$2" -DCMAKE_BUILD_TYPE=Release
}
configure arm64-v8a 33
cmake --build "$tmp/arm64-v8a-33"
"$bin/llvm-readelf" -d "$tmp/arm64-v8a-33/libreplay.so" > "$tmp/dynamic"
if grep -q 'libcdsprpc' "$tmp/dynamic";then echo "client imports FastRPC" >&2; exit 1;fi
reject() {
    if configure "$1" "$2" > "$tmp/log" 2>&1;then echo "accepted $1 $2" >&2; exit 1;fi
    grep -q 'client was built for Android' "$tmp/log"
}
reject arm64-v8a 32
reject x86_64 33
echo 'Android consumer checks passed'
