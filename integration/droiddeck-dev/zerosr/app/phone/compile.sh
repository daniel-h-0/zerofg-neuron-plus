#!/usr/bin/env bash
# Offline, Ubuntu x86_64. KIT contains both quantized plans, without any device data.
set -euo pipefail
: "${SDK:?QAIRT root}" "${HEX:?Hexagon SDK root}" "${KIT:?suite inputs}" "${OUT:?fresh output directory}"
: "${NEURON:?Neuron+ source root}" "${MODEL:?selftest_model.cpp}"
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
# Verify the host toolchain and both graph plans before the slower DSP build.
# v81 leaves HVX and VTCM at their defaults. SR_BORDER=edge builds the control.
bash "$(dirname "$0")/../../suite/compile_sr.sh" v81 "${SR_BORDER:-symmetric}"
tools="$HEX/tools/HEXAGON_Tools/19.0.04/Tools/bin"
src="$NEURON/bench/resident"
rpc="${RPC:-$NEURON/rpc}"
qurt="$HEX/rtos/qurt/computev81/include"
for h in 720 1080; do
    d="$OUT/$h"
    mkdir -p "$d"
    inc=(-I"$HEX/incs" -I"$HEX/incs/stddef" -I"$d")
    "$HEX/ipc/fastrpc/qaic/Ubuntu/qaic" -mdll "${inc[@]}" -o "$d" "$src/resident.idl"
    flags=(-mv81 -G0 -fpic -O3 -D__V_DYNAMIC__ -I"$qurt/qurt" -I"$qurt/posix" "${inc[@]}" -DRESIDENT_HEIGHT="$h" -I"$rpc")
    "$tools/hexagon-clang" "${flags[@]}" -c "$d/resident_skel.c" -o "$d/skel.o"
    for unit in "$src/worker" "$rpc/tf_pool" "$rpc/tf_power"; do
        "$tools/hexagon-clang++" "${flags[@]}" -std=c++17 -mhvx -mhvx-length=128B -fno-exceptions -fno-rtti \
            -c "$unit.cpp" -o "$d/$(basename "$unit").o"
    done
    "$tools/hexagon-clang++" -mv81 -G0 -fpic -shared -Wl,-no-threads -Wl,-Bsymbolic -Wl,-soname=libresident_skel.so \
        "$d/"{skel,worker,tf_pool,tf_power}.o -nodefaultlibs -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc \
        -Wl,-Bdynamic -o "$d/libresident_skel.so"
done
