#!/usr/bin/env bash
# build.sh OUT: this folder's measuring programs for the Thor.
#
#   ZEROFG             checkout of the ZeroFG library at the commit DroidDeck pins (thirdparty/zerofg/README.DroidDeck.md)
#   DROIDDECK_CPP      patched DroidDeck tree, .../app/src/main/cpp, for chain_replay
#   ENGINE             Neuron+'s source, if not beside this folder. In the private repository it is what prepare_engine.py makes
#   HEXAGON_SDK_ROOT   Hexagon SDK, with its tools as bench/resident/build.sh expects them
#   ANDROID_NDK_HOME   Android NDK
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
out=$(cd "$1" && pwd)
src=$(cd "${ENGINE:-$here/../../zerofg}/bench/resident" && pwd)
bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
cxx=$bin/aarch64-linux-android33-clang++

# Neuron+: a worker and its replay for one picture height.
neuron() {
    local height=$1 dir=$out/neuron/$1 sdk=$HEXAGON_SDK_ROOT
    mkdir -p "$dir"
    RESIDENT_HEIGHT=$height RESIDENT_WORKER_ONLY=1 bash "$src/build.sh" "$dir" "$sdk"
    "$cxx" -std=c++20 -O2 -DRESIDENT_HEIGHT="$height" \
        -I"$sdk/incs" -I"$sdk/incs/stddef" -I"$sdk/ipc/fastrpc/rpcmem/inc" -I"$dir" -I"$src" -I"$src/adaptive" \
        "$here/neuron_replay.cpp" "$here/../neuron_fg/owner_stack_init.cpp" "$dir/stub.o" -static-libstdc++ -landroid -llog \
        -L"$sdk/ipc/fastrpc/remote/ship/android_aarch64" -lcdsprpc -o "$dir/bench"
}

# ReallyZero: plain, or with ZeroFG's own GPU timestamps for every step.
reallyzero() {
    local name=$1 flags=$2 dir=$out/zerofg-$1
    cmake -S "$ZEROFG" -B "$dir" -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 -DCMAKE_BUILD_TYPE=Release \
        -DZEROFG_PREBUILT_SHADERS=ON -DCMAKE_CXX_FLAGS="$flags" > "$dir.log"
    cmake --build "$dir" -j4 --target zerofg >> "$dir.log"
    "$cxx" -std=c++20 -O2 -static-libstdc++ -I"$ZEROFG/include" "$here/reallyzero_replay.cc" "$dir/libzerofg.a" \
        -lvulkan -llog -o "$out/reallyzero_$name"
}

neuron 720 & a=$!
neuron 1080 & b=$!
reallyzero plain "" & c=$!
reallyzero steps -DZFG_DF_PROFILE & d=$!
wait $a
wait $b
wait $c
wait $d

CC=$bin/aarch64-linux-android33-clang VULKAN=-lvulkan \
    sh "$here/../temporal_bench/build_chain.sh" "$DROIDDECK_CPP" "$out/chain_replay"
NDK_BIN=$bin python3 "$here/driver_shim.py" "$out/driver" "$out/reallyzero_plain" "$out/reallyzero_steps" "$out/chain_replay"
