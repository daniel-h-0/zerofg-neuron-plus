#!/usr/bin/env bash
# baselines.sh BINDIR SEQROOT OUTROOT [SEQUENCE ...]: the arms every candidate is held against.
set -euo pipefail
b=$1 s=$2 o=$3; shift 3; [ $# -gt 0 ] || set -- $(cd "$s" && ls -d *_* | grep -v _off)
for q; do
    echo "$b/chain_v6|$s/${q}_off|$o/$q/spat.rgba|temporal=0"      # jitter off, spatial ZeroSR: the floor
    echo "$b/chain_v6|$s/$q|$o/$q/jspat.rgba|temporal=0"          # jittered but unresolved: what an unlocked frame shows
    echo "$b/chain_pre|$s/$q|$o/$q/pre.rgba|temporal=1"           # the four-phase resolve before TSR
    echo "$b/chain_v6|$s/$q|$o/$q/v6t0.rgba|tsr=0"
    echo "$b/chain_v6|$s/$q|$o/$q/v6.rgba|tsr=1"
done | xargs -P "${THOR_JOBS:-6}" -d '\n' -I{} sh -c 'IFS="|"; set -- $1; ./run_chain.sh "$@"' _ {} 2>&1 | sed "s|$o/||"
