# Validation and troubleshooting

[Overview](../README.md) · [Build requirements](../BUILD.md) · [Presenter contract](../bench/resident/present/link/APP.md) · [Prior measurements](../RESULTS.md)

Image quality, implementation agreement and frame delivery require separate tests. The scalar and HVX renderers can agree on an incorrect motion estimate. A faster DSP call may leave presentation timing unchanged if the host polls too late.

| Test | Comparison | Scope |
| --- | --- | --- |
| Reconstruction quality | Generated frame vs withheld real frame | Image quality for those inputs and times |
| Implementation agreement | HVX vs scalar at the same mode and phase | Agreement, including any shared mistakes |
| Frame delivery | Slots, tokens, samples, timestamps and releases | Buffer and presentation behavior |
| GPU capacity | Matched runs with an independent competing workload, then the actual game | Competing throughput first. Measure game FPS and latency separately. |

## Thor standalone comparison, 20 December 2026

On an AYN Thor with an already running v73 cDSP, the test of mode 71 (since removed) compared
`c2a0ead` (A) with the motion-search reuse from `5da1b76` (B), using the
`f32345f` owner for both. The owner requests a 128 KiB RPC stack before
opening the session. The loop used four workers, corner 1, three synthetic
textured inputs with opposing translations, and alternating output buffers.
Each resolution ran A, B, B, A with 12 warmups and 72 measured calls per
multiplier per leg. Values are means of the two leg medians in milliseconds.
Call time includes the client round trip. DSP time is measured within it.

| Input | Output rate | Call A | Call B | DSP A | DSP B |
| --- | --- | ---: | ---: | ---: | ---: |
| 720p | ×2 | 4.059 | 3.851 | 3.684 | 3.459 |
| 720p | ×3 | 5.063 | 4.851 | 4.679 | 4.456 |
| 1080p | ×2 | 7.450 | 6.992 | 7.000 | 6.557 |
| 1080p | ×3 | 9.382 | 8.950 | 8.933 | 8.499 |

The mean of the two 1080p ×3 call p95s improved from 18.03 to 17.04 ms.
All 144 generated verification images matched their scalar hashes. Both
arms preserved inputs and the guard buffer and reported zero losses. Each
720p leg reported 172 reloads in 174 calls. Each 1080p leg reported zero.
These are standalone calls. They exclude the game, compositor and display.
The integrated DroidDeck worker remains pinned separately. No v81 device
was tested here.

## Desktop tests

With the external ZeroFG testbed, the optional [testbed bridge](../bench/resident/adaptive/lab/README.md) compares Neuron+ and stock profiles on the same hidden midpoints. Its two suites exercise overlays, motion boundaries, periodic textures and cuts. Run the tests below independently for scalar, device and timing checks.

Run these from the repository root on Linux or WSL.

```sh
bash examples/check.sh
bash check.sh
```

The [example checks](../examples/check.sh) cover raw input size, invalid options, duplicate images, output filenames and refusal to overwrite an existing directory. The [host suite](../check.sh) builds in a temporary directory, with assertions enabled.

