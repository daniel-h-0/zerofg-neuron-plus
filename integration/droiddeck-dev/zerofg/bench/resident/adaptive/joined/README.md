# Jitter reconstruction followed by Neuron+ ×2

Record of 17 December 2026. The hybrid and cross resolves tested here are four-phase ones. ZeroSR's default temporal stage is now the [accumulator](../../../../../ideas/jitter_trial/truth/README.md), which this page did not test.

## Integration handoff

Keep mode 70 and the inline pair contract unchanged. The most useful opt-in
candidate in these tests is the ZeroSR team's **cross** resolve on stationary
detail. It uses both channels of the five existing motion reads. Its effect
survives interpolation. Check stationary text separately before enabling it.
A wrong phase can be extremely steady. Treat the phase lab’s order check
(`identity/README.md`) as advisory evidence only. Avoid the screen-edge
override in this directory.

This is an offline renderer experiment. A desktop Vulkan compositor reconstructs
the real images first. The scalar 1080p Neuron+ renderer receives only two
successive reconstructed RGBA8 images per pair and renders the half-time
picture. It uses the production `Work::run` path and explicit 1/2 schedule.
Only real images enter SR history. No output here establishes live injection,
format conversion, NPU parity, Turnip cost, presentation timing or frame pacing.

## Stationary detail

Four pairs after admission, one full RGSS4 cycle. Each number is in 8-bit
RGB levels, lower is better. The wire region includes its background. MAE
uses the independently rendered reference at the midpoint. Jump measures
how much the **signed error** changes between displayed neighbors A, M and B.
This avoids counting correct motion as flicker.

| 720p → 1080p, Grid Lite, mode 70 | Real MAE | Midpoint MAE | Display jump | Midpoint residual |
| --- | ---: | ---: | ---: | ---: |
| Unshifted spatial | 2.158 | 2.158 | 0 | 0 |
| Jittered pixels, admission disabled | 2.647 | 2.174 | 11.658 | 7.139 |
| Hybrid, correct | 1.665 | 1.623 | 4.116 | 2.524 |
| Cross, correct | 1.280 | 1.275 | 0.185 | 0.066 |
| Hybrid, labels advanced by one | 2.522 | 2.485 | 4.155 | 2.587 |
| Cross, labels advanced by one | 2.497 | 2.492 | 0.186 | 0.067 |

For signed errors a, m, b, the mean squared jump across the two displayed
steps is `((b-a)/2)² + (m-(a+b)/2)²` per channel. The residual column is
the RMS of the second term's unsquared difference. It measures the part
that cannot be explained by a straight line between the endpoint errors.
A stable bias scores zero here. Always read it alongside absolute error.

* At 540p the wire midpoint MAE went from 2.900 spatial to 1.750 hybrid
  and 1.542 cross. With the wrong labels cross gave 3.068. With the
  spatial CNN disabled at 720p the hybrid and cross values were 1.441 and 1.259.
* The Gloomwood control loops **one** recorded quartet (1519–1522).
  Whole-image RMS step fell from 0.690 to 0.211, peak 93 to 13. With
  labels advanced by one, cross still gave 0.214 and 13. There is no
  independent truth for this recording. These are variation measurements only.
* The stationary 720p compass proxy got steadier (jump 5.496 → 0.429)
  but less accurate (MAE 12.438 → 13.150). Counter MAE went from 10.650
  to 10.837. Opaque and translucent synthetic digits improved from 14.882
  to 14.446 and 10.898 to 10.184. At 540p the compass also lost accuracy
  (20.120 → 20.764). These masks include two pixels of surrounding detail.

## Motion and HUD

Analytic forward pan. Four pairs per speed, in output pixels per real
interval. The first slow pair bridges still and moving frames. Each number
is the mean midpoint MAE. The clean control bypasses reconstruction and
uses only the even times of the same 1080p render, checking the full
reference sequence hash first. The odd times are always withheld.

| Region | px | Spatial | Hybrid | Cross | Clean 1080p endpoints |
| --- | ---: | ---: | ---: | ---: | ---: |
| Cable | 0 | 2.973 | 2.214 | 1.883 | 0 |
| Cable | 0.75 | 2.754 | 2.697 | 2.664 | 0.696 |
| Cable | 4.25 | 3.287 | 3.182 | 3.182 | 0.813 |
| Fence | 0 | 12.676 | 9.298 | 8.074 | 0 |
| Fence | 0.75 | 11.699 | 11.827 | 11.777 | 6.366 |
| Fence | 4.25 | 17.923 | 17.202 | 17.202 | 11.254 |
| Compass | 0 | 14.331 | 12.438 | 13.150 | 0 |
| Compass | 0.75 | 13.776 | 16.068 | 16.226 | 5.808 |
| Compass | 4.25 | 29.667 | 30.937 | 30.937 | 21.527 |

