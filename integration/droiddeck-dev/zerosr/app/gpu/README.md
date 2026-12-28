# Offscreen GPU check

This arm64 Android child process (API 28+) checks the GPU paths before a game starts.
It renders three 1280 × 720 inputs through the DroidDeck Grid15 Lite recorder
at 1920 × 1080. It then checks the two intervening ReallyZero ×2 pictures.
An additional reference draw uses the same input with residual strength zero.
The probe has no window, game title, capture files, settings changes or NPU
service. The Android child clears its environment before opening Vulkan.

## Optional ReallyZero Auto dispatch

Set `ZERO_GPU_DISPATCH=1` for both the standalone and companion builds
to include a second GPU implementation alongside the ordinary one.
`build_overlay.ps1` also accepts `-GpuDispatch`. The default build stays
unchanged. Build both products again without the option to remove it.
The choice is independent of the Neuron+ foreground trial. The separate
layer repair experiment remains a different export.

In this build, ReallyZero Auto selects the measured shaders and fewer
descriptor writes only on an Adreno 740 with driver ID / version
`8 / 2150252597` or `18 / 109457507`. An unknown model, missing query,
different version or explicit backend keeps the ordinary path.
The RC7 engine is unchanged. Android logs the chosen context as
`ReallyZero dispatch=joined` or `ReallyZero dispatch=ordinary` under
`ZeroFG` at creation. The driver IDs are Vulkan IDs and the version
values are the raw driver integers. Compare exact values.

The source export keeps the historical manifest and patch, then applies
`zerofg-dispatch.patch`. The separate `dispatch.json` pins the complete
result, including both sets of prebuilt shaders. The compositor and the
probe include matching `gpuDispatch` fields in their build receipts.
Their `denseFlow` field continues to identify the ordinary fallback.

The initial offscreen study tested 53 pairs per height and driver.
All 2,520 generated frames matched ordinary controls. Median paired
GPU savings at 720p and 1080p were 0.205 and 0.416 ms on the system
driver and 0.159 and 0.387 ms on Turnip.

This build also reuses the bilinear sample at exact integer centers.
Every fractional coordinate keeps the five-tap filter. The original
2×2 color clamp runs in both cases. A separate replay of 20 recordings
at 720p and three RW1 scenes plus sequence controls at 1080p matched
all 2,792 generated frames against the previous implementation.
Compared with that earlier optimization, the median paired savings
were 0.161 and 0.249 ms on the system driver and 0.023 and 0.072 ms
on Turnip. Of 820 warm comparisons, 17 were slower, all on Turnip at
720p. The two studies used different inputs. These GPU figures do
not measure gameplay delivery.

On the same two driver versions, the camera search can reject shifts
whose overlap covers less than half the input. It retains ties, writes
zero scores for rejected shifts, and evaluates two adjacent horizontal
shifts together to reuse the source sample. This preserved all 2,792
generated frames in a repeat of the recording and RW1 comparison.
Against the integer-center version, the median GPU savings per source
pair were 32.47 and 25.42 µs on the system driver and 27.87 and
15.96 µs on Turnip at 720p and 1080p respectively. Of 820 warm
comparisons, 64 were slower or tied.

The same Auto path skips crop pipeline creation on ordinary RGBA
input, and skips the halo pipeline and its descriptors when that pass
is disabled. Packed inputs and active halos still get their pipelines.
On RGBA input with halo disabled, the initial pipeline count falls
from 14 to 12. The first ×2 and ×4 calls still build two and one
additional pipelines respectively.

In a fresh-process replay of both changes together, all 36 paired
starts improved. All 672 group checksums matched across 1,344
generated images. Median savings for setup plus the first ×2 and ×4
CPU recordings ranged from
26.59 to 63.70 ms with caching off, 28.23 to 59.80 ms with an empty
cache and 0.062 to 0.530 ms after restoring the new cache. The first
launch using a file from the preceding integer-center build took
16.58–17.33 ms on the system driver and 10.08–10.50 ms on Turnip
while adding the new camera pipeline. These are engine timings.

For the offline check, use a fresh directory for the export. The shader
check needs Vulkan headers, a C++20 compiler, glslangValidator and
SPIRV-Tools. Omit the final APK argument to check only the sources.

```bash
python3 -B export_zerofg.py --gpu-dispatch "$ZEROFG" "$WORK/dual"
python3 -B check_dispatch.py "$WORK/dual" --apk "$APK"
```


## Optional GPU capacity limit on a rate change

