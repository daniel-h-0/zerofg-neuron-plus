# Building ZeroFG Neuron+

Run the commands here from the repository root on Linux x86-64 or WSL. Use a separate directory for each height. The host checks in `bash check.sh` use only a C++17 compiler, Linux headers and Bash. They can take several minutes.

## Android client

The client can be built on its own. The tested combination uses Android NDK 30.0.16248370, arm64, API 33 and the following ZeroFG host revision. Set `ANDROID_NDK_HOME` to your installed NDK.

```sh
mkdir -p build
git clone https://github.com/hy300leosquizz-ctrl/ZeroFG.git build/ZeroFG
kit="$PWD/build/ZeroFG"
git -C "$kit" checkout --detach 2d15f6e935aae056fabb57a8fde196475fb92a77
bash bench/resident/present/link/build_consumer.sh build/app "$kit"
```

This produces `build/app/libzerofg_hexagon.a` and `consumer.hpp`, checks undefined symbols and compiles a separate caller. It uses the app’s existing Vulkan device. No Qualcomm SDK is needed on this side. Follow the [app integration notes](bench/resident/present/link/APP.md) before linking the presenter.

## Presenter

**Apply the polling patch before using the client.** Without a GPU timeline semaphore, the host must check for worker completion before sampling the image, including when draining. Otherwise Post can read a buffer the DSP still owns.

Use a disposable copy of the presenter to accommodate both CRLF and LF checkouts. Compile the modified translation unit in place of the original in your host build.

```sh
file=host/presenter/zerofg_independent_presenter.cc
mkdir -p build/patched/host/presenter
sed 's/\r$//' "$kit/$file" > "build/patched/$file"
patch -d build/patched -p1 --batch --fuzz=0 < bench/resident/present/host-poll.patch
```

The optional `host-ramp.patch` and `host-depth.patch` explore startup and scheduling. Leave them out for a minimal integration. The full harness below applies the requested patches automatically to its own copy.

## Hexagon worker

Set `HEXAGON_SDK_ROOT` to the SDK directory containing `incs`, `ipc`, `rtos` and `tools`. This build used Hexagon SDK 6.4.0.2 with the v73 toolchain and the same NDK as the client.

```sh
for height in 720 1080; do
    RESIDENT_HEIGHT="$height" RESIDENT_WORKER_ONLY=1 \
        bash bench/resident/build.sh "build/worker-$height" "$HEXAGON_SDK_ROOT"
done
```

Keep each `owner` executable paired with its matching `libresident_skel.so`. The owner needs access to FastRPC, a working cDSP and a loader that can find that skeleton. It expects a trusted connected socket descriptor as its sole argument. See [launch.hpp](bench/resident/present/link/launch.hpp) for the diagnostic parent and [wire.hpp](bench/resident/present/link/wire.hpp) for the protocol. There is no service installer here. Never expose the diagnostic socket to untrusted callers.

## Optional replay harness

This is for comparing the portable presenter with a GPU control. In addition to the SDKs, supply these external build inputs.

* `FMT_INCLUDE` points to the parent of the `fmt` headers.
* `GPU_ARCHIVE` is an Android arm64 `libzerofg.a`. The comparison build used the [direct RGBA8 variant](https://github.com/hy300leosquizz-ctrl/ZeroFG/pull/6) at `40eee73942ec8f8e3ab3e6401cb4a1e2a1391873`.
* `ADRENOTOOLS` is the source directory containing `include/`. `LOADER` contains `libadrenotools.a` and `lib/linkernsbypass/liblinkernsbypass.a`.

```sh
export FMT_INCLUDE
RESIDENT_HEIGHT=720 RESIDENT_SURFACE=1 RESIDENT_LINK=1 RESIDENT_RAMP=1 RESIDENT_DEPTH=1 \
    bash bench/resident/build.sh build/replay-720 "$HEXAGON_SDK_ROOT" \
    "$kit" "$GPU_ARCHIVE" "$ADRENOTOOLS" "$LOADER"
```

The harness builds `resident`, `linked`, `cycle`, `check_pause`, the worker and the client archive. It checks that the linked host has no FastRPC imports. [main.cpp](bench/resident/present/link/main.cpp) demonstrates setup. A real replay requires a compatible device, driver and local inputs. A successful build alone says nothing about device access, frame pacing or performance.
