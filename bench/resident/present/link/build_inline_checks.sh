#!/usr/bin/env bash
# build_inline_checks.sh OUT [ZEROFG ADRENOTOOLS LOADER]
# The last three arguments add a Vulkan checker that runs InlinePacer.
set -euo pipefail
[[ $# == 1 || $# == 4 ]] || { echo "expected OUT [ZEROFG ADRENOTOOLS LOADER]" >&2;exit 2; }
src=$(cd "$(dirname "$0")" && pwd)
bin="${ANDROID_NDK_HOME:?select the Android NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin"
bash "$src/build_inline.sh" "$1"
bash "$src/build_inline.sh" "$1" timing
out=$(realpath "$1")
check() {
    "$bin/llvm-readelf" --dynamic --dyn-syms "$out/$1" > "$out/$1.imports"
    if grep -E 'libcdsprpc|fastrpc_|remote_(session|handle)|rpcmem_|resident_' "$out/$1.imports";then
        echo "unexpected FastRPC dependency in $1" >&2
        exit 1
    fi
}
for h in 720 1080;do
    cxx=("$bin/aarch64-linux-android33-clang++" -std=c++20 -O3 -Wall -Wextra -Werror
         -Wno-missing-field-initializers -fPIE -pie -static-libstdc++ -DRESIDENT_HEIGHT="$h")
    "${cxx[@]}" "$src/check_inline.cpp" "$out/timing/libzfn.a" -landroid -llog -o "$out/probe$h"
    check "probe$h"
    if [[ $# == 4 ]];then
        "${cxx[@]}" -DRESIDENT_HOST_ONLY -I"$src/../../.." -I"$2/include" \
            -DZEROFG_ADRENOTOOLS -I"$3/include" "$src/check_inline_vk.cpp" "$out/libzfn.a" \
            "$4/libadrenotools.a" "$4/lib/linkernsbypass/liblinkernsbypass.a" \
            -landroid -ldl -llog -o "$out/vkprobe$h"
        check "vkprobe$h"
    fi
done
