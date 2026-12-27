#!/usr/bin/env bash
# Linux. Set FIT_VK_VALIDATION to a local validation layer prefix if not installed system-wide.
set -euo pipefail
j=$(cd "$(dirname "$0")/.." && pwd)
link=$(cd "${ZERO_NEURON_LINK_DIR:-$j/../zerofg/bench/resident/present/link}" && pwd)
o=$(mktemp -d)
trap 'rm -r -- "$o"' EXIT
cd "$o"
export VK_DRIVER_FILES="${FIT_ICD:-/usr/share/vulkan/icd.d/lvp_icd.json}"
export LP_NUM_THREADS=${THOR_JOBS:-4}
test -r "$VK_DRIVER_FILES"
if [[ -n ${FIT_VK_VALIDATION:-} ]]; then
    export LD_LIBRARY_PATH="$FIT_VK_VALIDATION/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export VK_LAYER_PATH="$FIT_VK_VALIDATION/share/vulkan/explicit_layer.d"
fi
san=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
geo=(-std=c++17 -Wall -Wextra -Wconversion -Werror -I"$j/compositor" "$j/suite/fit_geometry_test.cpp")
g++ -O1 -g "${san[@]}" "${geo[@]}" -o fit-gcc
./fit-gcc
clang++ -O2 "${geo[@]}" -o fit-clang
./fit-clang
common=(-std=c++20 -pthread -I"$j/tests/native/include" -I"${FIT_VK_INCLUDE:-/usr/include}" -I"$link")
c++ -O2 "${common[@]}" "$j/tests/native/neuron_queue_test.cpp" -lvulkan -ldl -o queue
timeout 60 ./queue
TEST_FAIL_TAIL=1 timeout 60 ./queue
c++ -O1 -g -Wall -Wextra -Wno-missing-field-initializers "${common[@]}" "${san[@]}" \
    "$j/suite/neuron_fit_vk_test.cpp" -lvulkan -ldl -o fitvk
unset FIT_LINEAR
export FIT_VALIDATION=1 ASAN_OPTIONS=detect_leaks=0
timeout 600 ./fitvk
FIT_LINEAR=1 timeout 600 ./fitvk
