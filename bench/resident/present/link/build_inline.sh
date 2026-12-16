#!/usr/bin/env bash
# build_inline.sh OUT
# Build an NDK-only library for a host that already owns its scheduler.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
bin="${ANDROID_NDK_HOME:?select the Android NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin"
mkdir -p "$1"
out=$(realpath "$1")
tmp=$(mktemp -d "$out/build.XXXXXXXX")
trap 'rm -f -- "$tmp/inline.o" "$tmp/exports" "$tmp/libzfn.a" "$tmp/inline.imports" "$tmp/inline.h"; rmdir "$tmp"' EXIT

"$bin/aarch64-linux-android33-clang" -std=c11 -pedantic -Werror -Wall -Wextra \
    -I"$src" -x c -fsyntax-only - <<'EOF'
#include "inline.h"
int submit(zfn_session *session,const zfn_pair *pair){return zfn_generate(session,pair);}
int early(zfn_session *session,const zfn_pair *pair,zfn_ready ready,void *ctx){
    return zfn_generate_progressive(session,pair,ready,ctx);
}
int source(zfn_session *s,const zfn_pair *pair,uint64_t a,uint64_t b){
    return zfn_generate_clocked(s,pair,a,b,0,0);
}
EOF
"$bin/aarch64-linux-android33-clang++" -std=c++20 -O3 -fPIC -DRESIDENT_HOST_ONLY \
    -Wall -Wextra -Werror -I"$src/../../.." -c "$src/inline.cpp" -o "$tmp/inline.o"
"$bin/llvm-ar" rcsD "$tmp/libzfn.a" "$tmp/inline.o"
"$bin/llvm-nm" --undefined-only -C "$tmp/libzfn.a" > "$tmp/inline.imports"
if grep -E 'libcdsprpc|fastrpc_|remote_(session|handle)|rpcmem_|resident_|adrenotools_|zerofg::| U (vk[A-Z]|dlopen|dlsym)' "$tmp/inline.imports";then
    echo "unexpected dependency in inline client" >&2
    exit 1
fi
"$bin/llvm-nm" --defined-only "$tmp/libzfn.a" > "$tmp/exports"
for entry in open image generate reset close open_progressive generate_progressive open_clocked generate_clocked;do
    grep -q " T zfn_${entry}$" "$tmp/exports"
done
# Publish only complete, checked artifacts. Reusing a build directory
# cannot retain a stale archive member from another configuration.
cp "$src/inline.h" "$tmp/inline.h"
for file in inline.h inline.imports libzfn.a;do
    mv -f "$tmp/$file" "$out/$file"
done
