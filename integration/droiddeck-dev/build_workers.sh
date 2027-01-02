#!/usr/bin/env bash
# build_workers.sh OUT
# Build the Neuron+ owners and HVX workers in the form the development app packages them:
# OUT/owner720, OUT/owner1080 (Android arm64) and OUT/v73|v81/720|1080/libresident_skel.so.
# Run from a clean export created by prepare_engine.py.
# Needs ANDROID_NDK_HOME (Linux NDK) and HEXAGON_SDK_ROOT (Linux Hexagon SDK 6.4.0.2).
# ARCHS selects the DSP targets (default "v73 v81").
set -euo pipefail
[[ $# == 1 ]] || { echo "expected OUT or --check" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
src="$root/bench/resident"
rpc="$root/rpc"
stack="$root/integration/droiddeck/workers/owner_stack_init.cpp"   # part of the snapshot
# One token from each recipe step: neuron.patch, engine-since-zero-02.patch and the copied files.
rpcdl="$here/cdsprpc_dl.c"   # prepare_engine.py copies it from the standalone client
if ! grep -q "latest_mode=70;" "$src/adaptive/modes.h" ||
   ! grep -q ZFN_CACHE_PAIR "$src/present/link/inline.h" || ! grep -q ZFN_PAIR_TIMING "$src/present/link/inline.cpp" ||
   ! test -f "$src/present/link/timing.h" || ! test -f "$rpcdl"; then
    echo "use the mode 70 snapshot from prepare_engine.py (README.md)" >&2
    exit 2
fi
if [[ $1 == --check ]]; then exit 0; fi
sdk=$(realpath "${HEXAGON_SDK_ROOT:?select the Hexagon SDK}")
ndk="${ANDROID_NDK_HOME:?select the Android NDK}/toolchains/llvm/prebuilt/linux-x86_64/bin"
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
bin=${HEXAGON_BIN:-${tools[0]}/bin}
for driver in hexagon-clang hexagon-clang++; do
    if [[ ! -x "$bin/$driver" ]]; then
        echo "Missing $bin/$driver. Set HEXAGON_BIN to the SDK compiler directory." >&2
        exit 2
    fi
done
export PATH="$bin:$PATH"
mkdir -p "$1"
out=$(realpath "$1")
for h in 720 1080; do
    gen="$out/gen/$h"
    mkdir -p "$gen"
    inc=(-I"$sdk/incs" -I"$sdk/incs/stddef" -I"$gen")
    "$sdk/ipc/fastrpc/qaic/Ubuntu/qaic" -mdll "${inc[@]}" -o "$gen" "$src/resident.idl"
    inc+=("-DRESIDENT_HEIGHT=$h")
    for arch in ${ARCHS:-v73 v81}; do
        case "$arch" in v73|v81) ;; *) echo "unsupported DSP target $arch" >&2; exit 2;; esac
        d="$out/$arch/$h"
        mkdir -p "$d"
        qurt="$sdk/rtos/qurt/compute$arch/include"
        dsp=(-m"$arch" -G0 -fpic -O3 -D__V_DYNAMIC__ -I"$qurt/qurt" -I"$qurt/posix" "${inc[@]}" -I"$rpc")
        "$bin/hexagon-clang" "${dsp[@]}" -c "$gen/resident_skel.c" -o "$d/skel.o"
        for unit in "$src/worker" "$rpc/tf_pool" "$rpc/tf_power"; do
            "$bin/hexagon-clang++" "${dsp[@]}" -std=c++17 -mhvx -mhvx-length=128B -fno-exceptions -fno-rtti \
                -c "$unit.cpp" -o "$d/$(basename "$unit").o"
        done
        # Tools 19.0.04 can reorder PLT entries when linking identical objects
        # in parallel. Serialize just the host link. Fresh worker.o builds may
        # still differ, so retain the packaged binaries used for device tests.
        "$bin/hexagon-clang++" -m"$arch" -G0 -fpic -shared -Wl,-no-threads -Wl,-Bsymbolic -Wl,-soname=libresident_skel.so \
            "$d/"{skel,worker,tf_pool,tf_power}.o -nodefaultlibs -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc \
            -Wl,-Bdynamic -o "$d/libresident_skel.so"
    done
    # The owner is the same for both DSP targets. owner_stack_init.cpp raises the FastRPC
    # thread stack to 128 KiB before the first call; the app's owners link it.
    inc+=(-I"$sdk/ipc/fastrpc/rpcmem/inc")
    "$ndk/aarch64-linux-android33-clang" -O2 -fPIE "${inc[@]}" "-fmacro-prefix-map=$gen=neuron_fg/$h" \
        -c "$gen/resident_stub.c" -o "$gen/stub.o"
    "$ndk/aarch64-linux-android33-clang" -O2 -fPIE -Wall -Wextra -Werror "${inc[@]}" \
        -c "$rpcdl" -o "$gen/cdsprpc_dl.o"
    "$ndk/aarch64-linux-android33-clang++" -std=c++20 -O2 -fPIE "${inc[@]}" \
        "$src/present/link/owner.cpp" "$stack" "$gen/"{stub,cdsprpc_dl}.o -pie -static-libstdc++ \
        -landroid -llog -ldl -o "$out/owner$h"
    # zero_child.h gives these programs their own folder only. They load FastRPC
    # themselves, so a direct dependency would stop them before main.
    "$ndk/llvm-readelf" --dynamic "$out/owner$h" > "$gen/owner.needed"
    if grep -q libcdsprpc "$gen/owner.needed"; then
        echo "owner$h links libcdsprpc.so directly" >&2
        exit 1
    fi
done
