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
"$cc" -std=c11 -fsyntax-only "$here/ledger_layout_check.c"
"$cc" -std=c11 -O2 -fPIC -fvisibility=hidden -Wall -Wextra -Werror -Wno-unused-parameter \
    -Wno-missing-field-initializers "${includes[@]}" -c "$here/../../layer/jitter_trial_layer.c"
for name in deferred_phase cadence state recording bda_copy patch; do
    "$cc" "${san[@]}" "${includes[@]}" -pthread "$here/${name}_test.c" -o check
    if [[ $name = patch ]]; then ./check "$build/spv_tests/vk10_basic.vert.in.spv"; else ./check; fi
done
for name in verify_bounds verify sequence; do
    "$cxx" -std=c++20 "${san[@]}" "${includes[@]}" "$here/../../suite/${name}_test.cpp" -o check
    ./check
done
