# Post-only motion correction

The fitter uses only the colour frames, their labelled offsets and the estimates
available inside the resolve. The rendered target, coverage, instance identity
and reference flow enter the **offline loss**. The runtime reads none of them.
The model adjusts the displayed luma. It never writes its own correction back
to the accumulation history.

The separate [velocity experiment](VELOCITY.md) estimates a bounded
update to the motion used to read that history. Its sampling, training,
and validation protocol are independent of the display correction.

## Reproduce the training set

Use Python 3.11 or newer with NumPy, OpenCV and PyTorch. The recording
build needs the [desktop replay dependencies](../README.md), a Vulkan device
supporting fragment storage writes, the validation layer and the NDK shader
tools. Use a private directory on a local disk. From the workspace root, set
`CPP` to the absolute path of a matching, patched DroidDeck `app/src/main/cpp`
tree, and `TOOLS` to the NDK 28.2 shader-tools directory. Set `THOR_JOBS` to the CPU worker count.

Reproducing the original data requires the pre-fit resolve. Extract its inputs in a temporary
directory so subsequent changes to the inference shader cannot alter the
sampler. Keep the same toolchain, GPU and driver for a repeated measurement.
The program hashes and per-file checksums make mixed runs detectable.

The capture and control workers also accept the newer raw-phase predictor.
They preserve its phase sampler and replace its residual with zero. The capture
records only the 44 shared columns below. The extra raw-phase features are
outside this training format. Keep each source revision in its own data directory.

```sh
z=integration/droiddeck-dev/zerosr
m="$z/temporal_bench/motion"
run=$(mktemp -d)
mkdir "$run/source"
git archive 2edfbe9ddce0fbe1220f391ebae032050172c659:"$z" compositor \
    npu_sr/zsr_npu_proto.h temporal_bench/{chain_replay.c,build_chain.sh,render.cpp} |
    tar -xf - -C "$run/source"
g++ -std=c++17 -O2 "$run/source/temporal_bench/render.cpp" -o "$run/render" -lEGL -lGL
python3 -B "$m/build_capture.py" "$CPP" "$run/train" --tools "$TOOLS" --source "$run/source"
python3 -B "$m/build_capture.py" "$CPP" "$run/control" --tools "$TOOLS" --source "$run/source" --control
python3 -B "$m/examples.py" "$run/data" "$run/render" "$run/train" --control "$run/control" --end 7
python3 -B "$m/examples.py" "$run/data" "$run/render" "$run/train" --start 7
```

The control returns a zero correction, just like the instrumented shader,
and omits the storage descriptor and all recording writes. The first seven
clips span direct, spatial coverage, low-pass, grain and temporal inputs.
Check the two RGB outputs against a one-code maximum and a mean below
0.002 codes and reject Vulkan errors. A resumed run checks the clip
specification, render and capture hashes and example file digest first.

## Fitting the four-phase predictor

The extended fit takes the current picture and three original prior
pictures. A tile refinement compares the current projection with the
same one four frames earlier. Two small least-squares steps estimate
the residual displacement over that interval. A weak fit, a change of
phase or a broken source cycle can rule it out. This estimate affects
the input motion. The final brightness correction is display only.

Use a new `run` directory and the same definitions of `z`, `m`, `CPP`
and `TOOLS` as above. Reconstruct the filtered, pre-fit shader and
overlay only the grid refinement. The capture needs its original
filter placement. Substituting a trained shader would change the
training distribution.

```sh
run=$(mktemp -d)
mkdir "$run/source"
git archive 9e50e42422b9740a577dde5187ae6179f97eae1d:"$z" compositor \
    npu_sr/zsr_npu_proto.h temporal_bench/{chain_replay.c,build_chain.sh,render.cpp} |
    tar -xf - -C "$run/source"
cp "$z/compositor/"{jsr_acc.h,jsr_decide.frag,jsr_decide_frag.h,jsr_acc_half.frag,jsr_post_half_frag.h} \
    "$run/source/compositor/"
g++ -std=c++17 -O2 "$run/source/temporal_bench/render.cpp" -o "$run/render" -lEGL -lGL
python3 -B "$m/build_capture.py" "$CPP" "$run/train" --tools "$TOOLS" --source "$run/source" --phase
python3 -B "$m/build_capture.py" "$CPP" "$run/control" --tools "$TOOLS" --source "$run/source" --phase --control
python3 -B "$m/examples.py" --phase "$run/data" "$run/render" "$run/train" --control "$run/control" --end 7
python3 -B "$m/examples.py" --phase "$run/data" "$run/render" "$run/train" --start 7
CUBLAS_WORKSPACE_CONFIG=:4096:8 python3 -B "$m/fit_motion.py" "$run/data" "$run/phase.npz" \
    --device cuda --variant sample --outputs 32 --hidden 16 12 --skip blur \
    --batch 4096 --steps 13600 --temporal .65 --edge .11
python3 -B "$m/motion_export.py" "$run/phase.npz" "$run/phase.glsl"
```

Each site has 88 half-precision values. Columns 44–67 describe sampling
distance, local spread, variation, change, gradient agreement and fit
consistency. Columns 68–87 hold signed estimates at each phase and a
combined estimate. The network sees 52 features and produces bounded
weights for 32 signed terms. A row is three sites plus eight offline
reference values. Replays use their own evidence. No engine motion,
surface IDs or depth are added to the runtime.

