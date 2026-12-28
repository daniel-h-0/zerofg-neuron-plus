# ZeroSR training inputs

Run these commands from the ZeroSR directory. Use fresh output directories per scene and keep the training
and evaluation seeds separate. The renderer needs an OpenGL/EGL device. The data tools use Python and NumPy.

```sh
work=$(mktemp -d "$HOME/zerosr.XXXXXXXX")
g++ -O2 -std=c++17 temporal_bench/render.cpp -o "$work/render" -lEGL -lGL
python3 spatial/pairs.py "$work/mix" "$work/render" --first 100 --seeds 36 --frames 8 --sizes 5
python3 spatial/pairs.py "$work/scrub" "$work/render" --scene scrub --first 400 --seeds 16 --frames 9 --sizes 5
python3 spatial/patches.py "$work/mix" "$work/render" "$work/data"
python3 spatial/patches.py "$work/scrub" "$work/render" "$work/data" --scene scrub
python3 spatial/strokes.py "$work/data"
python3 spatial/materials.py "$work/data"
python3 spatial/coverage_pairs.py "$work/data" "$work/render"
```

Each view uses fresh camera parameters, a 1920 × 1080 reference with 64 samples per pixel and
five render sizes per seed. The fifth size averages 2 × 2 samples. The second draw moves the
projection by the offset in the renderer's ledger. Wind is disabled for this pair. Both
low-resolution crops map to one target. A stationary HUD uses the same crop and position twice.

| Directory under data | Examples | Source |
|---|---:|---|
| bank | 92,160 | Terrain, objects, cutouts and overlays. 17% chance of area filtering |
| smooth | 40,320 | The same scenes sampled with the exact area of each pixel at each offset |
| scrub | 33,280 | Dense grass, ferns and overlapping alpha-tested leaves |
| strokes | 11,264 | Edges, corners and narrow lines drawn from geometry at both scales |
| materials | 12,288 | Oriented patterns, masks and random textures sampled at two phases |
| coverage | 47,520 | Direct rendering and 2 × 2 coverage of the geometry, including single-axis enlargement |

`coverage_pairs.py` re-renders both views at twice the source dimensions
for four of each five sizes. Averaging these samples preserves the physical
pixel footprint. The `smooth` set instead integrates the pixels of the
output reference, which includes an additional blur. With `--coverage`,
`fit.py` samples the new set after strokes and materials.

A sample contains two 28 × 28 source patches, a 20 × 20 target with a three-pixel border, two
coordinate origins and the horizontal and vertical pixel footprints. Coordinates are in source pixels
with zero at the centre of the first pixel. The synthesis and sampling checks use no game captures.

### Training for resampled input

The later fits add three sets of pairs to the same procedural bank. Run
this after generating `mix` and `scrub` above.

```sh
python3 spatial/resample_pairs.py "$work/data" "$work/mix" "$work/scrub"
```

- **resampled** contributes 29,952 pairs. Starting from supersampled
  truth, draw the source at two subpixel offsets with a windowed sinc.
  The six scales per seed include a case that changes just one axis.
- **refilter** contributes 29,120 pairs. Start from one of the five
  original low-resolution renders. Sample the reference on a shifted
  grid and make both inputs from that same exposure. Texture and
  aliasing already present in the render now travel together.
- **reexpose** contributes 37,440 pairs. Vary the position of that
  reference using both random offsets and the four jitter positions.
  Resample the two inputs with a wider, full-bandwidth filter. The
  second position differs from the first by one jitter offset. Most
  footprints concentrate on the range around 720p to 1080p, with some
  independent changes of horizontal and vertical scale.

The first two sets vary the kernel width and cutoff. They bring the
total to 295,904 pairs. Including the last set gives 333,344. The earlier
fits below read only the first six sets. No game recordings are used in
these fits.

The shifted-pair loss measures sensitivity to sampling phase in a frozen scene. It does not measure
flicker across gameplay frames. Evaluate that separately with moving cameras, ground-truth motion
and occlusion masks. Use held-out scenes for the final comparison.

## GPU model

