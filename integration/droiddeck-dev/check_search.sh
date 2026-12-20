#!/usr/bin/env bash
# Compare the pinned worker's search against the same scalar oracle as standalone.
set -euo pipefail
[[ $# == 2 ]] || { echo "usage: bash check_search.sh PREPARED_ENGINE NEW_OUTPUT" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
engine=$(realpath "$1")
sdk=${HEXAGON_SDK_ROOT:?select the Hexagon SDK}
bash "$engine/integration/droiddeck-dev/build_workers.sh" --check

# Check the shared code before simulating. The surrounding pipelines intentionally
# differ (mode 70 vs 71). Never overlay a newer algorithm on the staged tree.
for file in engine.h adaptive/{bank,compass,consensus,meridian,overlap,pyramid,turn,view}.h;do
    cmp "$repo/bench/resident/$file" "$engine/bench/resident/$file"
done
mkdir -p -- "$(dirname "$2")"
mkdir -- "$2"
out=$(realpath "$2")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp/bench" "$tmp/rpc"
cp -R "$engine/bench/resident" "$tmp/bench/"
cp "$repo/bench/resident/hexagon.sh" "$tmp/bench/resident/"
cp "$repo/rpc/frame_sim.sh" "$tmp/rpc/"
a="$tmp/bench/resident/adaptive"
cp "$repo/bench/resident/adaptive/"{simulate.sh,check_search.cpp} "$a/"
for arch in v73 v81; do
    for height in 720 1080; do
        RESIDENT_ARCH="$arch" RESIDENT_HEIGHT="$height" \
            bash "$a/simulate.sh" "$sdk" "$out/$arch-$height" --search
    done
done