* The camera byte changed from 0 to 255 at the first 0.75 px movement
  in both directions. Only the first slow midpoint still touches a
  stationary endpoint. There is no evidence for cross helping sustained
  motion here. The reversed compass also favored spatial over hybrid
  (13.714 vs 16.104 slow, 29.414 vs 31.744 faster). At 540p, even the
  faster fence regressed from 17.193 spatial to 21.030 hybrid.
* Mode 69 → 70 improved the faster hybrid compass from 32.255 to 30.937,
  cable from 3.358 to 3.182, fence from 18.564 to 17.202. Simply averaging
  endpoints gave 27.109 on the compass and 27.747 on the fence. This is a
  local tradeoff. The clean control still has substantial errors and
  cannot be subtracted from the hybrid result to assign causal percentages.

### Why separately score lettering and its surroundings

On the compass proxy, score the 668 pixels with reference opacity ≥0.8
and the 2,366 pixels at ≤0.08 in the halo separately. The soft fringe
remains in the combined score. These are scoring masks only.

| 4.25 px forward | Mode 70 | Endpoint average |
| --- | ---: | ---: |
| Hybrid, strong ink | 57.015 | 19.006 |
| Hybrid, halo | 23.565 | 30.141 |
| Clean endpoints, strong ink | 18.360 | 1.301 |
| Clean endpoints, halo | 20.816 | 30.003 |

The reversed hybrid pass also damaged ink (59.578 vs 18.903) while
helping its surroundings (23.768 vs 30.105). At 0.75 px forward the
ink gap was smaller (19.578 vs 17.389). On stationary ink, cross increased
MAE from 14.822 to 19.686 despite cutting jump from 4.059 to 0.587.
These are proxies from one fixed glyph layout on a deliberately hard
background. Confirm on independent native HUDs and changing labels.
The next test should ask whether a screen-fixed stroke can be identified
without selecting the moving gaps around it. A rectangular average
or broad contrast test would sacrifice useful motion compensation.

## Phase order

`cycles.py` keeps the pixels fixed and advances just the labels by 0, 1, 2
or 3. It also replays two disjoint five-frame groups on the source luma,
using the ZeroSR detector at `34d42d02`. This asks what the probe would
say given two complete groups, independently of when a live probe arms
or stops. It has no effect on admission or rendered output.

At 720p with a 2×2 pattern and labels displaced by two, the scalar gains
were **0.624 and 0.762**, inside the 0.55–1.45 band. Both groups found
order `2301` instead of `0123`. Wire MAE rose from 1.795 to 2.434 for
the baseline and 1.412 to 2.326 for cross. Cross jump barely changed.
The scalar test measures response and cannot certify order.

For the 720p RGSS4 and grid renders and the Gloomwood loop, all three
original orderings were consistent and all nine rotations conflicted.
At 540p all eight cases abstained (ambiguity or aliasing). The Gloomwood
labels are checked against capture metadata, with no independent camera
truth. Rotations reuse images. The two resolves give the same diagnostic
and do not double the sample size. Never infer which component was at
fault from a conflict alone.

## Rejected screen-edge experiment

`70-edge` runs only in this host tool. If a pixel and at least one
contrasting neighbor agree between endpoints, yet both endpoints disagree
with the midpoint, try their average. With 720p hybrid input this reduced
the faster compass MAE by 0.276 forward and 0.304 reverse. It hurt the
fence and translucent digits in both directions.

For an independent control, use [the F1 reference preparation](../../../../../ideas/jitter_trial/suite/PAIR.md)
at 140 s and keep the first 63 distinct adjacent images. Even images
go to FG directly, odd images stay hidden. Every one of the 31 midpoints
regressed, 5.53378 → 5.54398 mean RGB MAE. The override fixed 3,668 severe
pixel errors and introduced 9,696 (any channel off by at least 64).
This isolates FG on resized footage. It is separate from the jitter test.
Do not port this override to the worker.

## Reproduce

