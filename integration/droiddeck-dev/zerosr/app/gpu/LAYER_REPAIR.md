# Optional foreground repair for ReallyZero

Use the default build for play. This experiment costs extra GPU time,
including on some pairs it leaves unchanged. It targets a moving solid
pattern such as a grille seen against an independently moving background.
It requires only the two real images. There is no game integration, NPU
work, persistent motion prior, UI control or automatic profile switch.

## What can change

* The shader looks for a frequent color in adjacent pixels. It searches
  integer displacements within ±20 pixels on both axes, splitting each
  of 1,681 candidates across eight lanes. It compares a foreground mask
  and a second translation for the visible background at 256 points.
* Another 512 points check the mask forward and backward. Close rivals,
  distant aliases, weak coverage or an inconsistent background can veto
  the result. A fixed window needs two stationary vertical boundaries.
  The ordinary camera and scene-cut decisions still apply.
* The search borrows unused cleanup scratch at two coarser flow levels.
  Four extra words preserve history, motion labels and dispatch arguments.
  Insufficient list space, pyramid depth or image dimensions disable it.
  An indirect dispatch after each phase's cleanup applies the result
  only to qualified pairs. Fractional travel at that phase is skipped.
  A revealed donor also needs exact sampled background agreement.
* For a replacement, the sum and maximum absolute RGB differences from
  each real endpoint must each stay level or decrease at that pixel,
  measured at 8-bit precision. This protects both an abrupt stop and a
  late start. It cannot uniquely recover the intermediate motion from
  two frames. It can still be wrong about texture, occlusion or an edit.

## Private rebuild

Run these commands from this directory in a full development checkout.
Keep the two exports, build directories and receipts separate. Use a
fresh absolute `WORK`, a local `ZEROFG_REPO` with [both revisions](zerofg.json)
and a completed private native staging tree `NATIVE` from
[build_overlay.ps1](../../suite/build_overlay.ps1). Its `dd` sources must
already be patched and its local Wayland import, OpenXR config and linked
worker archive must be available. Keep the stock inputs in place.
Use `THOR_JOBS=1` or the host scheduler's allocation.

```sh
mkdir -p "$WORK"
python3 -B export_zerofg.py "$ZEROFG_REPO" "$WORK/fast" >"$WORK/fast.json"
python3 -B export_zerofg.py --layer-repair "$ZEROFG_REPO" "$WORK/layer" >"$WORK/layer.json"
python3 -B check_gpu_shaders.py "$WORK/fast"
python3 -B check_gpu_shaders.py --layer-repair "$WORK/layer"
```

The plain export has the same contents and receipt as before. The
[optional manifest](layer-repair.json) pins the exact ordinary manifest,
the second patch, both complete file trees and all eight affected files.
The optional receipt keeps `zeroFgPatch` for the ordinary patch, supplies
the new `denseFlow` hash and adds `layerRepair` and `zeroFgTree`.
A mismatched pin or tree fails before the destination is published.
Preserve `layer.json` with every test build. Do not replace `native/zfg`,
reuse a release receipt or feed a modified tree to the checked packager.

### Android arm64

Build the isolated GPU probe with PowerShell 7 and the Android SDK.
For the renderer use the same export in a fresh CMake build directory.
The Linux invocation below uses NDK 28.2.13676358 and the private
frame-acquisition probe. The final check verifies that every one of
the eleven rebuilt modules occurs exactly once in the linked renderer.

```sh
pwsh -NoProfile -File ./android.ps1 -DroidDeck "$NATIVE/dd" \
    -ZeroFG "$WORK/layer" -OutputRoot "$WORK/probe-layer" -Sdk "$ANDROID_SDK_ROOT"
NDK="$ANDROID_SDK_ROOT/ndk/28.2.13676358"
cmake -G 'Unix Makefiles' -S "$NATIVE/dd/app/src/main/cpp" -B "$WORK/layer-renderer" \
    "-DCMAKE_MAKE_PROGRAM=$NDK/prebuilt/linux-x86_64/bin/make" \
    "-DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_PLATFORM=android-26 -DANDROID_ABI=arm64-v8a -DANDROID_STL=c++_shared \
    -DDROIDDECK_ZERO_PRIVATE=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DDROIDDECK_FRAME_ACQUIRE_PROBE=ON -DZEROFG_DF_DIRECT_RGBA8=ON \
    -DZEROFG_PREBUILT_SHADERS=ON "-DOpenXR_DIR=$NATIVE" \
    "-DFETCHCONTENT_SOURCE_DIR_ZEROFG=$WORK/layer" -DFETCHCONTENT_FULLY_DISCONNECTED=ON
cmake --build "$WORK/layer-renderer" --parallel "$THOR_JOBS" --target droiddeckwayland
python3 -B check_gpu_shaders.py --layer-repair "$WORK/layer" \
    --linked "$WORK/layer-renderer/waylandcomp/libdroiddeckwayland.so"
```

