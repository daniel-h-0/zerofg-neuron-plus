# ZeroFG Neuron+ build instructions

For an allowlisted Windows replay or Android integration archive, see [RC1 builds and checks](distribution/README.md).

[Overview](README.md) · [Client contract](bench/resident/present/link/APP.md) · [Test and replay guide](docs/validation.md)

Run these commands from the repository root on Linux x86-64 or WSL. Keep separate build directories for each height. All outputs below go under the ignored `build/` directory. The Android client and Hexagon worker can be built independently.

| Goal | Required inputs | Result |
| --- | --- | --- |
| [Inspect an image pair](examples/README.md) | C++17 compiler | Local HTML report with full-size previews |
| [Run the host tests](docs/validation.md#desktop-tests) | Bash, Linux headers and a C++17 compiler | Invariant, windowing and socket checks |
| [Profile one pair in QuRT](docs/validation.md#worker-pool-profiling) | Linux Hexagon SDK with v73 simulator, G++ and raw RGBA8 frames | Worker counters and a scalar comparison |
| [Build the Android client](#android-client) | NDK and pinned ZeroFG checkout | App-side static library and header |
| [Use an existing scheduler](#inline-android-client) | NDK | C header and static library for caller-selected phases |
| [Build the worker](#hexagon-worker) | NDK and Hexagon SDK | Android owner and matching DSP shared object |
| [Compare scalar and HVX](docs/validation.md#optional-hvx-simulator) | Host compiler, Hexagon SDK simulator and a five-frame sequence | Stage and output hashes |
| [Run the presenter harness](#optional-replay-harness) | Both SDKs, ZeroFG, fmt, a GPU control build, adrenotools and its loader | Android executables for controlled replay |

Keep `ANDROID_NDK_HOME` and `HEXAGON_SDK_ROOT` as absolute paths in your shell. The scripts expect Linux binaries. When using WSL, pass Linux paths to the scripts. A working build does not establish device support.

## Android client

The client can be built on its own. The tested combination uses Android NDK 30.0.16248370, arm64, API 33 and **[ZeroFG 1.4](https://github.com/ZeroFGLabs/ZeroFG/releases/tag/v1.4.0)** (`e642f8d`). It contains pull requests [#19](https://github.com/ZeroFGLabs/ZeroFG/pull/19) (host-polled presenter), [#20](https://github.com/ZeroFGLabs/ZeroFG/pull/20) and [#21](https://github.com/ZeroFGLabs/ZeroFG/pull/21). Older 1.3.0 checkouts (`2d15f6e9`) still work with `host-poll.patch`. Set `ANDROID_NDK_HOME` to your installed NDK.

```sh
mkdir -p build
git clone https://github.com/ZeroFGLabs/ZeroFG.git build/ZeroFG
kit="$PWD/build/ZeroFG"
git -C "$kit" checkout --detach v1.4.0
bash bench/resident/present/link/build_consumer.sh build/app "$kit"
```

This produces `build/app/libzerofg_hexagon.a` and `consumer.hpp`, checks undefined symbols and compiles a separate caller. It uses the app’s existing Vulkan device, probing DMA-BUF import first and falling back to Android hardware buffer (`AHardwareBuffer`) image import on drivers without DMA-BUF / DRM modifiers (such as Qualcomm's stock Adreno driver; override via `Options::transport`). No Qualcomm SDK is needed on this side. Follow the [app integration notes](bench/resident/present/link/APP.md) before linking the presenter.

## Inline Android client

If your compositor already chooses presentation times, use the [inline
interface](bench/resident/present/link/INLINE.md) to pass the requested phases to the worker.
It takes a private worker socket and exposes linear hardware buffers.
The application retains responsibility for fences, history, presentation
and recovery. Build this client with the Android NDK alone.

```sh
bash bench/resident/present/link/build_inline_checks.sh build/inline
```

Link `build/inline/libzfn.a` and include `build/inline/inline.h`.
The checks also build Android probes for both sizes. This path uses the
matching [worker](#hexagon-worker) and does not require the presenter patches.

## Presenter

**ZeroFG 1.4 (`e642f8d`) already polls the host's work and gates Post on it. It needs no presenter patch.**

On an older checkout such as 1.3.0 (`2d15f6e9`), apply [`host-poll.patch`](bench/resident/present/host-poll.patch) before compiling the presenter so Post waits for worker completion before sampling. `bench/resident/build.sh` detects this automatically when `RESIDENT_SURFACE=1` and applies `host-poll.patch` only if absent.

```sh
# Only needed on pre-1.4 ZeroFG checkouts (e.g. 2d15f6e9):
file=host/presenter/zerofg_independent_presenter.cc
mkdir -p build/patched/host/presenter
sed 's/\r$//' "$kit/$file" > "build/patched/$file"
patch -d build/patched -p1 --batch --fuzz=0 < bench/resident/present/host-poll.patch
```

| Patch | Conditions | Effect |
| --- | --- | --- |
| [`host-poll.patch`](bench/resident/present/host-poll.patch) | Part of ZeroFG 1.4. With `RESIDENT_SURFACE=1`, `build.sh` applies it only to older checkouts. | Keeps the presenter polling jobs without a GPU signal and gates Post until ready. |
| [`host-ramp.patch`](bench/resident/present/host-ramp.patch) | Optional, `RESIDENT_RAMP=1`. Measured with 1.3.0 only. | Budgets one more slot per source as the real-only qualification period ends. |
| [`host-depth.patch`](bench/resident/present/host-depth.patch) | Optional, `RESIDENT_DEPTH=1`. Applies to 1.3.0, not to 1.4. | Adjusts target placement when queue depth increases and a source is already waiting. |

[Independent presenter experiments](bench/resident/present/link/sustain/vanilla.md) are separate
from this build. They cover slow clock drift, the order of adjacent
synthetic requests, and a standalone fixture for checking ZeroSR motion
records. Neither experimental patch is required for Neuron+.

If a patch fails, check the exact kit commit and line endings first. Regenerate the temporary translation unit from the clean source before retrying. For a newer kit, review its polling and ownership behavior before porting any hunk.

## Hexagon worker

Set `HEXAGON_SDK_ROOT` to the SDK directory containing `incs`, `ipc`, `rtos` and `tools`. Set `RESIDENT_ARCH` to choose the chip. The worker and the adaptive simulator share that setting. Use a separate output directory per target.

| `RESIDENT_ARCH` | Snapdragon | Tested on |
| --- | --- | --- |
| `v73` (default) | 8 Gen 2 | Hardware: AYN Thor |
| `v75` | 8 Gen 3 | Compiler and simulator only |
| `v79` | 8 Elite | Compiler and simulator only |
| `v81` | 8 Elite Gen 5 | Compiler and simulator only |

Hexagon SDK 6.4.0.2 supplies the corresponding QuRT headers and tools. Set `HEXAGON_BIN` to an absolute compiler directory if the SDK command wrappers are installed separately. It must provide `hexagon-clang`, `hexagon-clang++` and their linker.

```sh
for height in 720 1080; do
    RESIDENT_HEIGHT="$height" RESIDENT_WORKER_ONLY=1 \
        bash bench/resident/build.sh "build/worker-$height" "$HEXAGON_SDK_ROOT"
done
```

Keep each `owner` executable paired with its matching `libresident_skel.so`. The owner expects a trusted connected socket descriptor as its sole argument. See [launch.hpp](bench/resident/present/link/launch.hpp) for the diagnostic parent and [wire.hpp](bench/resident/present/link/wire.hpp) for the protocol. There is no service installer here. Never expose the diagnostic socket to untrusted callers.

### How the owner finds FastRPC

The owner has **no `DT_NEEDED` entry for `libcdsprpc.so`**. [`cdsprpc_dl.c`](bench/resident/present/link/cdsprpc_dl.c) looks up its nine FastRPC functions when the owner starts:

1. It tries a plain `dlopen`. That is enough for a program started from a shell directory.
2. Android 13 and later put a program from an app's own library folder into an isolated linker namespace, where the vendor library is not visible. The owner then opens it through the `sphal` namespace that Android exports, with `android_dlopen_ext`.

The host can therefore start the owner with an `LD_LIBRARY_PATH` that holds only the app's folder. This ran as an app user on the Thor (Android 13). Newer Android versions have host and packaging checks only. If FastRPC cannot be loaded, the owner prints the linker's reasons and stops with `RPC stack rc=20` before it touches the DSP.

Keep the owner out of reach of the host app's own clean-up, too. DroidDeck 0.9.2, for example, has an `OrphanReaper` that kills child processes it does not know when a session starts, so an integration has to name the worker there.

The owner and direct replay request a 128 KiB cDSP RPC thread stack before opening the worker. Camera recovery can exhaust the default v73 dispatch stack even with separate HVX pool threads. Failure stops setup before the worker opens. The following host check uses the generated declarations and stand-ins for the SDK calls to verify their order, values and failures. It does not require a device.

```sh
c++ -std=c++17 -I"$HEXAGON_SDK_ROOT/incs" -I"$HEXAGON_SDK_ROOT/incs/stddef" \
    -Ibuild/worker-720 bench/resident/test_session.cpp -o build/test-session
build/test-session
```

## Optional replay harness

The replay harness compares the portable presenter with a GPU control. In addition to the SDKs, supply these external build inputs.

* `FMT_INCLUDE` points to the parent of the `fmt` headers.
* `GPU_ARCHIVE` is an Android arm64 `libzerofg.a`. The comparison build used the [direct RGBA8 variant](https://github.com/ZeroFGLabs/ZeroFG/pull/6) at `40eee73942ec8f8e3ab3e6401cb4a1e2a1391873`.
* `ADRENOTOOLS` is the source directory containing `include/`. `LOADER` contains `libadrenotools.a` and `lib/linkernsbypass/liblinkernsbypass.a`.

```sh
export FMT_INCLUDE
RESIDENT_HEIGHT=720 RESIDENT_SURFACE=1 RESIDENT_LINK=1 \
    bash bench/resident/build.sh build/replay-720 "$HEXAGON_SDK_ROOT" \
    "$kit" "$GPU_ARCHIVE" "$ADRENOTOOLS" "$LOADER"
```

Leave the optional presenter patches off with ZeroFG 1.4. The published 1.3.0 comparisons also set `RESIDENT_RAMP=1 RESIDENT_DEPTH=1`. The second of those patches does not apply to 1.4.

The build checks the dynamic imports of `linked` and `cycle`. Both use the app-side client without linking FastRPC. The `owner` executable loads FastRPC when it starts and then its matching DSP skeleton.

| Program | Purpose |
| --- | --- |
| [`resident`](bench/resident/client.cpp) | Direct replay and the explicitly selected GPU control |
| [`linked`](bench/resident/present/link/main.cpp) | End-to-end presenter replay using a separate owner and borrowed Vulkan device |
| [`cycle`](bench/resident/present/link/cycle.cpp) | Session lifecycle, pinned output, resolution changes, broken link and recovery |
| [`check_pause`](bench/resident/present/link/pause.cpp) | Checks that the owner connection survives a 23-second idle period after setup |

Continue with the [Android replay guide](docs/validation.md#replay-on-android) for the exact input format, driver check and an example run. Keep startup, depth and publication choices constant when comparing estimators.