Use a CPU PyTorch environment for `fit.py`. These runs used PyTorch 2.16 with one training
thread, batch size nine and the files above. All stages predict the same target. In addition to
luma error the loss penalizes high-frequency error and the blurred difference of the two
errors. The second run adds textures and thin strokes. The third adds the direct coverage
samples and further increases the weight of the paired error difference.
Each training step enforces an exactly zero correction at a source centre at native scale.
During the last 45% of each run, the forward pass rounds to the packed RGBA8 representation.

```sh
python3 spatial/fit.py "$work/data" "$work/gpu-base.npz"
python3 spatial/fit.py "$work/data" "$work/gpu-mid.npz" --start "$work/gpu-base.npz" \
    --seed 115 --steps 23500 --lr .0018 --motion .74 --abs .066 --jitter .020 \
    --smooth .55 --neutral .31 --scrub .21 --strokes .036 --materials .142 \
    --floor .048 --gain 1.35 --hold .44 --energy .007
python3 spatial/fit.py "$work/data" "$work/gpu.npz" --start "$work/gpu-mid.npz" \
    --seed 386 --steps 39500 --lr .00148 --motion 2.12 --abs .058 --jitter .045 \
    --smooth .53 --neutral .28 --scrub .275 --strokes .053 --materials .128 \
    --floor .055 --gain 1.27 --hold .45 --energy .006 --coverage .52
python3 spatial/export.py "$work/gpu.npz" "$work/zsr_weights.h"
```