For a matching private 5e3228a or cc7a51d build, set
`ZERO_GPU_FAST_DROP=1` on both native builds or pass `-GpuFastDrop`
to `suite/build_overlay.ps1`. This enables GPU dispatch with the tested
adapter. Leave the original cut-only camera option unset. The rule acts
on the GPU adapter before shader selection, including its fallback
engine. It never switches engines or modifies Neuron+.

The newest source interval sets a ceiling on the GPU request. The usual
median and multiplier still apply. At a 30 to 60 Hz jump on a 120 Hz
grid, both Android drivers backed off immediately in the offscreen test.
An isolated early frame can also reduce a request. The 60 to 30 Hz
recovery still trails by three periods. The inline pacer can withhold
further slots. The measurements do not establish scanout.

The `gpuFastDrop` field pins the staged GPU adapter separately from
`gpuDispatch`. Rebuild the compositor and GPU probe together. To remove
the change unset the option on both builds. Keep `ZERO_GPU_DISPATCH=1`
for the measured shader path, or unset both for the ordinary build.

## Optional complete paced GPU groups

For the same two bases, set `ZERO_GPU_PACED_GROUPS=1` on both native
builds or pass `-GpuPacedGroups`. This includes GPU dispatch and fast
drop. The `gpuPacedGroups` field pins the
compositor's private clock. The GPU probe validates that build choice.
The clock itself runs in the compositor.

On the composed GPU route with pacing enabled, the compositor can
delay the real frame by one refresh when that completes a group at
nearly an integer refresh ratio. This smoothed 30 and 40 Hz scheduling
on the 120 Hz offscreen clock. It can cost up to one refresh of
additional planned latency. A late previous display, insufficient ring
space or exceeding the existing latency limit blocks this adjustment.
The shared timing header, unpaced GPU clock and Neuron+ stay unchanged.
Across 288 paced jitter groups, 38 fell short with the usual plan, 29
with fast drop alone and none with the combined trial. This still
does not establish onscreen delivery.

This same option can now return a reserved refresh when accelerating
to two ticks per source. If only one insert fits and the planner held
the real frame for an extra insert, the clock can move both targets
one tick earlier. It requires at least 4.5 refreshes from issue and
1.5 refreshes from predicted readiness to the new first target.
Capacity accounting stays on the original clock. On the paired
1080p aligned 120 Hz transition the median first target moved from
48.58 to 40.25 ms on both drivers. In the unaligned repeat, the
correction applied to only eight of 32 accelerating trial groups.
On returning to 30 Hz the first three groups still provided one
insert each instead of three. This changes scheduling only.

New paced builds use the guarded clock. Existing receipts remain
verifiable only with their own matching engine source. Both compositor
and probe must carry the same clock digest.

Clear `ZERO_GPU_PACED_GROUPS` on both builds to remove the adjustment.
Keep `ZERO_GPU_FAST_DROP=1` for the capacity limit alone. With neither
option nor GPU dispatch selected, the original controls apply.

## Experimental camera recovery

A separate build can [fit camera turns](CAMERA_TURN.md) when ReallyZero
marks a pair as a possible edit. Enable it with `ZERO_GPU_CAMERA_TURN=1`.
It includes the qualified dual dispatch above and has its own receipt.
The ordinary and dispatch-only builds keep their original behavior.

