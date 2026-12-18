#!/usr/bin/env bash
# Linux x86_64. Pass the SDK and model inputs explicitly, never install to a live kit.
set -euo pipefail
: "${SDK:?QAIRT root}" "${KIT:?suite inputs}" "${MODEL:?selftest_model.cpp}" "${OUT:?fresh output directory}"
if [[ $# -lt 1 || $# -gt 2 || $1 != @(v73|v81) || ${2-symmetric} != @(symmetric|edge) ]]; then
    echo "Usage: bash compile_sr.sh v73|v81 [symmetric|edge]" >&2
    exit 2
fi

mkdir -p "$OUT"
if [[ -e "$OUT/plan.so" || -L "$OUT/plan.so" ]]; then
    echo "Choose a fresh OUT directory for each build." >&2
    exit 2
fi
jni="$SDK/share/QNN/converter/jni"
if [[ -z "${CXX:-}" ]]; then
    if command -v clang++ >/dev/null; then CXX=clang++; else CXX=g++; fi
fi
if ! command -v "$CXX" >/dev/null; then
    echo "Missing C++ compiler. Set CXX to the host clang++ or g++ executable." >&2
    exit 2
fi
"$CXX" -std=c++17 -O2 -fPIC -shared -fvisibility=hidden \
    '-DQNN_API=__attribute__((visibility("default")))' -Wno-c99-designator -Wno-reorder-init-list \
    -I"$SDK/include/QNN" -I"$jni" "$MODEL" "$jni/QnnModel.cpp" "$jni/QnnWrapperUtils.cpp" \
    "$jni/linux/QnnModelPal.cpp" -o "$OUT/plan.so"

python3 -B "$(dirname "$0")/verify_sr.py" "$1" "${2-symmetric}"
