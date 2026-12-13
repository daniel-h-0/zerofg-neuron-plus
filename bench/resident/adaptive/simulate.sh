#!/usr/bin/env bash
# simulate.sh sdk scratch_dir source.rgba
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
sdk=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
cxx=${tools[0]}/bin/hexagon-clang++
qurt=$sdk/rtos/qurt/computev73
height=${RESIDENT_HEIGHT:-720}
case "$height" in 720|1080) ;; *) echo "unsupported resident height" >&2; exit 2;; esac
head -c "$((height*16/9*height*4*5))" "$3" > "$out/input.bin"
g++ -std=c++17 -DRESIDENT_HEIGHT="$height" -O3 -Wall -Wextra -Werror "$src/test.cpp" -o "$out/host"
"$out/host" "$out/input.bin" "$out/reference.txt"
"$cxx" -mv73 -G0 -fpic -O3 -mhvx -mhvx-length=128B -D__V_DYNAMIC__ -Wall \
    -std=c++17 -DRESIDENT_HEIGHT="$height" -fno-exceptions -fno-rtti -I"$qurt/include/qurt" -I"$qurt/include/posix" \
    -I"$sdk/incs" -I"$sdk/incs/stddef" -c "$src/test.cpp" -o "$out/test.o"
"$cxx" -mv73 -G0 -fpic -shared -Wl,-Bsymbolic -o "$out/test.so" -nodefaultlibs \
    "$out/test.o" -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic
sed 's/\r$//' "$src/../../../rpc/frame_sim.sh" > "$out/sim.sh"
TMPDIR=/tmp bash "$out/sim.sh" run "$sdk" "$out/test.so" "$out" input.bin sim.txt
diff -u "$out/reference.txt" "$out/sim.txt"
echo "Grid, motion and output hashes match"
