#!/usr/bin/env bash
# Host proof of the owner's lazy FastRPC binding. No SDK runtime, driver or device.
# check_cdsprpc_dl.sh INCLUDE_FLAG...   folders with remote.h, rpcmem.h and AEEStdErr.h
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
cc=("${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror "$@")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/"{lib,partial}
"${cc[@]}" -shared -fPIC -DMOCK "$here/check_cdsprpc_dl.c" -o "$work/late.so"
"${cc[@]}" -shared -fPIC -DMOCK -DPARTIAL "$here/check_cdsprpc_dl.c" -o "$work/partial/libcdsprpc.so"
"${cc[@]}" "$here/cdsprpc_dl.c" "$here/check_cdsprpc_dl.c" -ldl -pthread -o "$work/check"
run() {
    local folder=$1 lines=$2
    shift 2
    LD_LIBRARY_PATH=$work/$folder "$work/check" "$@" 2> "$work/log" || { cat "$work/log" >&2; return 1; }
    [[ $(wc -l < "$work/log") == "$lines" && $(grep -c '^FastRPC unavailable: .*libcdsprpc\.so' "$work/log") == "$lines" ]] ||
        { echo "expected $lines reasons:" >&2; cat "$work/log" >&2; return 1; }
}
run lib 1 "$work/late.so" "$work/lib/libcdsprpc.so"
run partial 2 partial
grep -q 'has no fastrpc_mmap$' "$work/log"
grep -q 'has no rpcmem_free$' "$work/log"
run lib 0
echo "FastRPC binding: absent, partial and complete libraries behave"