This replay needs Python 3.11+ with NumPy, C++17 and the original Thor
workbench phase lab in `tools/thor-npu/ideas/neural_upscale/comparison/phase/`.
Its build instructions and order check are outside this export.
Build the baseline and cross binaries from separate include directories
with `variants.py` at `cf50e359` or its equivalent. The measured binaries
were frozen from the earlier phase lab at `e2ff9c8a`. Verified all four
shader blob IDs there against `bd253318822a008a4ad485d4a03886a43bfaafd9`,
and the staged cross source against the transformation of that fragment.
This comparison predates the gather change and the runtime `grid_cfg.z`
switch. Keep subsequent shader measurements separate.

Run from the workspace root. Use a new, empty scratch directory. The
analytic world with digits works without `--renders` and `--glyphs`. Supply
the lab's local inputs for the other regions. Below, `$bin` contains
`phase.exe`, `cross/phase.exe` and `triangle.spv`. Substitute the binary
names from your local build.

```powershell
$src = "tools/thor-npu/zerofg/bench/resident/adaptive/joined"
$renders = "staging/jitter_trial/zerosr_bench"
$glyphs = "staging/zerosr-resolve/monoD"
$loop = "staging/jitter_trial/gloomwood_live/spirv_jsr"
clang++ -std=c++17 -O3 -Wall -Wextra -Werror -DRESIDENT_HEIGHT=1080 "$src/render.cpp" -o "$z/render.exe"
& $python -B "$src/check.py" "$z/render.exe"
& $python -B "$src/replay.py" "$bin/phase.exe" "$bin/triangle.spv" "$z/render.exe" "$z/combined.json" --scratch $z --cross "$bin/cross/phase.exe" --renders $renders --glyphs $glyphs --reverse --modes 69 70 70-edge
& $python -B "$src/control.py" "$z/render.exe" "$z/combined.json" "$z/native.json" --glyphs $glyphs
& $python -B "$src/summarize.py" "$z/combined.json" forward --group pan
& $python -B "$src/summarize.py" "$z/native.json" reverse --group slow
& $python -B "$src/cycles.py" "$bin/phase.exe" "$bin/triangle.spv" "$z/render.exe" "$z/order.json" --scratch $z --renders $renders --gloom $loop
& $python -B "$src/cycles.py" "$bin/cross/phase.exe" "$bin/triangle.spv" "$z/render.exe" "$z/order-cross.json" --scratch $z --renders $renders --gloom $loop
& $python -B "$src/motion.py" "$z/render.exe" "$reference" "$z/motion.json"
```

Repeat the main replay with a new output path for `--height 540` and
separately for `--core off`. Inputs are real RGBA8 and a synthetic phase
ledger. The rendered wire fixture uses independent 4K truth. Analytic
frames sample actual subpixel offsets, then add fixed overlays. The
compass and counter use opacity proxies from native OpenMW pairs. The
reference is area reduced from a separate 4K rendering at each time with
the 1080p overlays applied afterward. Directions share stationary frames.
After seven warmup frames, score pairs 7→8 through 18→19, including the
phase wrap. Real MAE is scored at B. The report keeps per-pair values,
the ledger, trace and hashes. `summarize.py` pools RMS by energy and counts
severe pixels once. Its new and fixed counts compare to rounded endpoint
averaging. Only `motion.py` compares directly to mode 70. Its patch measure
uses complete 32×32 blocks, while its frame metrics include all rows.

### Run identifiers

Host RTX 5080, Vulkan driver integer 2605432832, native Windows scalar
build with Clang 23.1.7. Local SHA-256 hashes follow. Recompilation on a
different toolchain need not reproduce executable hashes. Across repeated
runs, all 54 main output streams and all 40 phase-rotation streams
reproduced their respective midpoint hashes. Temporary input/output files
are scoped to one resolve. No capture, binary or generated frame is included.

```text
baseline  307f189318a6d3e28f440f84ae259112f112341d9e5fce2c3b9f645ad7ce6ea9
cross     23ca360d0aaca188fa067beb785eba2daba2866f78468691caf6c3e38db19d13
vertex    0d5cdaee7f796b7e9cebc412d4e476dce048a8d9a41fcf534425adb224d07e5e
renderer  c9b6a7c111c4f308abab75465f930c866030c34d72e090bf4583e88da88c033c
pre-edge  8a4170a55e59bfacc543f2f6c5f9aff692ee525e10afe01e7133b513e2d8e0f9
F1 63     de96bfd4bd93db0848f670111b3795d602faaf117bb1ded65b46fae083f77be5
```

The original 69/70 comparison and the Grid-off check used the pre-edge
binary. Adding the host-only branch left all 36 original 69/70 streams
unchanged. Neither the worker nor any release flag depends on this lab.