The blur exclusion applies only to fitting. The 27 December repeat
used PyTorch 2.16.0+cu132 and 4,964,496 training rows. The 224 files
including held-out and excluded rows had the ordered SHA-256 digest
`56a8910778955a27b3362acb0ca5bbd9dacf1393df2a8db3534f9a0c30d37598`.
The renderer, instrumented worker, control and seven regenerated sample
files matched the originals. A refit of the retained complete set matched
all parameters, the fit report and the GLSL weights byte for byte.

| 903,999 validation rows | No residual | Four-phase residual |
| --- | ---: | ---: |
| Mean absolute luma error | 6.4832 | 6.2508 |
| Mean squared luma error | 133.1062 | 125.8760 |
| Absolute error ≥20 | 8.583% | 8.165% |
| Tracked error | 4.8801 | 4.3333 |
| Gradient error | 6.5338 | 6.2892 |

These are sampled, unquantized estimates under the training protocol.
Report final image and frame-generation checks separately.

## Phase arithmetic in the optional motion pass

The deployed arithmetic in this source tree uses the RW1 layout of the
four-phase predictor. The coefficients are unchanged from MP1. Capture
expands `ZSR_PHASE` at full precision and the runtime exporter uses
`mediump` for selected values and accumulates them in sequence. Sample
locations, texture coordinates and the recurrent history retain their
original precision. A refit and 8,192 scalar comparisons check the
coefficient export independently of GPU precision.

The comparison used a 1280×720 jittered source and a 1920×1080 output.
On Adreno 740 with Turnip 3782594234, the 60 Hz replay measured 120
steady draws after warmup per route and build. The time in the GPU
column excludes the HTP call. Observations on the two processors can
overlap. The application and display compositor are outside this replay.

| Route | GPU median, MP1 → RW1 | Paired GPU saving, median and 5th–95th percentiles | HTP median, MP1 → RW1 |
| --- | ---: | ---: | ---: |
| GPU grid | 10.367 → 9.622 ms | 743 µs (666–792) | — |
| NPU grid | 9.492 → 8.732 ms | 745 µs (668–801) | 2.161 → 2.160 ms |

All 120 paired comparisons improved on each route. An unchanged repeat
moved by a median of 2 and 5.5 µs respectively. The ten scored frames
show why timing alone is insufficient. Severe errors moved from 315,071
to 315,073 on GPU and 296,638 to 296,616 on NPU. Across 11 frames per
route, 296,937 and 294,789 of 22,809,600 pixels changed by at most one
code. The seven software Vulkan replays had 126 changed pixels out of
348,364,800, at most one code, with 119 direct histories and 98
registration observations identical.

The [host and device measurements](../../measurements/evidence/rw-measurements.json)
include the reference, reduced precision, an extra contrast variant and
an unchanged repeat. The contrast variant stays out of this change.
Two subsequent attempts to remove clamps and repeated phase checks
matched the handset pictures but cost another 74–102 µs of GPU time.
See the [follow-up measurements](../../measurements/evidence/ru-measurements.json).
These are controlled replay results. Keep the motion pass opt-in until
the application delivery and independent image checks also pass.

## Sampling and loss

The 224 clips use 19 frames each. The procedural mix and scrub scenes
contribute 192 training clips and 32 validation clips. Each seed belongs
to a single split. This checks generalization to unseen runs of the training
families. It says little about unrelated games or new rendering techniques.
The station, turbine, wire, clock and game captures are out of this training
set. Keep any final blind comparison separate from tuning.

A row contains three 44-column observations and eight target fields. Each
current site has a previous-frame sample selected by nearest reference
motion and a horizontal or vertical neighbour. A missing or inactive
neighbour contributes no corresponding loss. Reject temporal links that
cross instance identity, leave the frame or touch even partial UI coverage
at either endpoint.

| Columns within an observation | Meaning |
| --- | --- |
| 0–19 | Unsigned predictor inputs before saturation |
| 20–27 | Signed correction terms |
| 28–31 | Output scale, luma before correction, luma before deflicker, active flag |
| 32–35 | Prior blend, deflicker strength, local ridge and bend |
| 36–39 | Optional signed terms for the twelve-output variant |
| 40–43 | Green cross difference and range, history weight and overlay confidence |

The last eight columns are three target lumas, temporal and neighbour masks,
class, screen coverage and neighbour direction. Sample up to 3,500 active
pixels per locked frame. Both scene detail and prediction error affect the
sampling probability. The reported validation means measure this biased
sample. Compare actual output with the full-frame replay separately.

## Fit and export

```sh
export CUBLAS_WORKSPACE_CONFIG=:4096:8
export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 MKL_NUM_THREADS=1
python3 -B "$m/fit_motion.py" "$run/data" "$run/fit.npz" --device cuda \
    --variant texture --outputs 12 --temporal .39 --edge .08 --steps 13800
python3 -B "$m/motion_export.py" "$run/fit.npz" "$run/post_weights.glsl"
(cd "$m" && python3 -B -m unittest test_motion)
```

The fit above has 28 inputs, 12 and 8 hidden units, and 12 coefficients.
The recorded development set had 5,655,030 fitting rows and 903,425
validation rows. Its SHA-256 over ordered binary row-file hashes was
`3b436f72eda8cddd435d445b3c86013f508119e171f40701bd761963512b5d1b`.
This is a reproduction aid for that build. A different driver may change
the captured rows. Use the embedded report to compare input pins, loss
settings and uncorrected scores.

The exporter checks its GLSL column order against the original dense
layers at 8,192 input locations before writing the include. It sets feature
flags for extra observations and signed terms. Only install the exported
include with a matching caller. Verify the compiled SPIR-V and both actual
device routes separately. Training loss and a floating-point export check
cannot predict half-precision behaviour or delivery cost.