| Check | Failure scope |
| --- | --- |
| [`present/link/test.cpp`](../bench/resident/present/link/test.cpp) | Packet lengths, serial numbers, descriptor lifetime, idle handling and disconnects |
| [`present/link/test_interval.cpp`](../bench/resident/present/link/test_interval.cpp) | Output times packed into a request: phases, weights and uneven groups |
| [`adaptive/check.cpp`](../bench/resident/adaptive/check.cpp) | Phase math, votes, scene decisions, rolling history and restart |
| [`adaptive/check_profile.sh`](../bench/resident/adaptive/check_profile.sh) | The comparison of simulator profiles, with made-up profiles |
| [`adaptive/check_capture.cpp`](../bench/resident/adaptive/check_capture.cpp) | Opt-in capture selection, trace rows and file order |
| [`adaptive/check_search.cpp`](../bench/resident/adaptive/check_search.cpp) | The block search and its intermediate data, by hash |
| [`adaptive/check_sheets.cpp`](../bench/resident/adaptive/check_sheets.cpp) | Whether two surfaces should separate, including ambiguity, cuts and rollback |
| [`adaptive/check_view.cpp`](../bench/resident/adaptive/check_view.cpp) | Fits, diagonal turns, distant false matches, retry cancellation, stationary graphics, rolling bands, mixed motion, edits, subpixel symmetry and layered scrolling. |
| [`adaptive/check_bank.cpp`](../bench/resident/adaptive/check_bank.cpp) | The fitted camera path against rotation in 3D, roll included |
| [`adaptive/check_change.cpp`](../bench/resident/adaptive/check_change.cpp) | Evidence for a scene change when the motion is weak |
| [`adaptive/check_junction.cpp`](../bench/resident/adaptive/check_junction.cpp) | Rounding and border weights of the second grid, and that each pixel is stored once |
| [`adaptive/check_mesh.cpp`](../bench/resident/adaptive/check_mesh.cpp) | Shortcuts of the projected renderer against the full calculation |
| [`adaptive/check_scroll.cpp`](../bench/resident/adaptive/check_scroll.cpp) | Repeated colors under a scroll, against a third rendering |
| [`adaptive/check_translation.cpp`](../bench/resident/adaptive/check_translation.cpp) | Proposed shifts, and where a local match may overrule them |
| [`adaptive/check_bands.cpp`](../bench/resident/adaptive/check_bands.cpp) | Whole-frame vs windowed output, edge rows, reordered destination slots and error recovery |
| [`adaptive/check_clock.cpp`](../bench/resident/adaptive/check_clock.cpp) | Source times apart from the output schedule: history, resets and a known acceleration |
| [`adaptive/check_substep.cpp`](../bench/resident/adaptive/check_substep.cpp) | The halfway filter of mode 70 |
| [`adaptive/check_remaining.cpp`](../bench/resident/adaptive/check_remaining.cpp) | Early delivery of one output followed by the remaining phases. Includes irregular timestamps and a fixed graphic. |
| [`adaptive/check_foreground.cpp`](../bench/resident/adaptive/check_foreground.cpp) | Near-still objects before a turning view, and turns with no object |
| [`adaptive/check_hud_memory.cpp`](../bench/resident/adaptive/check_hud_memory.cpp) | Minimap, letters, a vanishing HUD and a moving railing. Whole-frame, windowed and split output must agree |

The checks from `check_search.cpp` down run at both heights. To inspect a visible difference, run the [pair viewer](../examples/README.md) on the same inputs before and after the change. Keep the multiplier and phase fixed.

### Controlled camera replay

The [mode 63 measurements](progress/mode-63-study.md) separate camera reprojection, HUD changes and jumps in brightness error at all 32 pixel offsets.

The OpenArena research harness supplies the worker with only the two endpoints. The scorer keeps the intermediate renders, lens and pose separate. A fixed viewpoint lets us measure the 95th-percentile reprojection error of overlapping rays on a 32-pixel grid. Count each accepted guide once per pair and report missing guides. For moving origins and zooms, compare images directly.

A separate OpenArena test pairs HUD-off and HUD-on captures at the same fixed-origin poses. Each 72-pair sequence covers ×2, ×3 and ×4 at nine horizontal fields of view from 35° to 170°. Compare `arc` with `label` at 720p and `archd` with `labelhd` at 1080p. The 1080p sequence uses a different seed and 4× MSAA. Compare HUD effects within each resolution. The [mode 64 comparison](progress/mode-64-study.md) includes both modes on these four new sequences. The earlier study used twelve suites.

