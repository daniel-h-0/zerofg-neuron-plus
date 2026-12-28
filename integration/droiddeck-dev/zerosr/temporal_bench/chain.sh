#!/usr/bin/env bash
# chain.sh SHADER_TOOLS ROOT ARM [chain_replay arguments]: rebuild the shaders and the real
# chain from the working tree, then replay every sequence of ROOT/seq (or of $Q) into ARM.
set -euo pipefail; cd "$(dirname "$0")"; t=$1 r=$2 a=$3; shift 3
log=$(./regen.sh "$t" "$r/shm/spv" 2>&1) || { echo "$log" | tail -15; exit 1; }
./build_chain.sh "$r/dd/app/src/main/cpp" "$r/bin/chain_$a"
for q in ${Q:-$(cd "$r/seq" && ls -d *_* | grep -v _off)}; do echo "$q"; done |
    xargs -P "${THOR_JOBS:-5}" -I{} sh -c 'q=$1 r=$2 a=$3; shift 3; ./run_chain.sh "$r/bin/chain_$a" "$r/seq/$q" "$r/out/$q/$a.rgba" "$@"' _ {} "$r" "$a" "$@" 2>&1 | sed "s|$r/out/||"
