#!/usr/bin/env bash
# Host proof of the worker's shared motion slot. Needs g++ and python3,
# no SDK and no device. BASE_WORKER is worker.cpp from before the slot:
#   git show 72450cc0:tools/thor-npu/zerofg/bench/resident/worker.cpp
# For every case it runs the same pairs three times (that worker, this
# worker with the slot never armed, this worker armed) and requires the
# same pictures, and in the armed run the adapter's record in the slot.
set -euo pipefail
if [[ $# != 2 ]]; then
    echo "usage: bash publish_test.sh NEW_OUTPUT_FOLDER BASE_WORKER" >&2
    exit 2
fi
p=$(cd "$(dirname "$0")" && pwd)
res=$(realpath "$p/../..")
lab=$(realpath "$res/../../../ideas/neural_upscale")
base=$(realpath "$2")
mkdir "$1"
out=$(realpath "$1")
python3 -B "$p/publish_stream.py" "$out/stream.rgba"
g++ -std=c++17 -O3 "$lab/neuron_motion.cpp" -o "$out/neuron_motion"
"$out/neuron_motion" 69 < "$out/stream.rgba" > "$out/motion69.bin"
for arm in base new; do
    mkdir "$out/$arm"
    src="$res/worker.cpp"
    flags=()
    if [[ $arm == base ]]; then
        src="$base"
        flags=(-DPUBLISH_BASE=1)
    fi
    sed '/^#include "AEEStdErr.h"/,/^#include "resident.h"/d' "$src" > "$out/$arm/worker-body.inc"
    g++ -O2 -std=c++17 -DRESIDENT_HEIGHT=720 -I"$out/$arm" -I"$res" -Wall -Wextra -Werror \
        -Wno-unused-function "${flags[@]}" "$p/publish_test.cpp" -o "$out/$arm/test"
done
# Mode, generated pictures, entry point, cache flags, schedule word (0: even).
cases=()
for count in 1 2 3; do
    for mode in 61 65 69 70; do cases+=("$mode $count timed 32 0"); done
    cases+=("70 $count timed 0 0" "70 $count timed 3 0")
    for mode in 69 70; do cases+=("$mode $count clocked 32 0"); done
done
cases+=("70 2 split 3 0" "70 3 split 3 0" "70 1 timed 32 0000030b" "70 2 timed 32 00060207"
        "70 3 timed 32 fe7f01ff" "60 1 timed 32 0")
one() {
    local out=$1 mode=$2 count=$3 entry=$4 cache=$5 schedule=$6
    local id="$mode-x$((count+1))-$entry-c$cache-$schedule"
    local run=("$out/stream.rgba" "$mode" "$count" "$entry" "$cache" "$schedule")
    "$out/base/test" "${run[@]}" off > "$out/$id.base.txt"
    "$out/new/test" "${run[@]}" off > "$out/$id.off.txt"
    "$out/new/test" "${run[@]}" on "$out/motion69.bin" > "$out/$id.on.txt" 2> "$out/$id.on.log"
    cmp "$out/$id.base.txt" "$out/$id.off.txt"
    cmp "$out/$id.base.txt" "$out/$id.on.txt"
    echo "$id: same pictures in $(wc -l < "$out/$id.base.txt") pairs, $(tail -n 1 "$out/$id.on.log")"
}
export -f one
printf '%s\n' "${cases[@]}" | xargs -P "${THOR_JOBS:-1}" -I{} bash -c "set -euo pipefail; one '$out' {}" |
    sort > "$out/summary.txt"
cat "$out/summary.txt"
[[ $(wc -l < "$out/summary.txt") == "${#cases[@]}" ]]
echo "${#cases[@]} cases passed"
# The size the slot does not serve. The 1080p worker must refuse to arm
# and draw what the worker from before the slot draws.
for arm in base new; do
    flags=()
    if [[ $arm == base ]]; then flags=(-DPUBLISH_BASE=1); fi
    g++ -O2 -std=c++17 -DRESIDENT_HEIGHT=1080 -I"$out/$arm" -I"$res" -Wall -Wextra -Werror \
        -Wno-unused-function "${flags[@]}" "$p/publish_size_test.cpp" -o "$out/$arm/test1080"
done
# Mode, generated pictures, entry point, cache flags.
large=("70 1 timed 18" "70 2 timed 18" "70 3 timed 18" "70 1 timed 0" "70 1 timed 2" "70 2 timed 32"
       "70 2 clocked 18" "70 3 split 18" "69 1 clocked 18" "54 1 timed 18" "61 1 timed 10")
size() {
    local out=$1 mode=$2 count=$3 entry=$4 cache=$5
    local id="1080-$mode-x$((count+1))-$entry-c$cache"
    local run=("$out/stream.rgba" "$mode" "$count" "$entry" "$cache")
    "$out/base/test1080" "${run[@]}" off > "$out/$id.base.txt"
    "$out/new/test1080" "${run[@]}" off > "$out/$id.off.txt"
    "$out/new/test1080" "${run[@]}" on > "$out/$id.on.txt" 2> "$out/$id.on.log"
    cmp "$out/$id.base.txt" "$out/$id.off.txt"
    cmp "$out/$id.base.txt" "$out/$id.on.txt"
    echo "$id: same pictures in $(wc -l < "$out/$id.base.txt") pairs, $(tail -n 1 "$out/$id.on.log")"
}
export -f size
printf '%s\n' "${large[@]}" | xargs -P "${THOR_JOBS:-1}" -I{} bash -c "set -euo pipefail; size '$out' {}" |
    sort > "$out/summary1080.txt"
cat "$out/summary1080.txt"
[[ $(wc -l < "$out/summary1080.txt") == "${#large[@]}" ]]
echo "${#large[@]} cases passed at 1080p"
