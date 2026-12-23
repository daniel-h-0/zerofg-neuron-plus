#!/usr/bin/env bash
# WSL/Linux. Never access a device. Run in a unique directory under a scratch parent.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
sdk=$(realpath "$1")
mkdir -p "$2"
parent=$(realpath "$2")
work=$(mktemp -d "$parent/five.XXXXXXXX")
[[ "$work" == "$parent"/five.???????? && -d "$work" && ! -L "$work" ]] || exit 2
trap 'rm -rf -- "$work"' EXIT
rpc=$(realpath "$src/../../../../../../flow/rpc")
g++ -std=c++17 -O3 -Wall -Wextra -Werror "$src/bench.cpp" -o "$work/host"
"$work/host" "$work/host.bin"
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
cxx=${tools[0]}/bin/hexagon-clang++
qurt=$sdk/rtos/qurt/computev73
"$cxx" -mv73 -G0 -fpic -O3 -mhvx -mhvx-length=128B -D__V_DYNAMIC__ -Wall -Wextra -Werror \
    -std=c++17 -fno-exceptions -fno-rtti -I"$qurt/include/qurt" -I"$qurt/include/posix" \
    -I"$sdk/incs" -I"$sdk/incs/stddef" -c "$src/bench.cpp" -o "$work/pair.o"
"$cxx" -mv73 -G0 -fpic -shared -Wl,-Bsymbolic -o "$work/pair.so" -nodefaultlibs \
    "$work/pair.o" -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic
sed 's/\r$//' "$rpc/frame_sim.sh" > "$work/sim.sh"
TMPDIR=/tmp bash "$work/sim.sh" run "$sdk" "$work/pair.so" "$work" --timing dsp.bin
cmp "$work/host.bin" "$work/dsp.bin"
echo "Seeded, discontinuous and sustained signatures match"