This first fit initializes the [wider GPU model](#fitting-wider-models). The final three-layer
table in the repository is the reference. Math libraries, renderer and CPU choices can change
a training run. `parity.py` reads the table directly, so checking the actual shader needs no
training run or private checkpoint.

Run `python3 spatial/parity.py - "$work/chain" --repeat 192` on a host
Vulkan build of the chain for a new shader. This compares the menu and
app routes against each other and against the floating-point model.
It also requires identical bytes on repeated app draws with the same
input and history disabled. Each batch of up to 32 draws uses a new
process. The default of one draw checks parity only.

The renderer attenuates the decoded residual as the source approaches the output size.
For source-to-output fractions `x` and `y` (at least 0.25), use
`t = max(0, max(x,y) + (x+y)/2 - 1)`. Multiply the vertex by `(1-t)^3`, each edge
midpoint by `1-t/2` and the cell centre by `1-t/4`. This steers both paths towards
the original sample values while retaining most of the correction between samples.
It is a display adjustment after quantization, independent of the sharpness setting.

For an independent check of both models without a training run, use
[Full’s original validation bank](../measurements/LUMA.md). It compares
single-frame luma on the four original sampling patterns.

## NPU model

The first HTP fit trains a separate model on the same pairs. Its three 3 × 3 layers
each have 16 channels. A 1 × 1 projection reads the four corrections. The first
stage uses floating point. The next two simulate eight-bit weights, activations
and slopes, with a fresh scale for each output filter. They also reduce contrast
on 39% of batches to cover dark scenes. These spans apply to the initial fit only.
See [the mixed-width fit](#fitting-wider-models) for the final layout.

```sh
python3 spatial/fit.py "$work/data" "$work/htp-base.npz" --shape 3x16,3x16,3x16,b4 \
    --seed 97 --steps 30000 --smooth .60 --neutral .37 --floor .086 --energy .01
python3 spatial/fit.py "$work/data" "$work/htp-mid.npz" --start "$work/htp-base.npz" \
    --shape 3x16,3x16,3x16,b4 --seed 293 --steps 33000 --lr .0022 --motion .82 \
    --abs .065 --jitter .021 --smooth .53 --neutral .28 --scrub .23 --strokes .065 \
    --materials .179 --floor .026 --gain 1.29 --hold .42 --energy .006 \
    --quantized .49 .39 .36 --low-contrast
python3 spatial/fit.py "$work/data" "$work/htp.npz" --start "$work/htp-mid.npz" \
    --shape 3x16,3x16,3x16,b4 --seed 423 --steps 39000 --lr .00138 --motion 2.13 \
    --abs .058 --jitter .044 --smooth .53 --neutral .28 --scrub .27 --strokes .055 \
    --materials .14 --floor .055 --gain 1.285 --hold .46 --energy .006 --coverage .52 \
    --quantized .49 .39 .36 --low-contrast
g++ -O3 -march=native -ffp-contract=off -std=c++17 spatial/knots_ref.cpp -o "$work/ref"
"$work/ref"
```

The worker combines the six tables for the requested ratio and sharpness on connection.
Its first-layer integer filters each sum to zero. The last command tests neutrality and the
native-scale constraint using that same C++ code. The reference accepts concatenated luma
frames on stdin with width, height, output width, output height and sharpness percent as
arguments. Each response contains four bytes per input pixel. Hardware can round intermediate
values differently. Compare packets and the decoded result before drawing quality conclusions.

For a portable reference, omit `-march=native`. On a machine with AVX-512
VNNI the native build uses byte dot products in the hidden layers. Its
self-test compares the results to the ordinary convolution, including
odd row lengths and all four borders. Keep `-ffp-contract=off` in both
builds so that folding and encoding round the same way.

## Fitting wider models

[distill.py](distill.py) reuses all 236,832 registered pairs above. The two
inputs to each pair must share a target and a footprint. It chooses a
footprint per batch, so the scale and sharpening terms can be folded into
one set of filters before convolution. It applies the same near-native
taper as the decoder, including during training. Full-strength random
sharpening disappears near unity. Both branches of each pair share the
intensity transform and slider. Matching the other network happens after
packing and interpolating its corrections.

A five-layer, 32-channel model learns from the targets directly. Its first
three layers start from the 16-channel checkpoint. The extra layers start
near identity. The three-layer HTP student expands only the luma
input. It reads a 5 × 5 neighbourhood into 32 channels and uses 16
channels in both subsequent layers. Widening those layers made the
Hexagon v73 output change on repeated identical frames. The original
`npu` recipe trains that diagnostic network. Keep it out of the worker.

The `npu5` fit matches the large teacher with quantized activations.
The `npu5-display` fit refines that student against the original HTP
model and the procedural targets, using the decoder's clipping rule.
The paired loss includes high-frequency changes at different sampling
phases. This stage sees more resampled inputs and more dark patches.

The `npu5-structure` fit retains the same quantized graph. It draws 24%
of the batches from `reexpose`. A new loss compares the local variance
of the error to the combined variance of the image and target in 4 × 4
and 8 × 8 windows. This gives small, low-contrast details more weight.
The additional reward for contrast aligned with the target decreases
continuously to zero at native size. The pair loss still penalizes
contrast that changes with the sampling position.

The NPU uses a separate `npu5-curve` fit from the same display checkpoint.
It starts the two extra [scale coefficients](README.md) at zero, draws
15% of batches from `reexpose`, and trains for 30,960 steps. The new
coefficients change the response between scales before per-channel
quantization. They add no HTP operations. The four-term structure fit
remains the teacher for the GPU.

The first GPU student learns from the smaller 16-channel model, which gave a
better balance on prefiltered textures. A second GPU fit adds a
16-to-16 pointwise transform, initialized to identity with a negative
slope of 0.93. This gives the model another nonlinear step without
another texture read or render pass. In each fit, the detail term
rewards contrast aligned with the reference. The motion term compares
the blurred errors at the two registered sampling positions.

The last GPU fit, `gpu-structure`, starts with 44 of the 48 channels in
the first layer. It adds one pair of texels on each outer edge of the
4 × 4 patch. A bilinear read averages each pair. During training the
model expands the four pairs and the original patch into one sparse
6 × 6 kernel. It subtracts the DC contribution of the pairs across
the inner 16 weights. Two extra scale terms start at zero and learn
how the response between small and large footprints should bend.
This stage uses the quantized five-tap teacher from `npu5-structure`,
the clipped reconstruction and the same two window sizes. It draws
18.6% of its samples from `reexpose`.

Run from the ZeroSR directory after the two initial fits. The full recipes
use PyTorch with CUDA and one CPU training thread. For a smoke test use
`--device cpu --steps 3 --batch 3` and a small subset of the files under
`data`. Use a new output path for each run.

Add `--compact` to `spatial/distill.py` when memory is tight. With all
333,344 pairs the samples occupy 1.40 GiB including the decoding table,
down from 2.79 GiB. Both figures exclude activations and the model.
The trainer keeps the original 16-bit intensities and 32-bit positions,
then expands just the rows it draws. On CPU, all 1,542 groups reproduced
the original float32 rows bit for bit. The option leaves the saved model
format and the display path unchanged.

```sh
python3 spatial/distill.py teacher "$work/data" "$work/htp.npz" "$work/teacher.npz"
python3 spatial/distill.py npu5 "$work/data" "$work/htp.npz" "$work/npu5.npz" \
    --teacher "$work/teacher.npz"
python3 spatial/distill.py npu5-display "$work/data" "$work/npu5.npz" "$work/display.npz" \
    --teacher "$work/htp.npz"
python3 spatial/distill.py npu5-structure "$work/data" "$work/display.npz" "$work/structure.npz" \
    --teacher "$work/htp.npz"
python3 spatial/distill.py npu5-curve "$work/data" "$work/display.npz" "$work/curve.npz" \
    --teacher "$work/htp.npz"
python3 spatial/htp.py "$work/curve.npz" "$work/knot_weights.h"
cmp "$work/knot_weights.h" npu_sr/knot_weights.h
python3 spatial/distill.py gpu "$work/data" "$work/gpu.npz" "$work/wide-gpu.npz" \
    --teacher "$work/htp.npz"
python3 spatial/distill.py gpu3 "$work/data" "$work/wide-gpu.npz" "$work/gpu3.npz" \
    --teacher "$work/htp.npz"
python3 spatial/distill.py gpu-structure "$work/data" "$work/gpu3.npz" "$work/cross.npz" \
    --teacher "$work/structure.npz"
python3 spatial/export.py "$work/cross.npz" "$work/cross.h"
cmp "$work/cross.h" compositor/zsr_weights.h
```

These fits use 79,500, 54,600, 28,700, 24,800, 50,000, 62,000 and 32,720 updates in order.
All mixed-width HTP stages mirror the input including the edge pixel, then
pad hidden features with zeros. The last two HTP fits use activation spans of
0.368, 0.283 and 0.236. Keep these in sync with `KnotModel::spans` in
`npu_sr/knot_model.h`. Verify the C++ reference against a device readback,
including borders and repeated frames. A single frame misses the v73
problem above.

`export.py` reads the original 844-float table and both three-layer
layouts. Both three-layer models use 1,940 floats per footprint term,
but the sparse model has six terms and the earlier model four. Each
must match its own `zsr_cells.frag`. For the sparse model, subtracting
the same reference from every input makes its own coefficient redundant.
The exporter omits that column. The reader restores it from the zero
sum before undoing the outer pairs' DC contribution. The intermediate
two-layer wide checkpoint only initializes the third layer.

### Fused activation quantization during training

The CUDA trainer uses Triton by default for the activation spans shared by
`npu5-structure` and `npu5-curve`. The two operations around each PReLU
simulate HTP rounding and saturation in FP32. Slopes and kernels keep
their existing quantization. This affects the training graph only. CPU
training, other activation spans, validation, export and phone execution
keep the reference implementation.

Before CUDA graph capture, the trainer compares outputs and gradients
with local PyTorch, including the derivative at clamp boundaries. A
successful fit prints `ZeroSR fused QAT activations` during setup.
A missing backend or failed preflight warns and selects PyTorch.
Use `ZEROSR_FUSED_QAT=0` for the reference path or `ZEROSR_FUSED_QAT=1`
to require fusion for CUDA QAT and surface setup errors. The latter also
opts other QAT spans into the preflight. Do not infer final model equality
from an exact local check. CUDA gradient reductions vary across fits.

In a matched 20,700-step laptop fit of the relay HTP student (27 December
2026, RTX 3080 Laptop, PyTorch 2.16.0+cu132), alternating 50-step blocks
took 341.9 s in PyTorch and 254.9 s with fusion, excluding graph setup and
pauses for other jobs. Both used 377,024 procedural pairs and 9,354
training crops. The largest PSNR loss across the eight held-out Sintel
conditions was 0.004 dB. Twelve laptop Vulkan replays covered three game
recordings at 1.5× and 2× with single-frame and four-phase inputs. The
largest image RMS increase was 0.24% or less. These figures describe a
training change. They do not predict runtime speed on the handheld.

To check the optional CUDA path in the training environment, run
`ZEROSR_TEST_CUDA=1 python3 tests/quality/test_zerosr_fused_qat.py` from the
ZeroSR runtime directory on a free GPU.
