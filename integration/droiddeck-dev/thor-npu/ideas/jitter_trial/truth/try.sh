#!/bin/sh
# try.sh ROOT ARM [proto options ...]: one prototype variant over every sequence (or those in $Q), then its scores.
set -eu
r=$1 arm=$2; shift 2; here=$(cd "$(dirname "$0")" && pwd); [ -d "$r/shm" ] || mkdir -p "$r/shm"
for q in ${Q:-$(cd "$r/seq" && ls -d *_* | grep -v _off)}; do echo "$q"; done | xargs -P 5 -I{} sh -c 'q=$1 r=$2 h=$3 a=$4; shift 4; mkdir -p "$r/out/$q"; "$r/bin/proto" "${P:-$h/proto}" "$r/seq/$q" "$r/out/$q/$a.rgba" spat="$r/single/$q.rgba" "$@" 2>&1 || echo FAILED $q' _ {} "$r" "$here" "$arm" "$@" >"$r/shm/$arm.log" || true; ! grep FAILED -B9 "$r/shm/$arm.log"
[ -n "${V:-}" ] && sed "s|$r/out/||" "$r/shm/$arm.log" || true