The same check accepts `--linked "$WORK/probe-layer/libzerogpucheck.so"`.
Add `--fast-control` with a separate ordinary probe or renderer to check
that it contains the eight common modules and none of the three new ones.
These steps stop at build verification. They do not sign, install or run
an app. Returning to the ordinary private build simply omits the flag and
uses fresh directories.

### Software Vulkan gate

Set `VK_INCLUDE`, the software Vulkan ICD and synchronization validation
as in [the host checks](README.md). The paired test also needs NumPy.
Keep builds outside the source trees.

```sh
for profile in fast layer
do
    cmake -S . -B "$WORK/build-$profile" -DCMAKE_BUILD_TYPE=Release -DZERO_TEST_GRID15=ON \
        -DDD_DIR="$NATIVE/dd" -DFG_DIR="$WORK/$profile" -DZEROFG_VULKAN_HEADERS_DIR="$VK_INCLUDE"
    cmake --build "$WORK/build-$profile" --parallel "$THOR_JOBS"
done
python3 -B host_check.py --grid15 --engines "$ZEROFG_REPO" "$WORK/build-fast"
python3 -B host_check.py --grid15 --engines "$ZEROFG_REPO" --layer-repair "$WORK/build-layer"
python3 -B layer_check.py "$WORK/build-fast" "$WORK/build-layer" --report "$WORK/layer.csv"
```

The paired check verifies both source and linked shader sets. Only the
endpoints enter Vulkan. It requires positive results on four pattern
families and identical controls for edits, flashes, exposure, periodic
ambiguity, panel, stop and fast motion. A worse RGB sum or maximum at any
pixel against hidden truth or either endpoint fails these fixtures.
On the reference software run Auto improved 15 of 48 targets and cleared
43,133 severe errors. Compat improved 13 and cleared 356,464. Each compares
with its own backend's ordinary output. A severe error is a difference of
at least 64 levels in any RGB channel.

## Measured limits

The private `seamed` trial preceded the [explicit scene timing
choices](QUALITY.md#choosing-the-cut-time). Its three optional shaders
are unchanged. On software Vulkan all 1,786 registered real-footage targets stayed
byte-identical to the ordinary export. Among 429 procedural motion targets,
215 improved, with 2,620,432 severe pixels cleared and none added. The
same endpoints scored against late-start and abrupt-stop histories cleared
2,579,015 and 2,561,299 respectively. This does not solve covered edits.
The original cut policy still missed 60 of 140 generated targets at
covered cuts in one sweep and all 18 in a separate window test.

A separate, unshipped study added distributed background probes and
a wider camera search. It recovered all 111 previously missed copies
across three groups on both drivers. Against actual hidden frames 45
targets improved and 66 worsened. Median paired GPU time grew by
4.23 ms on Qualcomm and 4.65 ms on Turnip over 162 warmed measurements
per driver from the 81 target pairs. A held camera movement also caused
a new false cut. This detector is absent from both exports. A producer
that knows an edit occurs at B can explicitly hold A up to that boundary.

On the Thor's Adreno 740 the isolated 720p Auto direct RGBA8 replay
generated 94 distinct targets from 48 pairs across ×2, ×3 and ×4. Three
rounds of normal and abandoned-then-retried recordings gave 564 outputs
per build on each driver. Each driver improved mean RGB error on 25 of
94 targets and held the rest, with 51,891 fewer severe pixels.

| Driver | All pairs | 102 unchanged pairs | 42 affected pairs | Isolated severe change |
|---|---:|---:|---:|---:|
| Qualcomm | +0.123 ms | +0.057 ms | +1.289 ms | +206 |
| Turnip 1.9.0 | +0.116 ms | +0.054 ms | +0.964 ms | +205 |

Times are medians of matched GPU differences for 144 normal pairs per
driver. Errors count each distinct target once. A severe pixel becomes
isolated if all eight neighbors clear. In six captured diamond phases
per driver, every newly isolated error had unchanged RGB and every changed
pixel improved. Isolated artifacts still matter. These offscreen costs and
procedural gains do not establish a gameplay or display benefit.
