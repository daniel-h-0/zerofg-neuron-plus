#!/bin/sh
# try.sh ROOT ARM [proto options ...]: one prototype variant over every sequence (or those in $Q).
set -eu
r=$1 arm=$2; shift 2; here=$(cd "$(dirname "$0")" && pwd); [ -d "$r/shm" ] || mkdir -p "$r/shm"
for q in ${Q:-$(cd "$r/seq" && ls -d *_* | grep -v _off)}; do echo "$q"; done | xargs -P "${THOR_JOBS:-5}" -I{} sh -c 'q=$1 r=$2 h=$3 a=$4; shift 4; mkdir -p "$r/out/$q"; "$r/bin/proto" "${P:-$h/proto}" "$r/seq/$q" "$r/out/$q/$a.rgba" spat="$r/single/$q.rgba" "$@" 2>&1 || { rm -f "$r/out/$q/$a.rgba"; echo FAILED $q; }' _ {} "$r" "$here" "$arm" "$@" >"$r/shm/$arm.log" || true
[ -z "${V:-}" ] || sed "s|$r/out/||" "$r/shm/$arm.log"
if grep FAILED -B9 "$r/shm/$arm.log"; then exit 1; fi
