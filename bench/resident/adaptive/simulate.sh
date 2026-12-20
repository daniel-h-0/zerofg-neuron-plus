#!/usr/bin/env bash
# simulate.sh sdk scratch_dir source.rgba|--search
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
sdk=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
source "$src/../hexagon.sh"
height=${RESIDENT_HEIGHT:-720}
case "$height" in 720|1080) ;; *) echo "unsupported resident height" >&2; exit 2;; esac
args=()
if [[ $3 == --search ]]; then
    test_source="$src/check_search.cpp"
else
    test_source="$src/test.cpp"
    head -c "$((height*16/9*height*4*5))" "$3" > "$out/input.bin"
    args=(input.bin)
fi
g++ -std=c++17 -DRESIDENT_HEIGHT="$height" -O3 -Wall -Wextra -Werror "$test_source" -o "$out/host"
(cd "$out"; ./host "${args[@]}" reference.txt)
"$cxx" -m"$arch" -G0 -fpic -O3 -mhvx -mhvx-length=128B -D__V_DYNAMIC__ -Wall \
    -std=c++17 -DRESIDENT_HEIGHT="$height" -fno-exceptions -fno-rtti -I"$qurt/include/qurt" -I"$qurt/include/posix" \
    -I"$sdk/incs" -I"$sdk/incs/stddef" -c "$test_source" -o "$out/test.o"
"$cxx" -m"$arch" -G0 -fpic -shared -Wl,-Bsymbolic -o "$out/test.so" -nodefaultlibs \
    "$out/test.o" -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic
sed 's/\r$//' "$src/../../../rpc/frame_sim.sh" > "$out/sim.sh"
THOR_SIM_ARCH="$arch" TMPDIR=/tmp bash "$out/sim.sh" run "$sdk" "$out/test.so" "$out" "${args[@]}" sim.txt
diff -u "$out/reference.txt" "$out/sim.txt"
echo "$arch ${height}p scalar and HVX hashes match"
