#!/usr/bin/env bash
# Host-only. Supply the build.ps1 output with its Vulkan headers and SPIR-V fixture.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
build=$(cd "${1:?supply jitter build directory}" && pwd)
test -s "$build/spv_tests/vk10_basic.vert.in.spv"
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
cd "$temp"
cc=${CC:-cc}
cxx=${CXX:-c++}
includes=(-I"$build/include" -I"$build/gen" -I"$here/../.." -I"$here/../../layer")
san=(-O1 -g -no-pie -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
part() {
    case $1 in
    warnings)
        "$cc" -std=c11 -fsyntax-only "$here/ledger_layout_check.c"
        "$cc" -std=c11 -O2 -fPIC -fvisibility=hidden -Wall -Wextra -Werror -Wno-unused-parameter \
            -Wno-missing-field-initializers "${includes[@]}" -c "$here/../../layer/jitter_trial_layer.c" ;;
    verify_bounds | verify | sequence)
        "$cxx" -std=c++20 "${san[@]}" "${includes[@]}" "$here/../../suite/$1_test.cpp" -o "$1"
        "./$1" ;;
    patch)
        "$cc" "${san[@]}" "${includes[@]}" -pthread "$here/patch_test.c" -o patch
        ./patch "$build/spv_tests/vk10_basic.vert.in.spv" ;;
    *)
        "$cc" "${san[@]}" "${includes[@]}" -pthread "$here/$1_test.c" -o "$1"
        "./$1" ;;
    esac
}
# The parts share nothing, so they run side by side. Each one's output comes in
# this order, whichever ends first.
parts=(warnings deferred_phase cadence state reach recording bda_copy patch verify_bounds verify sequence)
pids=()
for name in "${parts[@]}"; do (set -e; part "$name") > "$name.log" 2>&1 & pids+=($!); done
failed=0
for i in "${!parts[@]}"; do
    status=0; wait "${pids[$i]}" || status=$?
    cat "${parts[$i]}.log"
    if ((status)); then echo "FAILED (exit $status): ${parts[$i]}"; failed=1; fi
done
exit $failed
