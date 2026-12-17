#!/usr/bin/env bash
# Offline, Ubuntu x86_64. KIT contains both quantized plans, without any device data.
set -euo pipefail
: "${SDK:?QAIRT root}" "${HEX:?Hexagon SDK root}" "${KIT:?suite inputs}" "${OUT:?fresh output directory}"
: "${NEURON:?Neuron+ source root}" "${MODEL:?selftest_model.cpp}"
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
q="$SDK/lib/x86_64-linux-clang"
jni="$SDK/share/QNN/converter/jni"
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
    "$tools/hexagon-clang++" -mv81 -G0 -fpic -shared -Wl,-Bsymbolic -Wl,-soname=libresident_skel.so \
        "$d/"{skel,worker,tf_pool,tf_power}.o -nodefaultlibs -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc \
        -Wl,-Bdynamic -o "$d/libresident_skel.so"
done

export LD_LIBRARY_PATH="$q:${LD_LIBRARY_PATH:-}"
cd "$OUT"
"${CXX:-clang++}" -std=c++17 -O2 -fPIC -shared -fvisibility=hidden \
    '-DQNN_API=__attribute__((visibility("default")))' -Wno-c99-designator -Wno-reorder-init-list \
    -I"$SDK/include/QNN" -I"$jni" "$MODEL" "$jni/QnnModel.cpp" "$jni/QnnWrapperUtils.cpp" \
    "$jni/linux/QnnModelPal.cpp" -o plan.so
cat > target.json <<'END'
{"graphs":[{"graph_names":["thor_npu_selftest"],"O":3}],
 "devices":[{"device_id":0,"soc_model":87,"dsp_arch":"v81","pd_session":"unsigned"}]}
END
echo '{"backend_extensions":{"shared_library_path":"libQnnHtpNetRunExtensions.so","config_file_path":"target.json"}}' > config.json
export THOR_NPU_ST=plan THOR_NPU_ST_C=4 THOR_NPU_ST_BORDER=edge
unset THOR_NPU_ST_BIAS THOR_NPU_ST_DENSE THOR_NPU_ST_A16
for ratio in 15 20; do
    sub=zerosr$ratio
    export THOR_NPU_ST_PLAN="$KIT/npu_sr/$sub/plan.txt" THOR_NPU_ST_QUANT="$KIT/npu_sr/$sub/quant.txt"
    if [ "$ratio" = 15 ]; then export THOR_NPU_ST_H=360 THOR_NPU_ST_W=640
    else export THOR_NPU_ST_H=270 THOR_NPU_ST_W=480; fi
    "$SDK/bin/x86_64-linux-clang/qnn-context-binary-generator" --backend "$q/libQnnHtp.so" --model ./plan.so \
        --binary_file "$sub" --config_file config.json --output_dir .
    "$SDK/bin/x86_64-linux-clang/qnn-context-binary-utility" --context_binary "$sub.bin" --json_file "$sub.json"
    cp "$sub.bin" "${sub}_opt3.ctx"
done
