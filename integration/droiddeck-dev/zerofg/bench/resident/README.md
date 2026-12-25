# Resident interpolator replay notes

[Prepare mode 70](../../../README.md#applying-the-engine-patch) from
`108f5eb4` and the two patches. Follow source links in the repository
checkout. In the prepared engine use paths relative to `bench/resident/`.
Its pipeline, scroll detector and profiling script differ from those in
the standalone checkout.

The historical replay commands assume the original Thor workbench,
including its capture files, analysis scripts and
`reports/zerofg-resident.md`. These inputs are outside the Android export.

This is an experimental 720p or 1080p RGBA8 replay client for Hexagon v73 and Android Turnip. The GPU control uses ZeroFG. The other paths run an independent block matcher and synthesizer with four vector workers. No neural weights or LSFG sources are required. The portable part lives in [engine.h](../../../../../bench/resident/engine.h). It expects opaque inputs. The [DSP pool](../../../../../rpc/tf_pool.cpp) and [power management](../../../../../rpc/tf_power.cpp) are in the prepared tree’s `rpc/` directory. Review those dependencies separately before proposing code upstream.

The mode sections below stop at 63. DroidDeck Zero uses 70 by default. Later modes are in the [algorithm guide](../../../../../docs/algorithm.md).

## Adaptive motion experiments

`adaptive/pipeline.h` uses an eighth-size search in both directions, full-resolution matching and spatial consensus. A tile can supply two velocities. The synthesizer picks between them per pixel using agreement across the real frames and a short horizontal neighborhood. A stationary guard protects matching pixels. Modes 10 and 11 refine in eight directions using two or four sample rows. Mode 12 refines one axis at a time with four rows. Modes 13 and 14 add fractional sampling to 11 and 12. Mode numbers identify experiments, without implying a quality order.

Mode 15 filters the primary motion only. Mode 16 limits filtering to tiles with a single motion of at least four pixels on either axis. Both share the same scanline optimization. Integer tiles check all bounds once. Fractional tiles reuse horizontally filtered rows across adjacent output rows. A border path replicates edge pixels without loading outside the allocation.

Modes 17 and 18 add visibility checks to modes 14 and 15 respectively. In a strongly supported two-layer tile, both use whole-pixel secondary samples. If the primary match is poor, test whether exactly one primary endpoint follows the other motion perfectly. In that case, the opposite endpoint can supply background revealed by the moving layer. Exact stationary agreement and strong matches still take precedence. No classifier, test-region coordinates or reference frames participate in this decision.

Mode 19 keeps the synthesis of mode 18 and replaces the dense 41×17 coarse search with 421 candidates. Search all offsets in the central 15×9 cells at one eighth scale. Further out, alternate cells like a checkerboard up to 192 horizontal pixels. Restrict the most extreme vertical moves to 64 horizontal pixels. This frees enough search work to extend the pan range. Mode 20 adjusts the motion penalty and stops refinement earlier. Mode 21 also scores the full-resolution patch anchored on the incoming frame only. Mode 22 uses the same search as 21 with integer sampling.

Use `RESIDENT_RING=1 RESIDENT_COMPARE=1` to time direct Vulkan, the previous staged mode 7 or 9 and the selected staged mode in one process. Path 1 in this configuration includes the return copy. Pixel verification still compares the selected mode before and after the copy. Slot zero starts a new sequence. Subsequent rolling slots must increment by one and reuse the previous incoming real. Restart at zero to switch from the original pyramid to the adaptive one.

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all adaptive/check.cpp -o "$scratch/check"
"$scratch/check"
bash adaptive/simulate.sh "$sdk" "$scratch/sim" "$fusion/streams/s148"
```

The adaptive simulator uses frames 0 and 4 and compares both pyramid levels, both motion fields and the rendered timestamps against the host.

### Scrolling with multiple moving layers

Mode 55 keeps the camera and integer scrolling (`adaptive/scroll.h`) tests from mode 54. Where those and the flat-layer checks find no model, [translation.h](../../../../../bench/resident/adaptive/translation.h) checks the coarse motion peaks on textured strips. A different, denser sample must confirm a substantial improvement over stationary pixels and a small tail of large errors. A recurring pattern of stationary lines can veto a proposal. The check along rows applies to vertical motion and the check along columns applies to horizontal motion.

An accepted shift competes in the existing local pipeline. It cannot select whole-frame projection or excuse a cut. When guidance is enabled, a half-speed candidate gets a spare vector lane for slower backgrounds. On tiles with two moving layers, if both explain a pixel exactly, prefer the local winner only when the verified shift also agrees. Otherwise keep the previous tie rule. This preserves the alternate when it is the only exact match.

In `adaptive/footage.cpp`, `translation=1` identifies this proposal, `valid` includes it, and `guide` says whether it guided the fine search. `scroll=1` remains the separate exact integer path. `projected` means whole-frame projection. Use `adaptive/check_translation.cpp` at both heights for deterministic shift, overlay, alias, parallax, layer, rejection and error-path checks. The implementation is experimental. The default mode is unchanged.

Mode 61 is opt-in. It separates real-pair motion from display timing.
The scroll detector in `adaptive/scroll.h` first searches integer shifts
up to ±200 pixels horizontally and ±72 vertically. At least three of
four neighborhoods must match. An independent check then demands
95% exact agreement and a clear advantage over staying still. This
lets an eight-pixel scroll work at ×3 and a 23-pixel scroll work at
×4. It rounds only when placing a generated image. The coarse fallback
and two-sheet alias ranking keep the same ×4 tie preference for every
schedule. An exactly repeating tile map can still have several
indistinguishable displacements. Shorter motion wins close scores.
If the shortest proposal fails, the strongest remaining match within
the same allowance gets one independent check. This recovers an exact
46-pixel scroll that looked like 45 on a few short, flat samples.

Run `adaptive/check_scroll.cpp` at both heights for exact colors,
diagonal motion, fixed panels, irregular phases and moving bands.
The ZeroSR handoff check in `adaptive/stack/README.md` tests the same
endpoints against different display schedules. This remains an offline
experiment. There is no change to the default mode.

### Recovering large diagonal turns

Mode 61 fits steep turns with a wider vertical range and a second search. The
[algorithm guide](../../../../../docs/algorithm.md#large-diagonal-turns) explains it, and the
[results](../../../../../RESULTS.md#mode-61-on-large-turns) compare modes 60 and 61.

The wider lens and scrolling sweep (workbench `adaptive/rotate.cpp`) covers 60
sequences per height, including curved projections and flat motion.
Across 3,600 generated images per height, mean error went from 3.544
to 3.541 at 720p and 3.134 to 3.118 at 1080p. Error increased on 38
and 46 images respectively. Both modes still mistook four pairs at
720p and nine at 1080p for cuts. Two troublesome 46-pixel scrolls now
agree with their references on the host and in the v73 simulator.

On 40 recorded sources, four disjoint 13-frame windows per source
gave the same scores and decisions for both modes on all 3,680
generated images. This supports a narrow benefit on large turns.
The checks above give no device pacing result.

### Roll, layer boundaries and scene changes

Mode 62 fits roll, blends the borders between layers and checks scene changes.
The [algorithm guide](../../../../../docs/algorithm.md#camera-roll-and-layer-boundaries) explains it, and the
[results](../../../../../RESULTS.md#mode-62-on-camera-roll-and-layer-boundaries) compare modes 61 and 62.

Run the checks from the resident directory with assertions enabled.

```sh
mkdir -p build
for h in 720 1080; do
    for name in bank junction change bands remaining; do
        g++ -std=c++17 -O2 -Wall -Wextra -Werror -DRESIDENT_HEIGHT=$h \
            "adaptive/check_$name.cpp" -o "build/$name-$h"
        "build/$name-$h"
    done
done
```

These checks cover both endpoint orders, half-step and uneven phases,
the four border orientations, failure returns from the worker pool,
visibility near the horizon, fades and a simulated overlay. Timing on
a handset, different drivers and actual display pacing remain untested
for this mode.

### Wide turns with a fixed display

Mode 63 searches rolling turns further out and keeps the pixels near a fixed
display still. The [algorithm guide](../../../../../docs/algorithm.md#wide-turns-with-fixed-overlays) explains it.

Build `adaptive/oblique.cpp` for 720 or 1080 rows. Run the resulting
executable with `--wide` to compare 62 and 63 on the same rotations. The band and
remaining-slot checks above cover early release and irregular phases.

## Build and check

For a renderer-only check, `adaptive/profile.sh` can
also target the v81 simulator. From this directory, use a 1080p RGBA8
stream of at least 31 frames and the SDK root. The script extracts frames
28 and 30, checks the midpoint against the scalar implementation separately
for each mode, then removes its scratch directory.

```sh
bash adaptive/check_profile.sh
for arch in v73 v81; do
    SIM_ARCH=$arch RESIDENT_HEIGHT=1080 SIM_PIXELS=1 \
        bash adaptive/profile.sh "$sdk" /tmp "$clip" 28 2 69 70
done
```

On the F1 reference (64 frames at 140 s, 1080p area resize, SHA-256
`d7bd4070c70cb8a52135f4438844da3bb6d23f8994d4a9a2603d102b279855b5`),
both simulator targets agreed with their respective scalar outputs at
every pixel in modes 69 and 70. The four-worker test used rolling bands
and ordinary allocated memory. It bypasses jitter, upscaling, FastRPC,
VTCM acquisition and display. It cannot predict phone access, speed,
available scratch or quality against the withheld frame. Default counters
come from functional simulation. Use `SIM_TIMING=1` for model cycles.

The historical comparison used Linux, Android NDK 30, Hexagon SDK 6.4.0.2, the SDK’s QuRT v73 simulator and Python 3.11+ with NumPy. The workbench notes `../hardware/README.md` and `../hardware/fusion/README.md` cover the Android loader and ZeroFG `40eee73942ec8f8e3ab3e6401cb4a1e2a1391873` with direct RGBA8 and prebuilt shaders enabled. The comparator links the public static library, without the BacterIA patch. In this directory, with the NDK selected by `ANDROID_NDK_HOME`, run

```sh
bash build.sh "$out" "$sdk" "$pr" "$fusion/arm/libzerofg.a" "$adrenotools" "$base/loader"
bash simulate.sh "$sdk" "$scratch" "$fusion/streams/s148"
```

Supply 33 consecutive tightly packed raw RGBA8 pictures per stream, 121,651,200 bytes each stream. The simulator takes the first five, uses 0→2→4 as inputs, and checks two consecutive pairs. It compares a scalar x86 build with fused HVX for each luma grid pair, coarse and refined fields, and all six output hashes. Use separate build and scratch directories. No device is required for these checks.

### Fast camera turns

Once the worker recognizes a camera turn, it does work that a slow pan never needs: fit a camera, look for a weapon or
hand that stays with the screen, and draw every tile through the camera's projection. Until 23 December 2026 that took
18 to 29 ms a pair at 1080p in Skyrim on the Thor, against 4.5 to 7.5 ms for a slow pan. Now it takes 7.5 to 12 ms. Tracing each task on the device showed
where the time went.

| Cause | Change | Where |
|---|---|---|
| The foreground detector read the eighth-size images one byte at a time from VTCM, which the scalar units reach without a cache | The images stay in cached memory, and the detector works on whole vectors | [worker.cpp](../../../../../bench/resident/worker.cpp), [foreground.h](adaptive/foreground.h) |
| Parts of the detector ran on one thread | They run on all four | [foreground.h](adaptive/foreground.h) |
| Every strip evaluated the camera's projection again for each corner and output | A drawing task evaluates it at tile corners and edge centers and interpolates; the result is within 1/16 pixel of the exact one | `Project::Mesh` in [project.h](../../../../../bench/resident/adaptive/project.h) |
| Every sample was looked up in the foreground mask | One lookup clears a whole strip | `Project::clear` |
| Strips that cross the picture's edge fell back to single pixels | They have a vector path | `Project::fringe` |
| A camera fit measures another sparse grid at each step, so its last steps wander about the answer by up to a pixel and never got small enough to stop | A fit ends when its last four steps lead less than half as far as they are long, and takes their mean | [settled.h](adaptive/settled.h) |
| Fits that had no chance ran all their steps | A new fit stops at step 6 or 9 if it can no longer reach the residual it needs | `Bank::fit` in [bank.h](../../../../../bench/resident/adaptive/bank.h) |

The scalar code is the reference and the vector code equals it byte for byte. The first five changes do not alter a
decision; the interpolated displacements move some samples by 1/16 pixel. The two about fits change which of several equally good cameras is
chosen. `check_mesh.cpp` compares the interpolation and the lookup with what they replace. The measured times are in
[What each stage costs](../../../zerosr/measurements/COST.md#fast-camera-turns).

## Android presenter callbacks

The [portable kit experiment](../../../../../bench/resident/present/kit.hpp) accepts the public per-frame generation, poll, release and shutdown callbacks. It borrows the host's Device B, converts packed 10-bit or copies 8-bit sources, and publishes sampled linear views from a bounded pool. Enable the build explicitly. A host change is required before using this adapter.

## Direct Android output

Set `RESIDENT_PLANES=1` in place of the ring and comparison switches for a three-way run with an adaptive mode. The client allocates three input and six output hardware buffers, all 1280×720 RGBA8 with the compositor's color-output, sample, overlay and rare CPU access usage. It rejects non-tight stride, ambiguous backing files, aliases and a mismatch between a CPU lock and the linear DMA-BUF contents. Only its own validated handles are registered. The DSP and Vulkan imports stay live for the run. No installation, display transaction, device service or shader modification is required.

| Path | Work from ready, GPU-resident real images to the completion point |
|---|---|
| 0 | ReallyZero into ordinary GPU images. This lower bound omits presenting the real. |
| 1 | Copy the incoming real into a linear slot, then ReallyZero directly into separate linear storage images. One queue submission and fence. |
| 2 | Same producer copy and fence, then a synchronous FastRPC call. Hexagon reads both real slots and writes and flushes each generated slot. No GPU return copy. |

Both linear paths copy both reals on the first pair and rotate the incoming slot thereafter. The GPU baselines use separate interpolators to keep their amortized surface searches at the same age. Quality mode compares the two GPU paths with identical history, verifies the source and generated frames via Android locks, and checks the generated pixels again via Vulkan. Pass positive `verify` to also exercise warmed GPU parity and scalar vs HVX. Reusing slots is synchronous here. A compositor must instead wait for a slot's release and keep source slots pinned across pairs. The timing ends at buffer readiness and excludes scanout and consumption by Android.

The new `attach` and `process` methods are private to the trusted client. Attach a pool of 3–12 distinct DMA-BUFs once with their validated allocation lengths. For each pair pass the previous and current indices followed by one, two or three distinct output indices in timestamp order. A nonzero sequence must be consecutive and use the last current slot as its previous slot. Use zero to restart. A rejected call never invokes GPU motion. Release the remote handle before unmapping and closing the host descriptors.

## Local memory

Set `RESIDENT_VTCM` for the lifetime of a standalone replay. Leave it unset to keep frames in the original DDR-backed mapping. Acquisition failure is an error. No other client or tensor runtime should be competing for the same compute resource.

| Value | Local memory policy |
|---|---|
| 1 | Place both reals in vector tightly coupled memory (VTCM) during each call. Refill the previous real on every pair. |
| 2 | Neither real is placed. Until 23 December 2026 this put the two eighth-size images in VTCM; see [Fast camera turns](#fast-camera-turns). The worker still accepts the flag and the clocked calls still require it, but the levels now stay in cached memory. |
| 3 | Combine 1 and 2. No dependence on VTCM surviving between calls. |
| 5, 7 | Experimental reuse variants of 1 and 3. Sample the previous real against its pinned original every 64 KiB and at the end. On a failed check restore the entire prior image from that same original. |

All placements fuse the incoming real copy, if needed, with luma reduction. The sample check in 5 and 7 targets whole-allocation loss. It cannot rule out local damage. Use 1 or 3 to remove the dependence altogether. Inputs must stay immutable until processing finishes. The worker reports the number of calls, prior-image refills and detected losses at shutdown.

For an untimed diagnostic set `RESIDENT_PLANES=1 RESIDENT_INSPECT=1` with raw frame caching enabled and a positive scalar count. The additional RPC compares both local copies to the physical Android inputs *after* the render call, so a lost copy need not imply a wrong output. In this diagnostic only, all scalar differences are counted instead of aborting on the first. Check `unequal`, `compare_pixels` and `retained` in stderr. Normal validation still fails immediately on any differing pixel.

### Higher resolutions

Build the Android client and the DSP module together. The IDL now has a geometry check, and the host must see the expected width, height and row pitch before it registers any frame buffers. The default build uses 1280×720. Set `RESIDENT_HEIGHT=1080` on `build.sh` and `adaptive/simulate.sh` for 1920×1080. Supply 33 successive opaque RGBA frames of that size to the Android harness. Only modes 10 and up support the wider frame. Use `RESIDENT_PLANES=1` and `RESIDENT_VTCM=2` for the two small matching images alone.

For modes 24 and up, `RESIDENT_VTCM=10` copies a complete band of both source images at a time. With `18`, the overlapping rows move inside local memory and only the incoming rows need another read. Neither retains full-resolution data across calls. Band boundaries leave room for the maximum motion, the secondary visibility check, the vote radius and any edge smoothing. The DSP refines, votes and writes each row once. A subsequent scene cut replaces all speculative outputs before publishing them. The banded timing includes copying and shifting in the refinement column.

Run this from the resident directory on a Linux host to compare the windows with unpartitioned rendering at both sizes. The test checks reversed task order, a partial last row, clipped motion extremes, scene cuts, independent output order and error handling.

```sh
for h in 720 1080; do
  g++ -std=c++17 -DRESIDENT_HEIGHT=$h -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
      -fno-sanitize-recover=all adaptive/check_bands.cpp -o "/tmp/check_bands_$h" && "/tmp/check_bands_$h"
done
```

### Blending across tile edges

Modes 24–26 compute the plan of every tile once. For single-motion tiles, also warp from the neighboring horizontal and vertical estimates toward each edge. Keep the original if it explains the pixels exactly or the neighbor disagrees strongly. Otherwise vary the neighbor's share from one quarter to three quarters based on distance and match quality. Preserve tiles with two motion candidates and avoid borrowing through a confirmed visibility boundary. Both inputs are immutable and every output strip has one writer.

Mode 24 uses fractional primary and neighboring predictions. Mode 25 rounds the neighboring positions to whole pixels. Mode 26 rounds both. In the timing fields the plan collection is included in refinement. All overlap samples and blends are included in drawing.

On Hexagon, the 5×5 vote for each row runs across 40 halfword lanes. The vote keeps the raster order tie break and excludes padding, even when selecting the runner-up. The simulator compares the result with the scalar vote for every tile of sixteen constructed fields. Mode 27 uses this vote without overlap. Modes 25, 26 and 28 merge the left and right neighbor samples before calculating the time blend and match cost when all taps stay in bounds. The clamp path handles edges. Outputs are unchanged by these specializations.

### Stationary strokes over motion

Mode 39 keeps the motion estimates from 38. It looks for an unchanged pixel beside a changing, high-contrast neighbor on four rows of a tile. When a moving trajectory would sample a stationary stroke in just one real frame, the other endpoint can still show the background. This applies to both grids. A single covered tap can contaminate a bilinear sample, so all taps on the other side must show change. The replacement keeps a quarter of the original disagreement when it enters the final guard. Tiles with an established second layer retain their own visibility test.

The [implementation](../../../../../bench/resident/adaptive/occlusion.h) uses the same real images as motion estimation. The repair is independent of training data and screen coordinates. It requires exact equality for the stationary pixel. Compression, opacity and animated text can all limit its reach. Compare with 38 on the same inputs and include moving textures that briefly appear stationary.

### Slow motion and fractional color

Mode 38 extends mode 37 in two places. On the shifted and main grids, a fractional spatial filter has already rounded up at half steps. The fractional path rounds temporal halves down to reduce the repeated upward bias. Thirds, integer positions and the special two-layer renderer keep their earlier arithmetic.

Two similar integer velocities can also be two estimates of one surface. Where the sum of their horizontal and vertical differences is at most five, the estimator can keep just the dominant trajectory or the nearby corrected center. Even one strong original match (cost ≤640 in the local 5×5 neighborhood) vetoes that decision. This protects slow HUDs moving relative to the background. Classification and history still see the original field.

### Scene changes

Mode 23 checks the full-resolution residual and the agreement between adjacent vectors after refinement. A coherent pan, a local wipe, or a nearly uniform change in exposure can veto the cut. At a cut, each generated slot repeats the nearest input, choosing the previous input at an exact midpoint. The two inputs do not encode when the edit actually occurred.

The controls include hard cuts at multiple offsets (913), persistent bars and a stationary overlay across cuts (914), a dissolve (916), sudden exposure changes (917), a wipe (918) and a stationary fade up from black (919). To reproduce the private edit control (915), supply `--recorded <streams>` with s127, s141, s148 and s227. Only the fixture generator knows the edit positions.

Modes 27 and 28 add two shortcuts to 23 and 25 respectively. If a sparse luma check sees no changes, compare **every byte** before copying a repeated real into each output. A global fade can also bypass search. The two frames must change mostly in the same direction and sampled intensities must follow the ratio of the two means on a second grid. This check is approximate. An obscured motion in very dark areas can be mistaken for a fade. It only selects stationary interpolation. Both shortcuts still prepare the incoming pyramid for the next pair.

Modes 29 and 30 start from 27 and 28. Keep the local 5×5 vote unless a wider 7×7 neighborhood has two distinct velocities with strong support. Require at least 13 votes for the first, 3 for the second and 24 combined. When the endpoints of the secondary motion agree exactly at a pixel, prefer it over the main motion. Otherwise keep an exact primary match. This helps thin overlays that occupy only a small part of a 32×32 tile. It can still pick the wrong surface on repeated patterns. Modes 31 and 32 use 9×9 support with thresholds of 20, 4 and 38. Even modes in this group apply the overlap filter. The examples in the inspector are for evaluation only. None of the decisions use scene IDs or HUD coordinates.

Modes 33–35 add a second lattice shifted 16 pixels along each axis. Each shifted patch selects from the four surrounding velocities and zero by comparing the two real images around the trajectory midpoint. A distance table blends the two predictions in quarter steps. It leaves exact matches and identified layers alone. Mode 33 rounds the shifted samples to integers. Mode 34 uses fractional positions. Mode 35 also rescores uncertain primary matches in the middle of the trajectory, including a one-pixel correction. Mode 36 applies the same correction to 29 without the second grid. The scene detector still sees the original field. The HVX code shares a strip of filtered pixels between adjacent tiles within each worker task and phase. No generated image becomes a motion input.

Mode 37 compares the original and midpoint-corrected votes. It keeps the original pair of motions if correction erased a supported second layer. Where the corrected vote says the main surface is stationary, the original vote again supplies the motion. For these stationary candidates with a single surface, constrain each final channel to the range of the two unwarped real samples at that pixel, with four levels of tolerance. This limits stray colors entering thin graphics while letting a supported second surface cross. All coordinates, including the diagnostic crops, use the same rule.

Mode 37 uses two barriers on the four-worker path. The first group reads the immutable refined field and computes both the original vote and the midpoint corrections. The second group reads the corrected field to recompute the local vote and the shifted grid. Row tasks own disjoint destinations. For a rolling window the two groups have different halo sizes, so their row offsets are tracked independently. The scalar reference still runs all corrections, votes and shifted searches in order.

Each HVX task keeps two 32-row strips per phase. Holding the shifted colors and their 32-bit match costs separately costs 16 KiB per phase before alignment and keys. This lets the main pass protect both colors with the same two real samples. On a stationary main trajectory, the central blend is already the unwarped prediction. The shifted prediction can still contribute where the real frames disagree. Neither optimization changes the intended pixel values.

### Looking for block artifacts

New traces also provide `offset_edge`, `offset_near` and `offset_n` for grid lines shifted by 16 pixels. Use the same formula on both grids. Moving a discontinuity to another line is easy to mistake for removing it. The `dense` column counts full 32×32 cells containing at least 256 pixels off by 32 or more in at least one RGB channel. `worst_block` is the largest such pixel count in any complete cell. A cropped bottom cell contributes to the full-image metrics and is excluded from these two counts.

Set `RESIDENT_DETAIL=1` during quality checks to add `detail.csv`. The two rows per output score the RGB residual (generated minus hidden frame). `squared` sums squared errors, `severe` counts pixels with a channel off by at least 64, and `peak` is the largest channel error. To measure visible changes across the 32-pixel grid, compute `(edge - near/2) / edge_n`. This compares absolute differences in residuals across each tile boundary with those one pixel inside each side, counting horizontal and vertical edges separately. Report both the absolute boundary error and this excess. A blur can hide a boundary while losing real detail. `temporal / temporal_n` compares residuals of consecutive pairs at the same phase. The first pair has no temporal samples. This measures error variation at fixed screen coordinates, without motion compensation.

To capture a local example, set `RESIDENT_CROP=gauge`, `menu` or `world` with linear slots, full scalar verification, and inspection disabled. This also enables detail rows. `crop.rgba` contains tightly packed images in slot, phase, renderer (Turnip then Hexagon), row and pixel order. `tiles.csv` records the verified scalar reference's local match, selected motion and optional alternate, one row per 32×32 tile per pair. The final decision is per pixel. No pixels, tile logs or reference checks are collected during timing.

## Replay

Follow the Thor handoff for the device lease, rollback, preflight, cDSP and service state, and release. Use a fresh private temporary directory. Keep the DSP skeleton under its own subdirectory, the executable in the working directory and each Turnip build next to its loader companions as in the Android benchmark. The process needs a working FastRPC environment, the directory containing `libresident_skel.so` on `ADSP_LIBRARY_PATH` and the absolute driver path in `ZEROFG_TURNIP`. Do not install the binaries. The following examples assume those paths are set and the output directories already exist.

```sh
export RESIDENT_RING=1
./resident s148 4 9 0 0 4 1 8 quality >quality/times.csv 2>quality/err
./resident s148 4 9 3 0 4 1 0 throughput >throughput/times.csv 2>throughput/err
./resident s148 2 7 3 60 4 1 0 paced >paced/times.csv 2>paced/err
```

Arguments in order are the stream, factor (2, 3 or 4), mode, rounds, real input rate (0 for unpaced), workers, power corner (1 requests turbo), number of initial pairs to compare with scalar and output directory. Zero rounds or positive scalar count runs a separate pixel check. Quality reads every output back, compares the two output paths byte for byte and scores hidden frames. Timing runs have no host pixel readback. Both renderers return all generated outputs together. The GPU records distinct phases with matching pair sequences, so its own reuse logic stays enabled.

For ×3 use an adaptive mode with `RESIDENT_PLANES=1` or disable the legacy comparator. Ten consecutive pairs span frames 0–30 inclusive. The last two input frames are unused. Both spatial taps and time weights use thirds rounded to the nearest byte. In the score file phase 1 and 2 refer to thirds at ×3. At ×2 and ×4 phase codes are quarters as before. Example for a 40 Hz source and 120 Hz target with full verification:

```sh
RESIDENT_PLANES=1 RESIDENT_VTCM=3 ./resident s148 3 19 3 40 4 1 10 tripled >tripled/times.csv 2>tripled/err
```

- **Mode 5** uses two sampled rows per full-resolution match, four neighbor proposals and eight directions at each refinement step.
- **Mode 7** adds per-pixel stationary agreement. **Mode 9** renders the same three images in one traversal at ×4. Use 7 for ×2 and 9 for ×4.
- Modes 1–4 and 6 were search, phase and sampling controls. Mode 8 checks four rows with the guard enabled.
- **Path 0** runs direct ZeroFG. **Path 1** returns the DSP output in shared memory. **Path 2** additionally copies generated pixels to Vulkan images. With the ring enabled both DSP paths import new real pixels from Vulkan. With the flag unset path 1 uses preloaded sources and path 2 still copies them. The mode 5 matrix used preloading on path 1. Its path 2 used monotonically advancing offsets.
- `RESIDENT_IDLE=1` adds path 3, a paced empty leg. Unset it for three-path sweeps. Set four rounds with idle, three without it. Each rotation runs every path forward and backward. The control process holds its session throughout. CPU scheduling, cache maintenance, fences and RPC time are included in elapsed pair times. Session creation, model setup, initial image uploads and presentation are excluded.

For the load experiment, launch a second process `./resident load s148 12 >other.csv 2>other.err` in the same directory and driver environment. Start the four-path paced run after the competitor emits `competing`. Wait for both processes. Use 21 seconds for ×2 at 30 real inputs/s. The competitor has no DSP handle. Completed midpoint timestamps are buffered and printed after it stops. The analyzer requires continuous coverage, strict timestamp order, matching driver hashes and revisions, exact leg durations and the scheduled rotation. It counts completions in half-open intervals. The 120 Hz test counts batches taking over 8.33 ms including lateness with respect to their scheduled start. No swapchain participates.
