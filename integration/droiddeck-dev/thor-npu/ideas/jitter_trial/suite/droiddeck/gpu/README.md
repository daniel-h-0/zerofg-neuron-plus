# Offscreen GPU check

This arm64 Android 28+ child process checks the GPU paths before a game starts.
It renders three 1280 × 720 inputs through the DroidDeck Grid15 Lite recorder
at 1920 × 1080. It then checks the two intervening ReallyZero ×2 pictures.
An additional reference draw uses the same input with residual strength zero.
The probe has no window, game title, capture files, settings changes or NPU
service. The Android child clears its environment before opening Vulkan.

## Direct output in ReallyZero

The compositor and this check both enable upstream
[direct RGBA8 output](https://github.com/ZeroFGLabs/ZeroFG/pull/6).
When ZeroFG can store directly into a generated RGBA8 picture, the midpoint,
other phases and cleanup write there instead of converting an intermediate
10-bit picture. Rounding can change. ZeroFG still checks format support and
the storage usage of each output. A transfer-only destination keeps the blit.
Grid still checks Vulkan format support and uses the split head on affected
Turnip drivers. Neuron+ keeps its own output path.

The stock DroidDeck library still exposes RC7 symbols. The build exports
its original ZeroFG revision, then copies the six files changed by PR 6
into that private export. The local patch keeps the three new shader arrays
private to their translation unit and orders the cleanup transfer.
The native receipt records both revisions. The source repository can be a
worktree, a bare mirror or a shallow clone containing both pinned trees. Use
Git with `--no-lazy-fetch` support. Missing objects fail the offline build.
The check verifies the pinned engine, its three prebuilt direct-output
shaders and the matching compositor before the APK is built. Use a fresh
native export if the receipt lacks the direct-output commit.

The host check counts blits from ZeroFG alone. It masks RGBA8 storage
support for one run and starts both runs with fresh motion history. Each
of the two generated midpoints must use one blit when masked and none
when direct. It compares every channel, allowing one rounding step in RGB
and requiring identical alpha. See [the Thor comparisons](DIRECT.md) for
paired measurements on three Turnip versions.

## Android build

Use a fresh output directory and the **native** subdirectory produced by
build_overlay. This supplies the applied DD sources, the exact ZeroFG export,
the NDK version and a build receipt. The source trees remain unchanged.

```powershell
.\build_from_export.ps1 -NativeRoot "$Out/native" -OutputRoot "$Out/gpu" -Sdk $Sdk
```

The build needs Windows PowerShell 7, Git, CMake 3.22+ and the export's
Android NDK. It uses the pinned prebuilt ZeroFG shaders. The build refuses
unknown dense-flow sources. For the [pinned ZeroFG source](zerofg.json) it applies
zerofg-1e4b887c-clean-sync.patch to a copy and records this in probe.json.
The patch orders the transfer clear after the last compute reads of the
shared cleanup buffer. It adds no extra command. A build with a fixed
compositor should report compositorHasSyncFix=true. If it reads false,
apply the same patch to the compositor's exported ZeroFG before its build.

Package **only libzerogpucheck.so** in lib/arm64-v8a, alongside the app's
existing libhook_impl.so, libmain_hook.so and libc++_shared.so. The .so is a
PIE executable. Launch it by its extracted path in nativeLibraryDir. Never
load it with System.loadLibrary. The probe is about 1.5 MB stripped and uses
16 KiB ELF load alignment. It statically links ZeroFG, AdrenoTools and the
NDK C++ runtime. The hooks already in the APK use its own shared C++ runtime.
The -BuildHooks flag on android.ps1 is for an isolated shell test only.

Check the candidate against an existing APK, then omit --probe to verify
the final APK contains the expected executable. If needed, build the
main_hook target in the native build first. This verifies ELF metadata,
hook API names, shared C++ imports and the arm64 parameter layout against
the exported sources. It cannot establish runtime driver compatibility.

```powershell
$ndk = (Get-Content "$Out/native/build.json" -Raw | ConvertFrom-Json).ndk
$llvm = "$Sdk/ndk/$ndk/toolchains/llvm/prebuilt/windows-x86_64/bin"
cmake --build "$Out/native/build" --target main_hook
& $python .\check_apk.py --apk $Apk --probe "$Out/gpu/libzerogpucheck.so" `
    --reference "$Out/native/build/adrenotools/src/hook" --llvm $llvm --dd "$Out/native/dd"
```

## Launch and response

Use a clean ProcessBuilder environment and an argument list. Do not pass a
command through a shell. Keep a separate 20-second host deadline. The child
has a 15-second alarm and a 3-second limit per submission. Treat absent,
malformed or mismatched output as failure.

```text
libzerogpucheck.so
libzerogpucheck.so --grid-only
libzerogpucheck.so --turnip PRIVATE_DIR LIBRARY_BASENAME NATIVE_LIB_DIR
libzerogpucheck.so --turnip PRIVATE_DIR LIBRARY_BASENAME NATIVE_LIB_DIR --grid-only
```

Without --turnip, the system loader runs the check. For an explicit Turnip
selection use a verified installed Android profile or the app's own bundled
asset extracted to an app-private cache. The caller owns the provenance
check. Pass the library basename from that profile's metadata, including
vulkan.ad08XX.so, vulkan.ad07xx.so or libvulkan_freedreno.so. The launcher
must reject untrusted ZIPs, arbitrary file paths and external intents.
The probe validates the private location, file type, size, ELF target and
driver ID. It never accepts a system fallback for an explicit Turnip request.
The DD loading helper uses an anonymous file and writes nothing in the
driver directory. Its existing third-party hooks can log loader diagnostics
to Android logcat. The response contains no names or paths. The only
additional path accepted during shell smoke tests is an isolated directory
owned by the invoking shell UID under /data/local/tmp.

One numeric JSON line is written on stdout. Example from a no-root Turnip run.

```json
{"v":1,"code":0,"turnip":1,"api":13,"driver":18,"grid":3,"fg":2,"backend":1,"samples":32400,"changed":13564,"mid":461,"left":1866,"right":1844,"ms":352}
```

* The exit code equals code. turnip is the explicit request, api is Vulkan
  major × 10 + minor and driver is VkDriverId. On timeout, code=2 and the
  counters are zero. The requested driver flag survives a rendering timeout.
* grid and fg count checked outputs. A paired pass requires 3 and 2.
  Grid-only requires 3 and 0. backend is 0 for skipped, 1 for Auto or
  2 for Compat. A missing Vulkan 1.3 or synchronization2 can still yield
  three valid Grid outputs with code=12.
* changed counts RGB samples affected by the residual on the first image.
  It must reach at least 1% of 32,400. Subsequent images must change at
  least a quarter of samples. Fixed swatches detect channel swaps and blank
  results. The host-visible upload and readbacks have 1 KiB guards at each end.
* mid, left and right report the last generated picture's interior mean
  absolute RGB error × 100 against the expected translated midpoint and
  each real endpoint. Every generated picture must be closer to the midpoint
  than to either endpoint. A copied real frame therefore fails the check.
* ms covers process-side initialization, rendering, readback and teardown.
  It is not an FPS estimate. The fixture does not test presentation, game
  load, temporal jitter, queue pacing or simultaneous NPU use.

| Code | Meaning |
|---:|---|
| 0 | Passed |
| 1 | Invalid arguments |
| 2 | Watchdog deadline |
| 3 | Loader failed |
| 4 | Device or API unsupported |
| 5 | Invalid, unavailable or mismatched Turnip profile |
| 6 | Grid unavailable |
| 7 | Vulkan operation failed |
| 8 | Allocation failed |
| 9 | Submission deadline |
| 10 | Buffer guard failed |
| 11 | Grid output check failed |
| 12 | Frame generation unsupported |
| 13 | Frame generation initialization failed |
| 14 | Generated image check failed |

## Grid15 on the bundled Android driver

DroidDeck's Turnip 25.1.0 bundle reports Vulkan driver ID 18 and version
24.99.99. On the AYN Thor this driver signalled completion of the original
720p check while leaving the readback untouched. Input, history and feature
images were valid. The 540p path and the spatial resolve passed. Replacing
the Grid15 head with a read-only storage-buffer version restored the output
but cost 4.136 ms for the head alone. These tests isolate the failure to this
shader and driver combination. They do not identify the compiler bug.

Grid15 normally computes nine output pixels for every 2×2 input cell.
On that exact driver ID and version the compositor specializes the same
shader twice. One dispatch writes pixels 0–4, the second writes pixels 5–8.
The second descriptor starts 2,560 bytes later in the original weight buffer.
The accumulation order, coefficients and output format are unchanged.
If either pipeline fails to build, the pair is discarded. Grid20 uses its
own pipeline.

The offscreen Thor test used 1280×720 input, 1920×1080 output and Grid Lite.
The times are GPU timestamps for the head only, including ordering between
dispatches. Each median covers 25 batches of four heads after five warm-up
batches. The midpoint checks ran separately on the same driver.

| Loaded driver | Grid15 dispatches | Median head time | Checked real / midpoint images |
|---|---:|---:|---:|
| DroidDeck bundle 25.1.0 | 2 | 1.373 ms | 3 / 2 |
| DD-Turnip 1.2.0-thor | 1 | 0.642 ms | 3 / 2 |
| DD-Turnip 1.6.0 | 1 | 0.638 ms | 3 / 2 |
| DD-Turnip 1.7.0 | 1 | 0.638 ms | 3 / 2 |
| Qualcomm system | 1 | 1.471 ms | 3 / 2 |

All five image hashes per driver matched the corresponding control. The
bundled control used the storage-buffer head. The three newer Turnip
versions matched the original head on 1.7.0, and the system driver matched
its own original. A separate run switched between Lite and Full at both
resolutions and returned to 540p. All 75 readbacks passed. These checks
do not cover other Adreno generations or in-game pacing.

## Rebuild the shader

From this directory point `$Tools` at the NDK's shader-tools directory.
The first command validates every embedded shader and compares the generated
headers. Use the second after an intentional change to Grid15. Rebuild the
native export before building the probe again.

```powershell
$Tools = "$Sdk/ndk/28.2.13676358/shader-tools/windows-x86_64"
& $python ../../../resolve_tests/check.py "$Out/spirv" --tools $Tools
& $python ../../../resolve_tests/check.py "$Out/spirv" --tools $Tools --update grid_head15.comp
```

## Linux verification

Use an exported DD source, the fixed ZeroFG source, Vulkan 1.3 headers, a
known validation layer and a test ICD. Set VK_DRIVER_FILES and VK_LAYER_PATH
when needed. The Android-only path is excluded on the host.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DZERO_TEST_GRID15=ON \
  -DDD_DIR="$DD" -DFG_DIR="$FG" -DZEROFG_VULKAN_HEADERS_DIR="$VK_INCLUDE"
cmake --build build --parallel 4
python3 host_check.py --grid15 build
```

The test requires synchronization validation to be active. Negative controls
cover invalid arguments, explicit driver failure, filenames, a changed guard,
timeouts, unwritten pixels, an unchanged residual and a copied endpoint.
The optional Grid15 test uses simulated driver identities, real Vulkan
pipelines and byte comparisons on both Lite and Full outputs. It also
rejects failed pipeline pairs, checks teardown and reinitializes the
renderer. Omit both Grid15 flags for exports predating this workaround.

## Source notices

Retain the DroidDeck GPLv3 terms and matching source, including the local
hook changes, the Grid shader and weight provenance, and the source of this
check. Retain AdrenoTools and its namespace helper's BSD-2-Clause notices
and the NDK runtime notices. No Vulkan driver is distributed by this check.

```text
ZeroFG — frame generation for mobile GPUs
https://github.com/ZeroFGLabs/ZeroFG
Copyright 2026 hy300leosquizz and the ZeroFG contributors
Version 1.3.0, commit 1e4b887c535d68d94051a9603026d04f60994e0b
Direct RGBA8 backport from 40eee73942ec8f8e3ab3e6401cb4a1e2a1391873
Used under Apache-2.0. Retain the upstream LICENSE and attribution.
Local change in zerofg-1e4b887c-clean-sync.patch.
```
