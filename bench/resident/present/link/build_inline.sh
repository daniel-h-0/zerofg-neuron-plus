#!/usr/bin/env bash
# build_inline.sh OUT [timing]
# Build an NDK-only library for a host that already owns its scheduler.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
bin="${ANDROID_NDK_HOME:?select the Android NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin"
if [[ $# != 1 && ( $# != 2 || ${2:-} != timing ) ]];then
    echo "expected OUT [timing]" >&2
    exit 2
fi
out=$1
flags=()
headers=(inline.h)
if [[ ${2:-} == timing ]];then
    out=$out/timing
    flags=(-DZFN_PAIR_TIMING)
    headers+=(timing.h)
fi
mkdir -p "$out"
out=$(realpath "$out")
tmp=$(mktemp -d "$out/build.XXXXXXXX")
trap 'rm -f -- "$tmp/inline.o" "$tmp/exports" "$tmp/libzfn.a" "$tmp/inline.imports" "$tmp/inline.h" "$tmp/timing.h"; rmdir "$tmp"' EXIT

"$bin/aarch64-linux-android33-clang" -std=c11 -pedantic -Werror -Wall -Wextra \
    "${flags[@]}" -I"$src" -x c -fsyntax-only - <<'EOF'
#include "inline.h"
int submit(zfn_session *session,const zfn_pair *pair){return zfn_generate(session,pair);}
#ifdef ZFN_PAIR_TIMING
#include "timing.h"
int timing(const zfn_session *session,zfn_pair_timing *sample){return zfn_last_timing(session,sample);}
#endif
int early(zfn_session *session,const zfn_pair *pair,zfn_ready ready,void *ctx){
    return zfn_generate_progressive(session,pair,ready,ctx);
}
int source(zfn_session *s,const zfn_pair *pair,uint64_t a,uint64_t b){
    return zfn_generate_clocked(s,pair,a,b,0,0);
}
EOF
"$bin/aarch64-linux-android33-clang++" -std=c++20 -O3 -fPIC -DRESIDENT_HOST_ONLY \
    "${flags[@]}" -Wall -Wextra -Werror -I"$src/../../.." -c "$src/inline.cpp" -o "$tmp/inline.o"
"$bin/llvm-ar" rcsD "$tmp/libzfn.a" "$tmp/inline.o"
"$bin/llvm-nm" --undefined-only -C "$tmp/libzfn.a" > "$tmp/inline.imports"
if grep -E 'libcdsprpc|fastrpc_|remote_(session|handle)|rpcmem_|resident_|adrenotools_|zerofg::| U (vk[A-Z]|dlopen|dlsym)' "$tmp/inline.imports";then
    echo "unexpected dependency in inline client" >&2
    exit 1
fi
"$bin/llvm-nm" --defined-only "$tmp/libzfn.a" > "$tmp/exports"
for entry in open open_cached image generate reset close open_progressive generate_progressive open_clocked generate_clocked;do
    grep -q " T zfn_${entry}$" "$tmp/exports"
done
if [[ ${2:-} == timing ]];then
    grep -q ' T zfn_last_timing$' "$tmp/exports"
elif grep -q ' T zfn_last_timing$' "$tmp/exports";then
    echo "unexpected timing extension in default client" >&2
    exit 1
fi
# Publish only complete, checked artifacts. Reusing a build directory
# cannot retain a stale archive member from another configuration.
for file in "${headers[@]}";do cp "$src/$file" "$tmp/$file";done
for file in "${headers[@]}" inline.imports libzfn.a;do
    mv -f "$tmp/$file" "$out/$file"
done
