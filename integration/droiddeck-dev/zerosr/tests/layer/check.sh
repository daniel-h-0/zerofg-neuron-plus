#!/usr/bin/env bash
# Host-only. Supply a directory made by inputs.sh.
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
    options)
        # The renderer must not draw a scene that nobody asked for.
        "$cc" "${san[@]}" "${includes[@]}" "$here/harness/jitter_harness.c" -o options -ldl -lm
        for bad in "--scene pan_slwo" "--fps 60" "--out"; do
            status=0; ./options $bad || status=$?
            ((status == 2)) || { echo "renderer accepted: $bad"; return 1; }
        done ;;
    *)
        "$cc" "${san[@]}" "${includes[@]}" -pthread "$here/$1_test.c" -o "$1"
        "./$1" ;;
    esac
}
# The parts share nothing, so they run side by side. Each one's output comes in
# this order, whichever ends first.
parts=(warnings multi_draw deferred_phase cadence confirmation state reach recording bda_copy patch options verify_bounds verify sequence)
pids=()
jobs=${THOR_JOBS:-${#parts[@]}}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo 'THOR_JOBS must be a positive integer' >&2; exit 2; }
failed=0
finish() {
    local i=$1 status=0
    wait "${pids[$i]}" || status=$?
    cat "${parts[$i]}.log"
    if ((status)); then echo "FAILED (exit $status): ${parts[$i]}"; failed=1; fi
}
next=0
for name in "${parts[@]}"; do
    if ((${#pids[@]} - next >= jobs)); then finish "$next"; ((++next)); fi
    (set -e; part "$name") > "$name.log" 2>&1 & pids+=($!)
done
while ((next < ${#pids[@]})); do
    finish "$next"; ((++next))
done
exit $failed
