#!/usr/bin/env bash
# Linux. Set FIT_VK_VALIDATION to a local validation layer prefix if not installed system-wide.
# Set ZEROFG_DIR to a ZeroFG checkout to check its portable kit over Android planes too.
set -euo pipefail
j=$(cd "$(dirname "$0")/.." && pwd)
link=$(cd "${ZERO_NEURON_LINK_DIR:-$j/../zerofg/bench/resident/present/link}" && pwd)
o=$(mktemp -d)
trap 'rm -r -- "$o"' EXIT
cd "$o"
export VK_DRIVER_FILES="${FIT_ICD:-/usr/share/vulkan/icd.d/lvp_icd.json}"
export LP_NUM_THREADS=2
test -r "$VK_DRIVER_FILES"
if [[ -n ${FIT_VK_VALIDATION:-} ]]; then
    export LD_LIBRARY_PATH="$FIT_VK_VALIDATION/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export VK_LAYER_PATH="$FIT_VK_VALIDATION/share/vulkan/explicit_layer.d"
fi
san=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
geo=(-std=c++17 -Wall -Wextra -Wconversion -Werror -I"$j/compositor" "$j/suite/fit_geometry_test.cpp")
common=(-std=c++20 -pthread -I"$j/tests/native/include" -I"${FIT_VK_INCLUDE:-/usr/include}" -I"$link")
export FIT_VALIDATION=1 ASAN_OPTIONS=detect_leaks=0
unset FIT_LINEAR FIT_IMPORT FIT_PART TEST_AHB TEST_FAIL_TAIL

# Each part runs on its own, in its own folder, and prints its output whole.
mkdir bin
names=() pids=()
part() {
    local name=$1
    shift
    mkdir "$name"
    (cd "$name" && "$@") >"$name.log" 2>&1 &
    names+=("$name") pids+=($!)
}
finish() {
    local i bad=0
    for i in "${!pids[@]}"; do
        if wait "${pids[i]}"; then
            cat "${names[i]}.log"
        else
            bad=1
            cat "${names[i]}.log"
            echo "FAILED: ${names[i]}"
        fi
    done
    names=() pids=()
    return "$bad"
}
part build-gcc g++ -O1 -g "${san[@]}" "${geo[@]}" -o ../bin/fit-gcc
part build-clang clang++ -O2 "${geo[@]}" -o ../bin/fit-clang
part build-queue c++ -O2 "${common[@]}" "$j/tests/native/neuron_queue_test.cpp" -lvulkan -ldl -o ../bin/queue
part build-fitvk c++ -O1 -g -Wall -Wextra -Wno-missing-field-initializers "${common[@]}" "${san[@]}" \
    "$j/suite/neuron_fit_vk_test.cpp" -lvulkan -ldl -o ../bin/fitvk
if [[ -n ${ZEROFG_DIR:-} ]]; then
    z=$(cd "$ZEROFG_DIR" && pwd)
    # A prepared engine keeps its base's older kit. The one to check is then the checkout's own.
    bench=$link/../../..
    [[ -f $link/transport.hpp ]] || bench=$j/../../../bench
    bench=$(cd "$bench" && pwd)
    mkdir -p kit-include/xenia/ui/vulkan
    cp "$z/host/presenter"/zerofg_*.h kit-include/xenia/ui/vulkan/
    kit=(-DRESIDENT_HOST_ONLY -DFMT_HEADER_ONLY -I"$bench" -I"$z/host/portable/include" -I"$z/include"
         -I"$o/kit-include")
    part build-kit c++ -O1 -g -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-parameter \
        -I"$bench/resident/present/link" "${common[@]}" "${kit[@]}" "${san[@]}" -c "$j/tests/native/neuron_kit_test.cpp" -o ../bin/kit.o
    for f in host portable_device; do
        part "build-$f" c++ -O2 -include cstdlib -DVK_NO_PROTOTYPES "${common[@]}" "${kit[@]}" \
            -c "$z/host/portable/src/$f.cc" -o "../bin/$f.o"
    done
fi
finish
if [[ -n ${ZEROFG_DIR:-} ]]; then
    c++ "${san[@]}" bin/kit.o bin/host.o bin/portable_device.o -lvulkan -ldl -pthread -o bin/kit
    part kit timeout 60 ../bin/kit
else
    echo "SKIPPED: portable kit, no ZEROFG_DIR"
fi
part geometry-gcc ../bin/fit-gcc
part geometry-clang ../bin/fit-clang
part queue timeout 60 ../bin/queue
part queue-tail env TEST_FAIL_TAIL=1 timeout 60 ../bin/queue
part queue-ahb env TEST_AHB=1 timeout 60 ../bin/queue
part queue-ahb-tail env TEST_AHB=1 TEST_FAIL_TAIL=1 timeout 60 ../bin/queue
for half in 0 1; do
    part "fit-$half" env FIT_PART=$half timeout 300 ../bin/fitvk
    part "fit-linear-$half" env FIT_PART=$half FIT_LINEAR=1 timeout 300 ../bin/fitvk
    part "fit-ahb-$half" env FIT_PART=$half FIT_IMPORT=ahb timeout 300 ../bin/fitvk
done
finish
