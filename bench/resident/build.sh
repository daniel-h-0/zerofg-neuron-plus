#!/usr/bin/env bash
# build.sh output sdk zerofg direct_library adrenotools loader_dir
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
out=$(realpath "$1")
sdk=$(realpath "$2")
rpc=$(realpath "$src/../../rpc")
source "$src/hexagon.sh"
[[ -x "$bin/hexagon-clang" ]] || { echo "Missing $bin/hexagon-clang" >&2; exit 2; }
ndk="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
height=${RESIDENT_HEIGHT:-720}
case "$height" in 720|1080) ;; *) echo "unsupported resident height" >&2; exit 2;; esac
inc=(-I"$sdk/incs" -I"$sdk/incs/stddef" -I"$out")
"$sdk/ipc/fastrpc/qaic/Ubuntu/qaic" -mdll "${inc[@]}" -o "$out" "$src/resident.idl"
inc+=("-DRESIDENT_HEIGHT=$height")
dsp=(-m"$arch" -G0 -fpic -O3 -D__V_DYNAMIC__ -I"$qurt/include/qurt" -I"$qurt/include/posix" "${inc[@]}" -I"$rpc")
"$bin/hexagon-clang" "${dsp[@]}" -c "$out/resident_skel.c" -o "$out/skel.o"
for unit in "$src/worker" "$rpc/tf_pool" "$rpc/tf_power";do
    "$bin/hexagon-clang++" "${dsp[@]}" -std=c++17 -mhvx -mhvx-length=128B -fno-exceptions -fno-rtti \
        -c "$unit.cpp" -o "$out/$(basename "$unit").o"
done
# Keep the PLT order stable across links of the same object files.
"$bin/hexagon-clang++" -m"$arch" -G0 -fpic -shared -Wl,-no-threads -Wl,-Bsymbolic -Wl,-soname=libresident_skel.so \
    "$out/"{skel,worker,tf_pool,tf_power}.o -nodefaultlibs -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc \
    -Wl,-Bdynamic -o "$out/libresident_skel.so"
inc+=(-I"$sdk/ipc/fastrpc/rpcmem/inc")
"$ndk/aarch64-linux-android33-clang" -O2 -fPIE -ffile-prefix-map="$out"=. "${inc[@]}" -c "$out/resident_stub.c" -o "$out/stub.o"
# A standalone worker needs only the SDK and NDK.
# The owner binds FastRPC lazily through cdsprpc_dl.c (including Android's
# exported "sphal" namespace) so it carries no DT_NEEDED for libcdsprpc.so.
build_owner() {
    "$ndk/aarch64-linux-android33-clang" -O2 -fPIE -ffile-prefix-map="$out"=. "${inc[@]}" \
        -c "$src/present/link/cdsprpc_dl.c" -o "$out/cdsprpc_dl.o"
    "$ndk/aarch64-linux-android33-clang++" -std=c++20 -O2 -fPIE "${inc[@]}" \
        "$src/present/link/owner.cpp" "$out/stub.o" "$out/cdsprpc_dl.o" \
        -pie -static-libstdc++ -landroid -ldl -llog -o "$out/owner"
    "$ndk/llvm-readelf" --dynamic --dyn-syms "$out/owner" > "$out/owner.imports"
    if grep -E 'NEEDED.*libcdsprpc|UND.*(fastrpc_|remote_(session|handle)|rpcmem_)' "$out/owner.imports"; then
        echo "unexpected direct FastRPC dependency in owner" >&2
        exit 1
    fi
}
if [[ ${RESIDENT_WORKER_ONLY:-0} = 1 ]]; then
    build_owner
    exit 0
