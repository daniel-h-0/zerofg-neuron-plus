#!/usr/bin/env bash
# Compare the ordinary scalar path with the v73 worker pool in QuRT.
# profile.sh SDK SCRATCH_PARENT RGBA8 FIRST_FRAME GAP MODE [MODE ...]
set -euo pipefail
usage() {
    echo "usage: profile.sh SDK SCRATCH_PARENT RGBA8 FIRST_FRAME GAP MODE [MODE ...]" >&2
    exit 2
}
(( $# >= 6 )) || usage
src=$(cd "$(dirname "$0")" && pwd)
rpc=$(realpath "$src/../../../rpc")
sdk=$(realpath -- "$1")
parent=$(realpath -- "$2")
clip=$(realpath -- "$3")
first=$4
gap=$5
shift 5
height=${RESIDENT_HEIGHT:-720}
workers=${SIM_WORKERS:-4}
layout=${SIM_LAYOUT:-2}
[[ $parent != / && ( $height == 720 || $height == 1080 ) ]] || usage
[[ $workers =~ ^[1-4]$ && $layout =~ ^[012]$ && $gap =~ ^[234]$ ]] || usage
[[ $first =~ ^(0|[1-9][0-9]{0,8})$ && -d $parent && -f $clip ]] || usage
for mode in "$@"; do [[ $mode =~ ^[1-9][0-9]$ && $mode -ge 55 ]] || usage; done
pixels=${SIM_PIXELS:-0}
[[ $pixels =~ ^[01]$ ]] || usage
timing=()
case ${SIM_TIMING:-0} in
    0) label="functional model counters";;
    1) label="timing model cycles"; timing=(--timing);;
    *) usage;;
esac
# Keep simultaneous runs independent. Do not retain any source frames.
work=$(mktemp -d "$parent/worker.XXXXXXXX")
trap 'if [[ $(realpath -e -- "$work") == "$parent"/worker.???????? ]]; then rm -r -- "$work"; fi' EXIT
bytes=$((height*16/9*height*4))
for index in "$first" "$((first+gap))"; do
    dd if="$clip" bs="$bytes" skip="$index" count=1 status=none >> "$work/input.bin"
done
[[ $(wc -c < "$work/input.bin") == $((2*bytes)) ]] || { echo "missing endpoint" >&2; exit 3; }
args=("$gap" "$workers" "$layout" "$@")
common=(-std=c++17 -O3 -Wall -DRESIDENT_HEIGHT="$height")
if (( pixels )); then
    g++ "${common[@]}" -Wextra -Werror "$src/profile_compare.cpp" -o "$work/compare"
    common+=(-DZR_COMPARE_PIXELS)
fi
g++ "${common[@]}" -Wextra -Werror "$src/profile.cpp" -o "$work/host"
"$work/host" "$work/input.bin" "$work/reference.txt" "${args[@]}"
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
echo "$label    height gap mode workers layout prepare coarse fit copy plan draw total"
TMPDIR=/tmp bash "$work/sim.sh" run "$sdk" "$work/profile.so" "$work" "${timing[@]}" \
    input.bin sim.txt "${args[@]}"
if (( pixels )); then
    "$work/compare" "$work/reference.txt" "$work/sim.txt" "$gap" "$@"
    exit 0
fi
diff -u "$work/reference.txt" "$work/sim.txt"
cat "$work/sim.txt"
echo "Worker and scalar hashes match"
