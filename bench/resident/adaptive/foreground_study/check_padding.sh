#!/usr/bin/env bash
# Check overlay padding, motion votes edge contrast and projection arithmetic on a host and QuRT simulator.
# Packed masked resampling uses HVX and runs on the simulator only.
set -euo pipefail
if [[ $# != 2 ]]; then
    echo 'usage: bash check_padding.sh HEXAGON_SDK SCRATCH_PARENT' >&2
    exit 2
fi
src=$(realpath "$(dirname "$0")/..")
rpc=$(realpath "$src/../../../rpc")
sdk=$(realpath -e -- "$1")
parent=$(realpath -e -- "$2")
arch=${SIM_ARCH:-v73}
[[ $arch == v73 || $arch == v81 ]] && [[ $parent != / && -d $parent ]] || exit 2
tools=("$sdk"/tools/HEXAGON_Tools/*/Tools)
cxx=${HEXAGON_BIN:-${tools[0]}/bin}/hexagon-clang++
qurt="$sdk/rtos/qurt/compute$arch"
work=$(mktemp -d "$parent/overlay.XXXXXXXX")
trap 'if [[ $(realpath -e -- "$work") == "$parent"/overlay.???????? ]]; then rm -r -- "$work"; fi' EXIT
export TMPDIR=$work
sed "s/v73/$arch/g" "$rpc/frame_sim.sh" > "$work/sim.sh"
flags=(-m"$arch" -G0 -fpic -mhvx -mhvx-length=128B -D__V_DYNAMIC__ -fno-exceptions -fno-rtti
       -I"$qurt/include/qurt" -I"$qurt/include/posix" -I"$sdk/incs" -I"$sdk/incs/stddef")
for h in 720 1080; do
    common=(-std=c++17 -O2 -Wall -Wextra -Werror -DRESIDENT_HEIGHT="$h")
    tests=("$src/check_padding.cpp" "$src/check_evidence.cpp" "$src/check_stencil.cpp" "$src/check_packed.cpp")
    if [[ $h == 720 ]]; then
        tests+=("$src/foreground_study/device/check_projection.cpp")
    fi
    for test in "${tests[@]}"; do
        compiler=${CXX:-c++}
        extra=()
        if [[ $test == */check_projection.cpp ]]; then
            compiler="$src/foreground_study/device/reference.sh"
            extra=(-O3 -I"$src")
        fi
        if [[ $test == */check_packed.cpp ]]; then
            extra=(-O3)
        else
            "$compiler" "${common[@]}" "${extra[@]}" "$test" -o "$work/host"
            "$work/host"
        fi
        "$cxx" "${common[@]}" "${extra[@]}" "${flags[@]}" -c "$test" -o "$work/test.o"
        "$cxx" -m"$arch" -G0 -fpic -shared -Wl,-Bsymbolic -o "$work/test.so" -nodefaultlibs \
            "$work/test.o" -Wl,-Bstatic -lc++ -lc++abi -lc_eh -lgcc -Wl,-Bdynamic
        bash "$work/sim.sh" run "$sdk" "$work/test.so" "$work"
    done
done