A second experiment can carry successful fits through a longer turn.
Set `ZERO_GPU_CONTINUED_TURNS=1` on both builds, or pass
`-GpuContinuedTurns`. It can be combined with either GPU scheduling
option above on 5e3228a or cc7a51d. Leave `ZERO_GPU_CAMERA_TURN` unset.
See [activation, timing and risks](CAMERA_TURN.md#continued-turns)
before using either camera experiment. Both are off by default.

## Direct output in ReallyZero

The compositor and this check both enable upstream
[direct RGBA8 output](https://github.com/ZeroFGLabs/ZeroFG/pull/6).
When ZeroFG can store directly into a generated RGBA8 picture, the midpoint,
other phases and cleanup write there instead of converting an intermediate
10-bit picture. Rounding can change. ZeroFG still checks format support and
the storage usage of each output. A transfer-only destination keeps the blit.
Grid still checks Vulkan format support and uses the split head on affected
Turnip drivers. Neuron+ keeps its own output path.

### Engine and ABI

The compositor and the Android probe select ReallyZero. The same library
retains the layered Zero (RC7) mode. [The exporter](export_zerofg.py)
combines two [pinned ZeroFG trees](zerofg.json).

* `1e4b887c` supplies DroidDeck’s original public API, mode selection, RC7
  engine and its 47 prebuilt shaders. Upstream removed RC7 in `974300d`.
* [PR 8 at `61f264b`](https://github.com/ZeroFGLabs/ZeroFG/commit/61f264b2e524675a5eeadbf21bab0f126060b6a3)
  supplies DenseFlow, HUD, Vulkan helpers, shader changes and build tools.
  This retains direct RGBA8 output, per-pair scene cuts and ordered cleanup.
  It checks image formats, tiling, working sizes and dispatch limits.
  For split pictures, motion dimensions must equal the picture dimensions
  divided by one integer scale and rounded down. Blits use the full picture.
  The HUD hold uses per-pixel history when either cell count exceeds
  12 bits or the picture scale exceeds 127. Unsuitable HUD planes fall back to ordinary interpolation.

The [local patch](zerofg-1e4b887c-clean-sync.patch) links RC7, keeps the new
shader symbols private and orders RC7’s first HUD and front-cost clears.
It passes the full picture’s actual format to DenseFlow, checks tiling and
rejects oversized RC7 buffers or indirect render lists. It also carries the
upstream flow check for fast turns. The cut reduction keeps its shared arrays
at a literal 64 entries. Qualcomm’s driver returned incorrect sums when an
option selected their size and ReallyZero missed every edit.

DroidDeck's current and legacy adapters both select ReallyZero. The
retained native API also accepts `Mode::kZero` (`kRC7`). On the Thor's
Adreno 740, the proprietary Vulkan compiler crashed while creating RC7's
original label propagation pipeline (`kJump`). Always use the matched
`rc7_seed` and `rc7_jump` pair from this export. Reusing the winning label
computed during seeding avoids the second cost search and restores
[RC7 on the affected driver](QUALITY.md#rc7-on-the-thor). No automatic
switch of engine or driver is involved.

The [camera and scene-cut checks](QUALITY.md) cover a fresh pair, ambiguous
motion and common letterboxing. The exporter verifies both the shader sources
and their prebuilt forms. The camera search and the cut decision borrow
existing cleanup space. The app controls and Neuron+ routing stay the same.

Private builds can explicitly [test solid moving foregrounds](LAYER_REPAIR.md)
with a second, hash-checked export. The ordinary export and app remain on
the faster path.

ReallyZero searches for motion using the previous pair’s second flow field.
We keep that image in GENERAL while the next search reads it. The other
flow field, unused pyramid banks and tight crops can discard their old
contents once previous compute work is ordered. The shared blit source
must also wait for the last transfer read before a new phase writes it.

DroidDeck wraps all phases of a plain ReallyZero pair in one recording
batch, with five descriptor contexts for ×4. A failed or abandoned submit
restores the last submitted pyramid, flow, cut state, HUD counters and
descriptor cursor. The first successful use still initializes all eight
HUD parameters. A partially generated group whose real frame *did* submit
keeps its live descriptor slots and starts the next solve cold. A later
presentation failure cannot undo work already submitted. Replacing the
stream clears its identity and HUD history.

The [cut timing policy](QUALITY.md#choosing-the-cut-time) is separate
from the schedule. DroidDeck and unbatched callers retain the current
frame on a detected cut. A direct library caller can substitute
`BeginReallyZeroNearestBatch()` for a phase split on detected cuts, or
`BeginReallyZeroCutBatch()` when a producer explicitly declares a
scene change effective at the second real frame. Each call selects
one policy for one plain ReallyZero pair.

For explicit timing, call `zfg_set_phases` before `zfg_process` with one
to three finite phases strictly increasing between zero and one. Pass
the exact generated count. If only the first and last quarters survive,
send `{0.25f, 0.75f}` with count two. Use `zfg_set_phases(NULL, 0)` to
return to automatic timing. The adapter freezes the complete schedule
before recording any generated output. Invalid or mismatched times,
including a repeated phase, withhold the entire group. A repeated or
out-of-order generation callback also invalidates an unfinished group.
The real frame still updates history on successful submission.

The timing check belongs to the DroidDeck adapter. Individual library
calls can still evaluate independent samples of a pair. Neuron+ checks
its own schedule on the link and also requires times representable on
its common rational grid. A rejected group stays on the selected path.

This local API covers ReallyZero’s ordinary inputs. The layered RC7 engine
and external HUD planes retain their existing submission contracts. Both
DroidDeck overlays delay each generation image’s transition to GENERAL
in the CPU layout tracker until a successful submission. The target can
then be reused safely even if only one slot of a larger ring was in use.

### Optional Vulkan pipeline cache

The local `VulkanContext` adds a trailing, nullable `pipeline_cache` callback.
Rebuild the library and its clients together. It defaults to null, and
ordinary builds and the Android probe keep their original path. Private
DroidDeck and replay builds may resolve a hidden weak provider on the
renderer thread. A standalone replay without that provider still works.

The renderer owns cache selection, the private file, synchronization and
teardown. Each ReallyZero compute pipeline creation asks for a cache on
that same logical device. The renderer may decline by returning null.
Keep the callback valid for the entire context lifetime. Keep a returned
handle valid and externally synchronized through the creation call.
The engine neither stores nor frees it. Enabling a cache does not affect
which engine, backend or driver the user selected.

In Frame pacing, **Reuse compiled GPU pipelines** starts off. **All
effects** retains `pipeline_cache=1` and shares a single file between
SR and FG. Switching drivers can replace that file. **ZeroFG GPU only**
emits `pipeline_cache=fg` when ZeroFG GPU is selected. Other engines keep
the preference in the profile and omit the key from the effective
configuration. A profile saved by the short-lived `system` trial falls
back to off to avoid extending an earlier choice to Turnip.

The private FG-only path requires Vulkan 1.2 or later, an Adreno 740
and one of the following measured driver combinations. Its private
folders keep both drivers' files and the original shared file separate.

| Driver | Vulkan driver ID | Driver version | Folder |
| --- | ---: | ---: | --- |
| Qualcomm system | 8 | 2150252597 | `zerofg-system-v1/` |
| Turnip | 18 | 109457507 | `zerofg-turnip-v1/` |

Other drivers, missing functions, unsafe folders and failed cache creation
leave the renderer on its original uncached path. It never selects a
different driver. Each cache has a 4 MiB payload limit. The loader checks
file type, ownership, permissions, link count, byte count, ABI, integrity,
driver, vendor, device and pipeline UUID before passing data to Vulkan.
An unusable file gives an empty cache. A normal renderer close can
replace it atomically. Existing pipelines stay live until the renderer
closes. Use a new process to compare settings.

A GPU-only replay alternated drivers across 40 fresh processes at
720p and 1080p using a single cache root per height. Each driver
left the other driver's file intact. With the integer-center shaders
selected, restoring the GPU-only cache reduced median CPU time for
setup plus the first ×2 and ×4 recordings from 370–374 ms
to 5–6 ms on the system driver and from 316–318 ms to 2–3 ms on
Turnip. Each condition used three independent starts after seeding.
All eight group checksums per process matched the earlier shared-cache
and GPU-only measurements. Turnip can already be fast
without an application cache on a second renderer in the same process.
An empty application cache can force that renderer to recompile.
These offscreen measurements exclude presentation and game pacing.

The native receipts use `zerofg` for the ABI revision and `directRgba8` for
the newer source revision. They also identify the patch and final DenseFlow
source. The exporter and probe builder verify the source files, CMake recipe
and all 68 prebuilt headers. Use the matching exporter, patch and pin from
an archived release when reproducing an older build.

Use Git with `--no-lazy-fetch` support and a checkout, bare mirror or
shallow clone containing both pinned trees. Missing objects fail offline.
To prepare the same source independently on Linux or Windows, run from
this directory with Python 3.12+ and a fresh destination.

```sh
python3 export_zerofg.py "$ZEROFG_REPO" "$OUT/zfg"
```

The host check counts blits from ZeroFG alone. It masks RGBA8 storage
support for one run and starts both runs with fresh motion history. Each
of the two generated midpoints must use one blit when masked and none
when direct. It compares every channel, allowing one rounding step in RGB
and requiring identical alpha. See [the Thor comparisons](DIRECT.md) for
paired measurements on three Turnip versions. Both paths must stay within
six storage-buffer bytes per output pixel for the default 1080p fixture
and issue a single buffer fill on the second pair. This budget excludes
images and driver-specific memory alignment.

## Android build

Run these commands in `gpu/` with PowerShell 7. Set `$Out` to the staging
root used by [build_overlay.ps1](../../suite/build_overlay.ps1), `$Sdk` to the
Android SDK root and `$python` to your Python 3 executable. The existing
`$Out/native` supplies the patched DroidDeck sources, ZeroFG export,
NDK version and build receipt. The helper checks the required headers and
every additional `.h` recorded by basename in the native overlay. Use a fresh
`$Out/gpu`.

```powershell
.\build_from_export.ps1 -NativeRoot "$Out/native" -OutputRoot "$Out/gpu" -Sdk $Sdk
```

Use Linux or Windows x86-64, Git, CMake 3.22+ and the pinned Android NDK.
Rebuild the native export for this patch. A previous patch or a stale
compositor receipt fails validation. The current compositor needs the patched
batch and history API to compile. An older diagnostic compositor can use
an unpatched tree matching both current pins if its adapter supports that API
version and its own build includes the RC7 source. The helper patches only a
disposable probe copy. The diagnostic receipt must have no patch ID. If
present, the DenseFlow hash must match the unpatched source. The resulting
probe has `compositorHasSyncFix=false` and cannot be packaged.

Package **only libzerogpucheck.so** in lib/arm64-v8a, alongside the app's
existing libhook_impl.so, libmain_hook.so and libc++_shared.so. The .so is a
PIE executable. Launch it by its extracted path in nativeLibraryDir. Never
load it with System.loadLibrary. The probe is about 2.6 MiB stripped and uses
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
. ./ndk_host.ps1
$llvm = (Get-ZeroNdkHost "$Sdk/ndk/$ndk").Bin
cmake --build "$Out/native/build" --target main_hook
& $python ./check_apk.py --apk $Apk --probe "$Out/gpu/libzerogpucheck.so" `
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
| 10 | Buffer guard or sample count check failed |
| 11 | Grid output check failed |
| 12 | Frame generation unsupported |
| 13 | Frame generation initialization failed |
| 14 | ZeroFG midpoint generation or pixel check failed |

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

Set `$Tools` to the NDK directory containing `glslc` and `spirv-val`
(`shader-tools/windows-x86_64` on Windows).
The first command validates every embedded shader and compares the generated
headers. Use the second after an intentional change to Grid15. Rebuild the
native export before building the probe again.

```powershell
$Tools = "$Sdk/ndk/28.2.13676358/shader-tools/linux-x86_64"
& $python ../../tests/resolve/check.py "$Out/spirv" --tools $Tools
& $python ../../tests/resolve/check.py "$Out/spirv" --tools $Tools --update grid_head15.comp
```

## Linux verification

Set `DD` to the patched `native/dd`, `FG` to `native/zfg` and `VK_INCLUDE`
to the directory containing `vulkan/vulkan.h` (Vulkan 1.3+). Install a
validation layer and a test ICD. Set `VK_DRIVER_FILES` and `VK_LAYER_PATH`
when needed. These checks skip the Android-only path.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DZERO_TEST_GRID15=ON \
  -DDD_DIR="$DD" -DFG_DIR="$FG" -DZEROFG_VULKAN_HEADERS_DIR="$VK_INCLUDE"
cmake --build build --parallel 4
python3 host_check.py --grid15 build
```

The test requires synchronization validation to be active. Negative controls
cover invalid arguments, explicit driver failure, filenames, a changed guard,
too many or too few samples, timeouts, unwritten pixels, an unchanged
residual and a copied endpoint.
The optional Grid15 test uses simulated driver identities, real Vulkan
pipelines and byte comparisons on both Lite and Full outputs. It also
rejects failed pipeline pairs, checks teardown and reinitializes the
renderer. Omit both Grid15 flags for exports predating this workaround.

### Both engines and split pictures

The Android check runs ReallyZero. On Linux use the same local ZeroFG
repository as the exporter and install Vulkan loader development files.

```sh
python3 host_check.py --grid15 --engines "$ZEROFG_REPO" build
```

This runs the pinned `tools/df_check.cc` against the app library. It checks
ReallyZero and RC7 with and without HUD planes, and DenseFlowSource with
equal and split picture sizes. Each case runs on Auto and Compat at
641×361. The first three pictures share a pair at phases ¼, ½ and ¾.
The split case repeats the midpoint through the blit path. It reports a
skip on devices without a 10-bit blit destination.

Three additional ReallyZero cases run each backend with four distinct
outputs in one command buffer. They cover direct RGBA8, transfer fallback,
and a cropped 10-bit source. With no readback or helper barriers between
phases, the validation layer can see hazards in shared scratch storage.
A barrier counter requires the next pair to keep the shared pyramid bank
and second flow field, even on drivers that preserve discarded contents.
The cases alternate an owned pipeline cache with a null handle on each
creation. They check the device, the exact handle passed to Vulkan and
the owner's ability to query and free the cache after engine teardown.
On GCC and Clang the adapter probe also checks the private provider with
a null answer. The optional Grid15 probe links without a provider.

The same four-image test then abandons a complete first pair and part
of a later pair. It repeats each discard under all three cut policies
and requires byte-identical results. Three live descriptor sets and two
discarded phases fill all five slots. Reusing a live set
invalidates the earlier command buffer under validation. The 1080p
adapter probe separately exercises real history copies with a fence,
failed phases, repeated discard, startup and warm HUD fills, and direct
versus transfer output. It commits on successful submission and waits
for that group's fence before reusing the slots. It also injects a failed
device-idle wait before a resize. That resize must leave the previous
history usable. A completed resize from 1080p to 720p and back must
restart with a real frame and initialize all eight HUD parameters before
the next ×4 group. Run `tests/native/droiddeck_routes.sh` from the
ZeroSR root on clean trees at `cc7a51d` and `8283f43` for the ring
layout and Auto-to-Compat tests.

RC7 also runs three phases and the next pair in one buffer for packed
storage output, RGBA8 blits and cropped input. Discarding the old contents
still requires the base image to wait for its last sampled read and the
blit source to wait for the previous transfer read. Reused input banks
and crops wait for earlier compute work before their layout changes.
On software Vulkan, 34 phases per output route previously produced
16 such hazards on packed storage and 32 on RGBA8. Both reached zero
with the same RGB hashes across all 68 outputs.

The test compares ordinary and forced 2D cleanup byte for byte and checks
rejections before unsupported work reaches a queue. RC7 must decline a
device limit too small for a single render class. Both engines must
accept the affected Qualcomm ID, a missing driver ID, Turnip and changes
to each of vendor, device or version. The simulated identities apply only
at creation. All 24 engine cases and eight Grid15 cases passed software
Vulkan checks with the same output bytes as before the shader repair.
These comparisons measure no device timing.

### Check the engine shaders

With glslang 16.7.0 and SPIRV-Tools v2026.5, the 21 current shader headers
reproduce byte for byte with either setting of `ZEROFG_DF_DIRECT_RGBA8`.
The comparison target covers these shaders, including both output formats.

```sh
cmake -S "$FG" -B shader-check -DZEROFG_PREBUILT_SHADERS=OFF \
  -DZEROFG_DF_DIRECT_RGBA8=ON -DZEROFG_VULKAN_HEADERS_DIR="$VK_INCLUDE"
cmake --build shader-check --target zerofg_check_prebuilt_shaders zerofg
```

RC7 always uses 47 pinned headers, including in source builds. These
include the two corrected shaders and 45 unchanged originals. Recompiling
all the old RC7 recipes with these tools changes IDs in `cons`, `gain` and
`srefit`, and constant ordering in `gain`.

Run this from the probe folder with the same tools to validate all 68
modules for Vulkan 1.3 and reproduce the eight modified modules byte for
byte. These cover the camera and cut checks, the two RC7 stages and both
ReallyZero final formats with and without phase control. It also checks
that each specialized RC7 jump shader stays free of loops and phi
instructions. Repeat the hardware check after changing the pair.

```sh
python3 check_gpu_shaders.py "$FG"
```

### Verify the final renderer and probe together

Use the [optional shader export](LAYER_REPAIR.md#private-rebuild) as a
reference even when checking an ordinary build. Its three additional
modules let the same check detect an accidental opt-in or a stale linked
library. No APK is installed, unpacked to disk or executed.

```sh
python3 check_gpu_shaders.py --layer-repair "$WORK/layer" \
    --fast-apk "$STANDALONE" --fast-apk "$LAB_RUNTIME"
```

The optimized arm64 renderer must contain one copy of each of 67
expected shader modules and the GPU probe must contain 64. The quad
patch search uses the eight-lane specialization, so the older quad
module is absent. The probe also omits the three compositor HUD stages.
For a private build with the experimental repair in **both** libraries,
use `--layer-apk` in place of `--fast-apk`. The expected counts rise to
70 and 67. These flags can be repeated. This checks shader identity in
the optimized libraries, independently of the signer, hook ABI, CPU
implementation or game behavior.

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
DenseFlow, HUD and Vulkan updates from 61f264b2e524675a5eeadbf21bab0f126060b6a3
Used under Apache-2.0. Retain the upstream LICENSE and attribution.
Local change in zerofg-1e4b887c-clean-sync.patch.
```