fi
host=()
surface=${RESIDENT_SURFACE:-0}
if [[ ${RESIDENT_PRESENTER:-0} = 1 || $surface = 1 ]]; then
    # Compile against the checked-out kit's real callback types.
    mkdir -p "$out/xenia/ui/vulkan"
    cp "$3/host/presenter"/zerofg_*.h "$out/xenia/ui/vulkan/"
    inc+=(-DRESIDENT_PRESENTER -DVK_USE_PLATFORM_ANDROID_KHR -I"$3/host/portable/include")
    units=(host portable_device)
    if [[ $surface = 1 ]]; then
        # Apply only to an exported source file, even inside an unrelated Git checkout.
        # A repeated build always starts from a fresh, normalized copy of the kit.
        presenter=host/presenter/zerofg_independent_presenter.cc
        mkdir -p "$out/host/presenter"
        sed 's/\r$//' "$3/$presenter" >"$out/$presenter"
        # ZeroFG 1.4+ (39c1f44 / PR #19) already includes host-polled observation
        # and synthetic Post gating. Apply host-poll.patch only on older 1.3.0 checkouts.
        if ! grep -q 'A host-polled generator' "$out/$presenter"; then
            sed 's/\r$//' "$src/present/host-poll.patch" |
                patch -d "$out" -p1 --batch --fuzz=0 --forward
        fi
        grep -q 'A host-polled generator' "$out/$presenter"
        grep -q 'Both targeted and ordinary' "$out/$presenter"
        if [[ ${RESIDENT_RAMP:-0} = 1 ]]; then
            sed 's/\r$//' "$src/present/host-ramp.patch" |
                patch -d "$out" -p1 --batch --fuzz=0 --forward
            grep -q 'Budget one more output slot' "$out/$presenter"
        fi
        if [[ ${RESIDENT_DEPTH:-0} = 1 ]]; then
            sed 's/\r$//' "$src/present/host-depth.patch" |
                patch -d "$out" -p1 --batch --fuzz=0 --forward
            grep -q 'covered_until_ns = cutover_floor_ns' "$out/$presenter"
        fi
        inc+=(-DRESIDENT_SURFACE)
        units+=(zerofg_independent_presenter zerofg_main_surface_egress)
        for stage in vert frag; do
            "$ANDROID_NDK_HOME/shader-tools/linux-x86_64/glslc" -O -mfmt=c \
                "$src/present/surface/pass.$stage" -o "$out/$stage.h"
        done
    fi
    for unit in "${units[@]}"; do
        file="$3/host/portable/src/$unit.cc"
        case "$unit" in
            zerofg_independent_presenter) file="$out/$presenter" ;;
            zerofg_main_surface_egress) file="$3/host/presenter/$unit.cc" ;;
        esac
        host+=("$out/$unit.o")
        "$ndk/aarch64-linux-android33-clang++" -std=c++20 -O2 -fPIE "${inc[@]}" \
            -DVK_NO_PROTOTYPES -DFMT_HEADER_ONLY -include cstdlib -I"${FMT_INCLUDE:?fmt include path}" \
            -c "$file" -o "$out/$unit.o"
    done
    if [[ $surface = 1 ]]; then host+=(-lmediandk); fi
fi
"$ndk/aarch64-linux-android33-clang++" -std=c++20 -O3 -fPIE "${inc[@]}" -I"$src/.." -I"$3/include" \
    -DZEROFG_ADRENOTOOLS -I"$5/include" "$src/client.cpp" "${host[@]}" "$4" "$out/stub.o" \
    "$6/libadrenotools.a" "$6/lib/linkernsbypass/liblinkernsbypass.a" -pie -static-libstdc++ \
    -landroid -ldl -llog -L"$sdk/ipc/fastrpc/remote/ship/android_aarch64" -lcdsprpc -o "$out/resident"
if [[ ${RESIDENT_LINK:-0} = 1 ]]; then
    [[ $surface = 1 ]] || { echo "RESIDENT_LINK needs RESIDENT_SURFACE=1" >&2; exit 2; }
    link="$src/present/link"
    bash "$link/build_consumer.sh" "$out/app" "$3"
    "$ndk/aarch64-linux-android33-clang++" -std=c++20 -O2 -fPIE -DRESIDENT_HOST_ONLY \
        -DRESIDENT_HEIGHT="$height" "$link/pause.cpp" -pie -static-libstdc++ -landroid -llog \
        -o "$out/check_pause"
    build_owner
    # Deliberately leave even the generated stub and Qualcomm include
    # directories off this host's link and include paths.
    for app in linked cycle;do
        entry=main
        if [[ $app = cycle ]]; then entry=cycle; fi
        "$ndk/aarch64-linux-android33-clang++" -std=c++20 -O3 -fPIE -DRESIDENT_HEIGHT="$height" \
            -DRESIDENT_HOST_ONLY -DRESIDENT_PRESENTER -DRESIDENT_SURFACE -DVK_USE_PLATFORM_ANDROID_KHR \
            -I"$out" -I"$src/.." -I"$3/host/portable/include" -I"$3/include" -DZEROFG_ADRENOTOOLS \
            -I"$5/include" "$link/$entry.cpp" "$out/app/libzerofg_hexagon.a" "${host[@]}" "$4" \
            "$6/libadrenotools.a" "$6/lib/linkernsbypass/liblinkernsbypass.a" -pie -static-libstdc++ \
            -landroid -ldl -llog -o "$out/$app"
        "$ndk/llvm-readelf" --dynamic --dyn-syms "$out/$app" > "$out/$app.imports"
        if grep -E 'libcdsprpc|fastrpc_|remote_session_control|rpcmem_|resident_process' "$out/$app.imports"; then
            echo "unexpected FastRPC dependency in the host" >&2
            exit 1
        fi
    done
fi
