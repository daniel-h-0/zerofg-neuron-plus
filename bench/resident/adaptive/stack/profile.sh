#!/usr/bin/env bash
# Exercise a checked motion handoff in a 720p whole-frame worker.
# All intermediate files, including the two inputs, stay in scratch.
set -euo pipefail
usage() {
    echo "usage: profile.sh SDK SCRATCH_PARENT CLIP.rgba FIRST SECOND FACTOR MODE" >&2
    exit 2
}
(( $# == 7 )) || usage
src=$(cd "$(dirname "$0")" && pwd)
root=$(realpath -e -- "$src/../../../..")
rpc="$root/rpc"
sr=$(realpath -e -- "${ZEROSR:-$root/../ZeroSR}")
[[ -f $sr/shared_motion/neuron_pair.h ]] || { echo "Set ZEROSR to the ZeroSR checkout" >&2; exit 2; }
sdk=$(realpath -e -- "$1")
parent=$(realpath -e -- "$2")
clip=$(realpath -e -- "$3")
first=$4
second=$5
factor=$6
mode=$7
pool=${PAIR_POOL:-0}
passes=${PAIR_PASSES:-4}
[[ $parent != / && -d $parent && -f $clip ]] || usage
[[ $first =~ ^(0|[1-9][0-9]{0,8})$ && $second =~ ^[1-9][0-9]{0,8}$ ]] || usage
(( second > first )) || usage
[[ $pool =~ ^[01]$ && $passes =~ ^[24]$ && $factor =~ ^[234]$ ]] || usage
[[ $mode =~ ^[1-9][0-9]$ && $mode -ge 55 ]] || usage
timing=()
case ${SIM_TIMING:-0} in
    0) label="functional model counters";;
    1) label="timing model cycles"; timing=(--timing);;
    *) usage;;
esac
work=$(mktemp -d "$parent/pair.XXXXXXXX")
trap 'if [[ $(realpath -e -- "$work") == "$parent"/pair.???????? ]]; then rm -r -- "$work"; fi' EXIT
bytes=$((720*1280*4))
for index in "$first" "$second"; do
    dd if="$clip" bs="$bytes" skip="$index" count=1 status=none >> "$work/input.bin"
done
[[ $(wc -c < "$work/input.bin") == $((2*bytes)) ]] || { echo "missing endpoint" >&2; exit 3; }

common=(-I"$root" -I"$sr/shared_motion" -std=c++17 -O3 -Wall -DRESIDENT_HEIGHT=720 -DPAIR_POOL="$pool")
g++ "${common[@]}" -Wextra -Werror "$src/profile.cpp" -o "$work/host"
"$work/host" "$work/input.bin" "$work/ids.bin" "$work/ref.bin" "$factor" "$mode" "$passes"
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
cxx=${tools[0]}/bin/hexagon-clang++
qurt=$sdk/rtos/qurt/computev73
flags=(-mv73 -G0 -fpic -mhvx -mhvx-length=128B -D__V_DYNAMIC__ -fno-exceptions -fno-rtti
       -I"$qurt/include/qurt" -I"$qurt/include/posix" -I"$sdk/incs" -I"$sdk/incs/stddef" -I"$rpc")
"$cxx" "${common[@]}" "${flags[@]}" -c "$src/profile.cpp" -o "$work/profile.o"
"$cxx" "${common[@]}" "${flags[@]}" -c "$rpc/tf_pool.cpp" -o "$work/pool.o"
"$cxx" -mv73 -G0 -fpic -shared -Wl,-Bsymbolic -o "$work/profile.so" -nodefaultlibs \
    "$work/profile.o" "$work/pool.o" -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic
sed 's/\r$//' "$rpc/frame_sim.sh" > "$work/sim.sh"
echo "$label pool=$pool    mode factor pass export cut separate ready pack clean available plan draw total"
TMPDIR=/tmp bash "$work/sim.sh" run "$sdk" "$work/profile.so" "$work" "${timing[@]}" \
    input.bin ids.bin got.bin "$factor" "$mode" "$passes"
python3 -B "$src/pair.py" "$work/input.bin" --check "$work/ref.bin" "$work/got.bin"
