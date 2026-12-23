#!/usr/bin/env bash
set -euo pipefail
p=$(cd "$(dirname "$0")" && pwd)
rpc=$(realpath "$p/../../../../../../../flow/rpc")
sdk=$(realpath "$1")
mkdir "$2"
d=$(realpath "$2")
source_file=pool.cpp
arch=v73
selector=()
if [[ ${3:-} == --detail ]]; then selector=(-DZFG_DETAIL=1); fi
if [[ ${3:-} == --matched ]]; then selector=(-DZFG_POOL_MATCHED=1); fi
if [[ ${3:-} == --control ]]; then
    source_file=pool_control.cpp
else
    if [[ ${3:-} == --sparse || ${#selector[@]} -gt 0 ]]; then
        source_file=sparse/pool.cpp
        arch=${4:-v73}
        [[ $arch == v73 || $arch == v81 ]]
    fi
    g++ -O3 -std=c++17 -DRESIDENT_HEIGHT=1080 "${selector[@]}" -Wall -Wextra -Werror "$p/$source_file" -o "$d/host"
    "$d/host" "$d/host.bin"
fi
t=("$sdk"/tools/HEXAGON_Tools/*/Tools)
cxx=${t[0]}/bin/hexagon-clang++
qurt="$sdk/rtos/qurt/compute$arch/include"
flags=(-m"$arch" -G0 -fpic -O3 -mhvx -mhvx-length=128B -D__V_DYNAMIC__ -DRESIDENT_HEIGHT=1080 -std=c++17 -fno-exceptions -fno-rtti
    -I"$qurt/qurt" -I"$qurt/posix" -I"$sdk/incs" -I"$sdk/incs/stddef" -I"$rpc")
"$cxx" "${flags[@]}" -c "$rpc/tf_pool.cpp" -o "$d/tf_pool.o"
"$cxx" "${flags[@]}" "${selector[@]}" -c "$p/$source_file" -o "$d/pool.o"
"$cxx" -m"$arch" -G0 -fpic -shared -Wl,-Bsymbolic -o "$d/pool.so" -nodefaultlibs \
    "$d/pool.o" "$d/tf_pool.o" -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic
sed -e 's/\r$//' -e "s/v73/$arch/g" "$rpc/frame_sim.sh" > "$d/sim.sh"
TMPDIR=/tmp bash "$d/sim.sh" run "$sdk" "$d/pool.so" "$d" --timing dsp.bin > "$d/trace.txt" 2>&1 || { tail -n 20 "$d/trace.txt"; exit 1; }
grep -E "pool pass=|sparse pass=|control |Main\(\) returned|Total:|Err:" "$d/trace.txt"
grep -Fq 'Main() returned 0:' "$d/trace.txt"
if [[ $source_file == pool_control.cpp ]]; then
    grep -Fq 'control pool destroyed' "$d/trace.txt"
    exit 0
fi
cmp "$d/host.bin" "$d/dsp.bin"
echo "4-worker signatures match"
