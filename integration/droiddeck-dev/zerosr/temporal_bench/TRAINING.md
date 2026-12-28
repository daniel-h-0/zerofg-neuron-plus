# Training the continuous ZeroSR history filter

The spatial models estimate detail from one frame. When four-phase
jitter is active, a second, much smaller network decides how to combine
that estimate with a sample from the previous output. Both routes run
this last step in the compositor. NPU inference still produces the
spatial correction for its own source frame.

## What the shader sees

The [half-resolution pass](../compositor/jsr_acc_half.frag) finds motion
and the range of plausible colours. For the continuous models it keeps
some history through more motion. A strong edge that repeats within
about one code value after four phases can stand still despite motion
reported by its tile. A fainter patch needs a much closer repeat,
within 0.051 of one 8-bit code value on the comparison above. This
suppresses four-frame shimmer on fine outlines. The tighter threshold
limits the risk of pinning slow movement to the screen.

Real lights can also almost repeat. The [reversal test](../measurements/PLACEMENT.md#keeping-real-light-changes)
discards repeat support when coherent changes in the same phase
rapidly reverse. For a reflection, compare the observed change to
the change predicted by the gradient and the two camera positions.
Require a stable phase and a large enough residual relative to local
contrast. For an isolated point that goes dark, reduce the sample
count when the footprint becomes flat and differs from the previous
visit to this phase. Limit this to low movement. These checks run
before the learned filter. The [R6 tests](../measurements/EXTINCTION.md)
include returning points, moving edges and small HUD strokes.

A screen overlay can have a static edge against a moving background.
Usually the stable pixels in a cell must themselves span the edge.
A single stable pixel at the end of a stroke can also qualify if an
adjacent cell was stationary and had a strong edge. That exception
requires a known previous frame, fewer than 30% stationary tiles and
no strong evidence for a repeating four-phase pattern. The last two
checks keep the rule from freezing jittered wires in the scene.

The [output pass](../compositor/jsr_acc.frag) uses a single bilinear
history read. The fourth channel stores the curvature of the previous
brightness. Along with the fractional motion it estimates how much
detail interpolation would lose. The network takes 24 numbers, uses
twelve rectified hidden units and returns eight gains. Its 404 coefficients
are embedded in [the shader](../compositor/zsr_temporal_weights.glsl).

| Four inputs at a time | Information |
|---|---|
| a | Confidence, motion at two scales, resampling loss |
| b | Relative pixel area, position within the source cell at two scales, local contrast |
| c | Disagreement with the bilinear, corrected and cubic predictions, size of the spatial correction |
| d | Current curvature, cubic adjustment, previous curvature and colour disagreement |
| e | Gradient magnitude, edge position within the source pixel, directional curvature and motion across the edge |
| f | Curvature disagreement, error relative to the size of the correction, and disagreement before and after compensating for interpolation |

The first four outputs control history weight, cubic adjustment, spatial
correction and compensation for resampling. The second group keeps
movement from hiding too much fine detail. Three gains can bring some
of the current spatial result, prior curvature and local curvature
directly to the display. The fourth adjusts the curvature stored for
the next frame. All four fade out on a settled patch or when the match
fails. The shader bounds every gain. A failed
match zeros the history weight and the nine inputs that depend on the
old sample. The two spatial gains can still use the current frame. The
indirect draw for a late NPU reply explicitly zeros the missing correction.
The sharpening slider affects only the displayed result. Applying that
sharpening to the history would add it again on every frame.

The learned corrections predict brightness. For display, the shader
estimates the local change in Co and Cg per unit of luma from the five
current RGB samples. It subtracts the colour already present in history
and reduces the adjustment near grey. On edges with weak colour
correlation it uses part of the current cubic interpolation instead.
This step runs outside the training loop and leaves saved colour intact.

For a complete, trusted cycle on a stationary surface the display pass
can mix in the four original samples at their measured subpixel positions.
It combines the horizontal and vertical weights of the two nearest grid
points into one bilinear read per phase. As the scale grows those weights
move from the second power towards the fourth power, tightening the
footprint. With high confidence in position weighting the display
contribution is capped at 50% when the source has at most 32% of
the output pixel count. The cap rises smoothly to 90% at 62%.

Some surfaces show a different brightness at each projection, even
where the underlying shape hardly varies. Changing the weights across
pixels can then paint a grid. Compare each placed sample to an ordinary
bilinear read at the same point. This costs three more reads only in
the settled branch, since the current one is available. The
[placement model](#training-the-stationary-placement-model) below
chooses the strength of each contribution. Allow a balanced cycle up to
the full supported weight, preserving motion and occlusion checks.
The four samples affect the display only. The moving reconstruction
continues in parallel.

The half-resolution pass checks the same phase four frames earlier.
A coherent change in brightness can qualify as a repeat if it exceeds
the local spread and the same-phase error. Two existing samples also
check red and blue. A weak cue needs low local motion and camera
agreement. The stronger cue can identify a nearly uniform change
locally. Both need repeated evidence and a valid same-phase comparison
to increase support. A skip or correction invalidates the set.
Real lights repeating with precisely the same four-frame cadence
can be indistinguishable from a projection-dependent lighting error.
In that case the filter may damp a real pulse.

The compositor also attenuates the spatial correction, learned gates
and sharpening of the base on quiet surfaces. The local luma range,
current RGB guide and the predicted correction protect visible edges.
Fast motion and near-native sizes restore more of the original detail.
These display adjustments postdate the moving filter fit described
below. Check the actual Vulkan display with
the [surface tests](README.md#checking-quiet-regions-and-grid-patterns).

## Training the stationary placement model

For each phase, let `L` be the ordinary bilinear read, `P` the sharper
read, `D = P - L`, and `w` the normalized position weights. Bars denote
an unweighted mean over phases. The displayed estimate before motion
blending is

```text
mean(L) + a * mean(D) + b * (dot(w,L) - mean(L)) + c * (dot(w,D) - mean(D))
```

Zero gains return the mean of the four ordinary reads. Three unit gains
recover the original sharp reconstruction. The same gains apply to all
three colour channels. The [fit](placement_fit.py) uses luma, with eight
inputs invariant to a joint permutation of the phases and their weights.
The inputs describe area, phase disagreement, changes within phases and
the three terms above. Four ReLU units predict three gains bounded to
−0.5 through 2.25. A guard zeroes them for flat projections even when the
four colours differ. With strong spatial evidence, move partway back
towards unit gains near native size. The clamped second gain controls
how much to blend with the moving estimate.

The [generator](placement_data.py) renders 120 stationary scenes with
36-sample targets. A scene contributes 240 patches of 12 by 12 pixels
for each of seven modes. They cover direct and antialiased input, low
contrast, noisy textures, noisy planes, brightness changes between
phases and faint waves. The optimizer sees the first 96 scenes.
The other 24 are development checks. The [objective](placement_fit.py)
penalizes pixel and high-frequency error, excess texture unrelated to
the target and loss of correlated detail relative to unit gains. The
guards are evaluated separately after fitting. No game pixels enter this
fit. The captured examples guided the choice of tests and candidate.

Run from the ZeroSR directory with a CUDA build of PyTorch and the
renderer dependencies below. The generated patches take about 831 MiB.
Use a fresh directory for different inputs. The last command compares
the exported weights with the checked-in shader. Other GPUs or library
versions can give a different fit.

```sh
work=$(mktemp -d "$HOME/zerosr-placement.XXXXXXXX")
export PYTHONPATH="$PWD/spatial:$PWD/temporal_bench"
g++ -O2 -std=c++17 temporal_bench/render.cpp -o "$work/render" -lEGL -lGL
python3 temporal_bench/placement_data.py "$work/render" "$work/samples"
python3 temporal_bench/placement_fit.py "$work/samples" "$work/net.npz"
python3 temporal_bench/placement_export.py "$work/net.npz" "$work/placement.glsl"
cmp "$work/placement.glsl" compositor/zsr_placement.glsl
```

## Where the targets come from

The resampled clips now use `layers=1`. The renderer exports a supersampled
world without the HUD in `world.rgba` and a premultiplied HUD drawn at
input resolution in `screen.rgba`. Jitter, resampling and optional blur act
on the world first. Compose the HUD once, then apply the contrast setting.
Previously all 80 cubic and Lanczos clips shifted their screen graphics
along with the camera. Existing sample files retain that behavior.

Use a fresh output directory. The default `--hud fixed` keeps the screen
stationary even as text changes. `--hud mixed` assigns fixed, blink,
fixed, shifted and hidden, rotating the order by one each five clips
to cover all five low-contrast frame rates with each HUD. Shifted UI follows
the projection at rasterization and is never translated a second time.
Keep all four controls separate in evaluation. Run `verify_render.py`
to compare the world to an independent HUD-free render, check the
premultiplied overlay and confirm that the standard frames and truth
are unchanged by saving the extra layers.

The [generator](trajectories.py) renders 240 procedural clips with seeds
`70000 + 53 × index`. There are 121 direct samples, 39 with 2 × 2 coverage,
46 resampled with Lanczos and 34 with cubic filtering. For coverage,
double both the dimensions and the jitter before averaging. Each clip
has 28 frames. The last 60 include lower contrast and, for resampled
inputs, softer targets. These exercise camera motion on surfaces that a
single frame can already reconstruct well.

For mixed HUD retraining, add `--hud mixed --extend-unlocked 24` to
the generator. If no uninterrupted 12-frame window agrees with the
ledger, replay the same clip with 24 more frames. Keep cuts and stops
at their original ticks. Require the old prefix to match including the
original bad votes, preserve the same crop count, and refuse an extension
without a clean window. The scorer still measures every frame of the
original sequence. For instance, clip 68 at 640×360 has a wrong rotation
in its first 28 frames with the December 26 phase vote and a blinking HUD.

Record the motion buffers with `grid=any`. That switch selects the
motion rules used by both continuous routes. The learned resolve runs
after those buffers are produced. Its output pixels are never targets.

[Feature extraction](trajectory_features.py) chooses 256 trajectories per
clip, balanced between the GPU and simulated quantized NPU models. Each
contains twelve successive 16 × 16 output patches. The crop follows a
surface using reference displacement. Reprojection inside the crop uses
the compositor's own estimate. Patches cannot borrow history from outside
the previous crop. A missing lock or wrong phase invalidates the window.
No game captures, render-size comparison scenes or motion test seeds are
training inputs.

[Training](trajectory_fit.py) unrolls the feedback loop with bilinear
reprojection, dither and 8-bit storage. The first three steps warm the
history. The loss penalizes luma error, changes in that error along the
true motion, changes in unfiltered error inside the moving crops and
missing reference detail. The baseline is the current frame with its
cubic and learned corrections. Weight each crop partly by how much
error that baseline makes. Penalize excess error on individual frames
so that difficult textures cannot dominate gains on quieter surfaces. It rewards high frequencies
only in proportion to their correlation with the target. The blur uses
the scorer's separable 1, 2, 1 kernel. The patch loss uses crop bounds
and a visibility mask for the motion term. Require the nearest prior
sample to match the surface ID and class. Drop taps from other objects
and taps whose overlay coverage changed by more than one code value.
Normalize the remaining bilinear weights. Keep supervising the current
picture even where there is no valid donor.

### Matching the running controller

Current sample files have 30 channels. The original 24 are followed
by the colour guide's energy and two chroma slopes, two cubic chroma
terms and a four-bit visibility mask. Only the loss reads the mask.
The network still sees the same 24 features and has 404 parameters
at 12 hidden units and eight outputs. Older 24-channel arrays select
the old training calculation. A single training run requires one schema.

Run `python3 temporal_bench/verify_controller.py` with the training
environment and EGL. It builds a temporary compute probe using the
deployed GLSL from `jsr_acc.frag` and the embedded weights. It checks
the four stored channels and displayed luma of 8,192 synthetic cases.
On the RTX 3080 Laptop GPU, maximum luma disagreement fell from 0.06730
to 0.00000018 on a 0–1 scale after matching the detail, saturation,
history and colour adjustments. The comparison starts after texture
sampling and ends before display-only phase blending, dither and
quantization. It does not measure Adreno precision or video quality.
Use the actual shader for those comparisons.

## Reproduce or refit

Run from the ZeroSR directory on a Vulkan and EGL host with NumPy,
PyTorch and OpenCV. `cpp` points to DroidDeck's patched `app/src/main/cpp`
and `tools` to the Android NDK's `shader-tools/linux-x86_64`. Use a
fresh working directory on disk. The 61,440 examples occupy about
10.55 GiB. The fitter holds the dataset on the CPU and transfers one
batch at a time into a fixed buffer for the CUDA graph. Use the workspace's host slot helper for multi-core work.

```sh
work=$(mktemp -d "$HOME/zerosr-temporal.XXXXXXXX")
sh temporal_bench/build_chain.sh "$cpp" "$work/chain"
g++ -std=c++17 -O2 temporal_bench/render.cpp -o "$work/render" -lEGL -lGL
g++ -std=c++17 -O3 -march=native temporal_bench/score.cpp -o "$work/score"
g++ -std=c++17 -O3 -march=native -ffp-contract=off spatial/knots_ref.cpp -o "$work/ref"

python3 temporal_bench/trajectory_export.py "$work/shipped.npz" --extract
python3 temporal_bench/trajectory_export.py "$work/shipped.npz" "$work/check.glsl"
cmp "$work/check.glsl" compositor/zsr_temporal_weights.glsl

python3 temporal_bench/trajectories.py "$work/samples" "$work/chain" "$work/render" \
    compositor/zsr_weights.h npu_sr/knot_weights.h --device cpu
python3 temporal_bench/trajectory_fit.py "$work/samples" "$work/first.npz" --device cuda \
    --features 24 --hidden 12 --steps 25500 --seed 2190 --motion 2.49 \
    --detail 1.15 --relative .76 --excess .45 --change .13
python3 temporal_bench/trajectory_fit.py "$work/samples" "$work/candidate.npz" --device cuda \
    --start "$work/first.npz" --features 24 --hidden 12 --outputs 8 \
    --steps 13600 --seed 888 --lr .0026 --motion 2.36 --relative .81 \
    --detail 1.12 --change .155 --excess .51
python3 temporal_bench/trajectory_export.py "$work/candidate.npz" "$work/candidate.glsl"
```

The commands above generate fresh observations with the current spatial
weights and motion pass. The checked-in fit used both stages on the same
240 clips with the spatial headers and motion shader at `4aff9937`.
For that input set, build the chain there and pass those two headers to
the generator. The first checkpoint is also recoverable with
`trajectory_export.py --extract` on the temporal GLSL from that revision.
The refit copies those four outputs and initializes the extra weights
and biases to zero. This starts the direct spatial blend at 22% before
the motion and confidence gates.

For a smoke test add `--stop 1` to the generator and use
`--count 1 --steps 3 --device cpu` in place of the full fit settings. The fitter accepts
`--features 16`, `20` or `24` and `--hidden 4`, `8` or `12` to compare
network sizes. Use `--outputs 4` to train the original single group. The call to `zsr_gates` in the resolve must pass one
four-component vector for each group of four inputs and, for eight outputs,
an additional output vector. Use the same
feature order as `Temporal.step` when changing this interface.

Floating-point and device differences can change a refit. Extracting
the checked-in parameters reproduces the shipped float32 coefficients
exactly.

In a candidate checkout, replace the weights, rebuild the embedded
shaders and relink the replay before judging the result.

```sh
cp "$work/candidate.glsl" compositor/zsr_temporal_weights.glsl
python3 tests/resolve/check.py "$work/modules" --tools "$tools" --update jsr_acc.frag
sh temporal_bench/build_chain.sh "$cpp" "$work/candidate"
python3 spatial/qualify.py "$work/candidate" "$work/render" "$work/score" \
    --reference "$work/ref" --motion-set --grid-full --accumulator \
    --jobs "${THOR_JOBS:-1}" > "$work/motion.json"
python3 spatial/comparison.py "$work/motion.json" --against full
```

Repeat with `--validation` instead of `--motion-set` to cross every
camera with every size. Run separately without `--accumulator` to
compare to the unjittered spatial profiles. The CPU reference supplies
complete, aligned NPU responses. Measure late frames, processor times
and actual NPU output [on hardware](README.md#matching-a-physical-readback-to-the-source).