To distinguish tile seams from general blur, compare the squared changes in signed luma error across 32-pixel boundaries with those inside tiles. Keep both values. Smoother interiors can raise the ratio even when the seams stay unchanged. The capture harness depends on a separate game installation. The [portable rotation test](../RESULTS.md#mode-63-on-wide-turns) runs without it.

## Motion search on v73 and v81

The [search check](../bench/resident/adaptive/check_search.cpp) exercises nested camera windows, both directions of roll and the sparse coarse search through the padded image edges. A fully saturated pair forces ties at every displacement. A second pair uses seeded noise. The scalar scan and the vector reduction must pick the same displacement even when candidates tie. Run this without a recording.

```sh
for arch in v73 v81; do
    for h in 720 1080; do
        RESIDENT_ARCH=$arch RESIDENT_HEIGHT=$h bash bench/resident/adaptive/simulate.sh \
            "$HEXAGON_SDK_ROOT" "build/search-$arch-$h" --search
    done
done
```

The worker at `5da1b76` reuses overlapping HVX row loads, compares cost and displacement together, reuses an unchanged coarse fit seed and selects tile plans in place. The search fixture isolates the first two changes. On Hexagon SDK 6.4.0.2, Tools 19.0.04, all four simulations matched the scalar hashes before and after. The table gives full functional simulator instruction counts including startup. To reproduce the baseline, run the same fixture and scripts with the algorithm headers from `c2a0ead`.

| Target | Baseline instructions | Optimized instructions |
| --- | ---: | ---: |
| v73 720p | 12,910,932 | 7,278,869 |
| v81 720p | 12,969,871 | 7,337,411 |
| v73 1080p | 16,732,112 | 9,095,597 |
| v81 1080p | 16,767,389 | 9,213,120 |

These counts cover isolated synthetic searches. They do not predict complete frame cost or on-device latency. That change left the modes alone.

### Shared search and camera scratch

The DroidDeck integration keeps the mode 70 search used by Zero 03 and moves camera fitting data off the dispatch stack. The [pinned search test](../integration/droiddeck-dev/BUILDING.md#check-shared-motion-search) checks scalar and HVX winners at both sizes, including odd costs, ties and borders. Both the app and standalone engine add the costs, shift right and pack the displacement key to break ties.

The Thor v73 tests on 20 December compared two changes against Zero 03. A fused vector average and shift-accumulate saved 2–3% of main-thread instructions in the simulator (SDK 6.4.0.2, Tools 19.0.04) but slowed search and fitting on hardware. **Only the stack change was retained.**

| Candidate versus Zero 03 | Change in median search and fit ticks | Image checks passed |
| --- | ---: | ---: |
| Camera scratch and fused arithmetic | +0.85% to +2.60% | 576/576 |
| Camera scratch only | −0.20% to +0.39% | 576/576 |

Each row covers 12 offscreen settings across 720p and 1080p, ×2 through ×4 and session or per-pair cache leases. Each setting ran Zero 03, candidate, candidate, Zero 03. Each leg used 12 warmups, 72 timed calls and six scalar hash checks per generated phase. Percentages compare the means of the two leg medians per build and show the range across settings.

With camera scratch alone, the median RPC time changed by −0.43% to +0.71% and the mean of the two leg p95s by −0.80% to +1.14%. All guard buffers remained intact and the workers reported zero losses. These measurements support a stack saving. Gameplay latency needs a separate test.

A second offscreen run used the v73 workers extracted from the signed Zero 04 candidate (APK SHA-256 `d6a95058f286882c942c66d4002db5667a6a86cc8db3a8d45654641b03465193`). Across the same 12 settings, all 576 scalar image checks passed. Search and fit medians changed by −0.63% to +0.24%, RPC medians by −0.52% to +0.30% and p95s by −0.58% to +0.85% against Zero 03. These small mixed changes give no clear speed advantage.

Both camera fits reuse one 20 KiB buffer per worker state. Compiling the mode 70 worker with `-fstack-usage` gave the same frame sizes for v73 and v81. For Compass the table shows the larger of the two specializations.

| Function | Before | After |
| --- | ---: | ---: |
| `Meridian::recover`, both sizes | 18,960 B | 280 B |
| `Compass::attempt`, 720p | 9,584 B | 288 B |
| `Compass::attempt`, 1080p | 13,616 B | 288 B |

Keep the 128 KiB FastRPC stack request. Each figure covers one function frame and excludes its callers and nested fits.

## Optional HVX simulator

With the Linux Hexagon SDK and simulator installed, the [adaptive simulator](../bench/resident/adaptive/simulate.sh) compares the scalar and simulated vector implementations. Supply five consecutive, tightly packed RGBA8 images in a single file. The test uses frames 0 and 4 as inputs and reuses the space between them for generated images. It compares hashes of intermediate data and outputs. It does not score the middle three source images as ground truth.

```sh
RESIDENT_HEIGHT=720 bash bench/resident/adaptive/simulate.sh \
    "$HEXAGON_SDK_ROOT" build/sim-720 "$FIVE_FRAME_RGBA"
```

Use an empty scratch directory and a matching height. [`test.cpp`](../bench/resident/adaptive/test.cpp) varies the output count by mode. It does not run every factor for every mode. If hashes differ, compare `reference.txt` and `sim.txt` from the first disagreement onward. A mismatch on the first luma or coarse line is upstream of the warp. The simulator exercises arithmetic without testing Android imports, FastRPC scheduling or physical hardware timing.

The `layers` rows compare a textured interior tile across 16 combinations
of primary and alternate motion. The four rows cover one, two and three
evenly spaced outputs and three unevenly spaced outputs. The first
number is the output count. The next two fields are the packed schedule
and a hash of the rendered pixels. The test then loads your five
images and compares the regular mode sweep. Both heights passed on the
tested SuperTux clips. An earlier 720p check also passed with the
skyline endpoints. Expect either full simulation to take several minutes.

### Worker pool profiling

For a narrower test, [profile.sh](../bench/resident/adaptive/profile.sh) runs just the requested modes on one pair. It uses the v73 QuRT worker pool and compares each result against the scalar implementation working directly on both full frames. Use a tightly packed RGBA8 clip, the zero-based index of the first endpoint, the gap (2, 3 or 4) and at least one mode from 55 through the latest supported mode. This example uses frames 12 and 14. It needs at least 15 frames.

```sh
mkdir -p build
RESIDENT_HEIGHT=720 SIM_WORKERS=4 SIM_LAYOUT=2 \
    bash bench/resident/adaptive/profile.sh \
    "$HEXAGON_SDK_ROOT" build "$CLIP_RGBA" 12 2 55 56 57
```

The script makes a temporary subdirectory in the selected parent and removes it on exit. Use one to four workers. Layout 0 reads the full images, 1 copies bands, and 2 retains their overlap. A direct path reports layout 0 even if the test requested a window. Each `profile` line identifies the height, gap, mode, worker count and actual layout, followed by counters for preparation, coarse search, model fitting, copying, planning, synthesis and total time. The total includes coordination between stages.

Use the default functional simulator for correctness checks. Set `SIM_TIMING=1` to enable the slower cycle model for comparisons on identical inputs. Neither setting measures a handset deadline. Look for a successful exit and `Worker and scalar hashes match`. The runner checks the input checksum, buffer guards, worker task counts and output hashes. The simulator can also print a semaphore teardown diagnostic after a run. We reproduced that diagnostic in a minimal QuRT program without any frame generation. A nonzero status or a failed comparison still requires investigation.

For a pixel comparison, set `SIM_PIXELS=1` on the same command. Both paths write RGBA8 outputs to the temporary directory after timing each mode. Allow about 48 MiB per 1080p ×4 mode for the two sets of generated frames. The script removes the directory on exit. The report compares the state signatures and adds the camera shape and coefficients in units of 1/128 when a fit is valid. For each phase it counts changed RGB pixels and alpha values separately. It also prints the mean absolute RGB difference, the largest channel difference and its first pixel, and the number of pixels with a channel difference of at least 16. These are differences between the two implementations. Measuring interpolation quality requires a withheld reference frame.

The pixel comparison is strict. A difference returns 1 after all slots are reported. Invalid comparison arguments return 2 and missing or incomplete results return 3. Without `SIM_PIXELS`, the original hash comparison remains in effect.

## Replay on Android

The [optional replay harness](../BUILD.md#optional-replay-harness) uses an [AImageReader window](../bench/resident/present/surface/window.hpp). It measures delivery into a private reader. It cannot measure physical scanout or controller-to-photon latency.

### Input and runtime

* The [producer](../bench/resident/present/producer.hpp) requires **exactly 33** consecutive opaque RGBA8 frames, tightly packed in one file with no header. At 720p that is 121,651,200 bytes. At 1080p it is 273,715,200 bytes.
* At ×4 it feeds frames 0, 4, …, 32 as real sources, then walks back through them. At ×3 the last source is 30. Reversing avoids an artificial cut at the loop boundary. Use a clip whose capture cadence matches the frame times you want to score.
* The device must already be able to run the matching owner and DSP skeleton. Use a trusted local directory with the loader dependencies available to the process. The harness does not enable the cDSP, provision the driver or grant permissions.
* Set `ZEROFG_TURNIP` to the absolute path of the desired driver file. The [benchmark loader](../bench/dispatch.hpp) verifies both the reported driver ID and that the requested file was mapped. It uses a `temp` directory next to the driver. Record the build and file hash. The app-side [client](../bench/resident/present/kit.hpp) instead borrows the host's existing device.

### Example run

On a prepared Android target, run from the directory containing `linked` and `owner`. Set `CLIP` and `TURNIP_FILE` to the device paths, and `CASE_DIR` to a new directory. Run each comparison with a fresh output directory.

```sh
(
    set -eu
    mkdir "$CASE_DIR"
    unset RESIDENT_GPU_CONTROL RESIDENT_IDLE_SETUP RESIDENT_POST_ACQUIRE
    export ZEROFG_TURNIP="$TURNIP_FILE"
    export RESIDENT_OWNER="$PWD/owner"
    export RESIDENT_WINDOW=1 RESIDENT_PLANES=1 RESIDENT_VTCM=3
    ./linked "$CLIP" 4 38 9 30 4 1 0 "$CASE_DIR" \
        >"$CASE_DIR/times.csv" 2>"$CASE_DIR/run.log"
)
```

[`linked`](../bench/resident/present/link/main.cpp) takes the clip, factor, mode, seconds, source Hz, worker count, power corner, a reserved zero and a directory argument. The example requests 30 real inputs/s and three generated images per pair. It uses default publication. To test integrated Post, set `RESIDENT_POST_ACQUIRE=1` after the `unset`. Presence flags in this harness stay enabled even when set to `0`. For 1080p, use all matching binaries, the larger clip and `RESIDENT_VTCM=18`.

## Plane import on a device

[transport_check.cpp](../bench/resident/present/link/transport_check.cpp) runs the presenter client with real workers. A second worker gets the same frames from a CPU mapping alone, and every pixel of both answers must match. It covers 720p and 1080p with both input formats, opens no window and needs no clip.

Build the client, both workers and the kit's `host.cc` and `portable_device.cc` first. `$harness` is the folder of the [replay harness](../BUILD.md#optional-replay-harness), which has the last two as objects.

```sh
ndk="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
"$ndk/aarch64-linux-android33-clang++" -std=c++20 -O2 -fPIE -pie -static-libstdc++ -DFMT_HEADER_ONLY \
    -DRESIDENT_HOST_ONLY -DRESIDENT_PRESENTER -DVK_USE_PLATFORM_ANDROID_KHR -DZEROFG_ADRENOTOOLS \
    -I"$FMT_INCLUDE" -Ibuild/app/kit -Ibench -I"$kit/host/portable/include" -I"$kit/include" \
    -I"$ADRENOTOOLS/include" bench/resident/present/link/transport_check.cpp build/app/libzerofg_hexagon.a \
    "$harness/host.o" "$harness/portable_device.o" "$LOADER/libadrenotools.a" \
    "$LOADER/lib/linkernsbypass/liblinkernsbypass.a" -landroid -ldl -llog -o build/transport_check
```

On the device, keep each `owner` beside its own `libresident_skel.so`.

```sh
./transport_check "$PWD/720/owner" "$PWD/1080/owner" 38 auto
```

The last two arguments are the mode and `auto`, `dmabuf` or `ahb`. Set `ZEROFG_TURNIP` to a Turnip build to use it in place of the system driver.

On a Thor (Adreno 740, Hexagon v73, 1 January 2027) no pixel differed in any run.

| Driver | Import | Modes |
| --- | --- | --- |
| Qualcomm build `69e13475cb` | Android hardware buffer | 38, 70 |
| Turnip | DMA-BUF | 38 |
| Turnip | Android hardware buffer, forced | 38 |

Other GPUs and drivers pass the same checks or are refused. None has been run.

## Interpreting results

1. **Run configuration.** Verify the selected `loader=`, `renderer=hexagon`, expected geometry, `link ready handles=9`, a successful owner exit and the closing `resident done` line. Verify the command exit status. A CSV alone cannot prove teardown completed.
2. **Count batches and leases separately.** `batches` counts accepted pairs. `cold` counts pairs requiring a fresh sequence. `completed` counts published batches. `submitted`, `ready` and `released` in the surface summary count individual synthetic claims. Inspect `yields`, `stalls` and `repeats` before interpreting timing.
3. **Read the timing totals.** The [adapter](../bench/resident/present/adapter.hpp) accumulates nanoseconds across completed batches. Divide by `completed` and 1,000,000 for mean milliseconds per batch, only when `completed` is positive. A batch can contain several images.
4. **Check the pixels.** The [reader](../bench/resident/present/surface/window.hpp) samples one RGB position per motion cell, with offsets varying by cell. This is a sparse integrity check. Use the viewer or full-frame comparisons for narrow lines and local artifacts.

| Log field | Interval or count |
| --- | --- |
| `fence_ns` | Adapter thread waiting for Vulkan capture to finish |
| `rpc_ns` | Processing call seen by the adapter, including the owner round trip |
| `notice_ns` | Worker completion to observation, including publication queue availability on the default path |
| `publish_ns` | Separate publication submission through observed fence completion. Zero for integrated Post. |
| `publishes`, `acquires` | Standalone batch publications versus committed integrated image acquisitions |
| `service_ns` | Sum of time the owner spent inside `resident_process`. This is already within the linked call, so adding it to `rpc_ns` double counts work. |

In [`times.csv`](../bench/resident/present/surface/session.hpp), `index=0` is a real image. Synthetic rows carry `a`, `b`, `index` and the actual `factor`. Compare the same source IDs and timestamps. The scheduler can shorten a pair. `sample_sum` and `sample_peak` measure sampled disagreement with the expected implementation. `truth_sum` and `truth_peak` compare with a withheld frame when the phase falls on one. A value of −1 means that comparison was unavailable.

`arrival_ns` is the reader's observation. [`target_ns`](../bench/resident/present/surface/targets.hpp) comes from the desired presentation time and can be zero when no timing metadata was present. To request display timing, set `RESIDENT_DISPLAY_TIMING=1` and check the `display_timing advertised=… enabled=…` line. A requested target does not prove scanout at that time.

### Capture every generated image

For an untimed **resident** quality run, use the linear planes, an adaptive mode, zero rounds and full verification (16, 10 or 8 pairs for ×2, ×3 or ×4). Set `RESIDENT_FRAME=all` and give the harness a new output folder. The observer rejects partial verification and out-of-order writes. This option belongs to the resident comparison harness. Leave it unset for timings and presentation tests.

* `sequence.rgba` contains each pair in order, each generated time within the pair, then Turnip followed by Hexagon at that time. Each image has width × height × 4 bytes. Expect 32, 40 or 48 images. There are no real frames or file header. A single zero-based pair number instead of `all` still selects just one pair in `selected.rgba`.
* `detail.csv` describes the generated images in the same order. `models.csv` describes the independent scalar verification. For modes 50 and later, `camera.csv` also describes its fit per source pair. Tiles on a fully projected pair have no ordinary fine motion plan. Use the projection trace for those pairs.
* Retain the input and driver identities locally. Check the frame count, alpha and color statistics against the traces before comparing metrics. A score over generated images alone measures a different sequence from one that interleaves real frames.

## Session failures

| Symptom | First check |
| --- | --- |
| `invalid generator options or channel` | Validate the extent, exact input format, mode and connected Unix packet socket. The failed open consumes its descriptor. |
| `unsupported layout` or `mismatched DSP build` | Check client dimensions, owner height, skeleton search path and VTCM flags as one set. |
| `requires tight RGBA plane` or `linear layout mismatch` | Check allocator stride and the imported modifier, offset and row pitch. A padded image is incompatible with this path. |
| `no plane import (…)` | The message gives each import's reason. Check the [extensions enabled on the device](../bench/resident/present/link/APP.md#importing-the-planes) before suspecting the driver. |
| `driver does not store Android planes as the tight rows the NPU reads` | The driver's storage is incompatible with the worker. Use a driver with DMA-BUF import. |
| `kRequestValidation` | Compare the two IDs, image/view identities, phase fraction and timeline arrays with [the request checks](../bench/resident/present/lease.hpp). Check for a duplicate held phase. |
| `kQueueBusy`, `kPreparationYield` or `kSyntheticPool` | The scheduler can yield. Look for an unfinished previous batch, a busy queue or held leases. Never recycle a slot still being read. |
| `Post before observation` | Verify the patched presenter translation unit was compiled. Check the ready poll and the acquire path selected at startup. |
| `kAdapter`, failed generation or owner disconnect | Keep the failed output out of Post, retire readers safely and create a fresh session after determining the cause. |
| `finish()` returns false | Look for an unobserved or unreleased slot, a failed release or an unsuccessful closing exchange. |

## Reporting results

Record the Neuron+ and ZeroFG revisions, patches, driver build, resolution, mode, actual factor, source cadence, clip identifier, publication path, workers, corner and duration. Include the first failing pair and phase, observed symptom and whether the scalar path reproduces it. Share only inputs you can redistribute.

For performance work, change one variable per comparison, reverse the trial order and keep the competing load and measurement window fixed. Report delivered frames, gaps and failures alongside throughput. For quality work, include the local crop coordinates and a full-frame metric. The [skyline case](../examples/README.md#midpoint-error-map) is a small example of why both help.
