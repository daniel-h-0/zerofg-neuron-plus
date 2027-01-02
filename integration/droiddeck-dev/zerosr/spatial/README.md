# ZeroSR at any render size

Set the output to the display resolution. Lower the **render** size to fit
the game. On a 1080p display, 60% is 1152 × 648, two thirds is 1280 × 720,
and 75% is 1440 × 810. You can use an odd size such as 1365 × 767 too.

| Start with | Use it for | What the profile sets |
|---|---|---|
| **ZeroSR GPU** | A first try, quick input response, dynamic resolution | `grid=any`, 0% sharpening, current frame |
| **ZeroSR NPU** | A steady render size, finer detail or less work on the GPU | `grid=npu`, `npu_knots=1`, 0% sharpening, one source frame buffered |

These are [upscaling-only profiles](../app/README.md#development-profiles) for
the matching development build. Both run at full correction strength
with jitter and frame generation off. Zero sharpening still runs the
network. At 120 fps near native resolution, prefer GPU.

Try a slow camera turn past foliage, signs or railings. On a soft,
prefiltered picture try **10%** on either route.
Repeat the turn and back off if details start to shimmer. [Slider measurements](#choosing-sharpening)
show the tradeoff between recovering detail and keeping it steady.
[Video scores](../measurements/PERCEPTION.md) include both VMAF
models, XPSNR, and comparisons at equal contrast.

The GPU option is also a regular display filter next to FSR 1 and
Snapdragon GSR in the matching DroidDeck build. Select the **DroidDeck**
profile to use that menu. It remembers its ZeroSR setting separately from
FSR. The new models leave older Grid choices and saved game settings intact.

[Measurements on the Thor and the host](../measurements/CONTINUOUS.md)
include the tradeoffs, unfavorable cases and details of the tests. These
are offscreen results. A game competes with the compositor for resources.

## Choosing sharpening

The 44-channel GPU and 32-channel NPU networks both start at **0%**
extra sharpening. That gave the lowest mean motion error in each
test below. For a soft picture, **10%** recovers some contrast.
At 40% the cost in motion is much larger.

| Input and extra sharpening | GPU image error | GPU motion error | GPU detail | NPU image error | NPU motion error | NPU detail |
|---|---:|---:|---:|---:|---:|---:|
| Single sample, 10% | +0.40% | +0.76% | +1.33 | +0.37% | +0.78% | +1.31 |
| 2 × 2 coverage, 10% | 0.00% | +1.20% | +1.64 | +0.09% | +1.04% | +1.56 |
| 2 × 2 coverage, 20% | +0.28% | +2.52% | +3.31 | +0.42% | +2.12% | +3.04 |
| 2 × 2 coverage, 40% | +1.61% | +5.41% | +6.59 | +1.73% | +4.52% | +5.99 |
| Game replay, 10% | +0.34% | +0.60% | +2.34 | +0.33% | +0.60% | +2.17 |

Each entry averages paired changes from 0%. Lower RMS errors are better.
Detail is the percentage-point change in high-frequency contrast aligned
with the reference. [Individual results](../measurements/evidence/spatial/slider-26.json)
use Vulkan on the laptop and an integer reference for NPU inference. Each
rendered row covers three cameras at eight sizes and follows known
motion. For the eight resampled game clips, the second error measures
changes at fixed screen coordinates. The earlier [48-channel sweep](../measurements/evidence/spatial/slider.json)
used different weights.

Use `spatial/qualify.py --validation --curves --npu-curves --reference ...`
with the [replay tools](../temporal_bench/README.md#qualifying-spatial-defaults)
for the rendered sweep. Jitter has its own **20%** display control.
It does not sharpen the stored history. See the [jitter display sweep](../measurements/PERCEPTION.md#sharpening-after-jitter-history)
for the effect on motion and contrast.

## What makes the ratio continuous

The old Grid path selects special weights at exactly 1.5× and 2×. The
[previous continuous GPU model](C9.md) removed that switch. Its nine
polynomial coefficients belonged to one source cell. Approaching a
shared edge from two sides could still produce two different corrections.

Both new networks predict **four luma corrections per input pixel**.
They belong to a vertex, the midpoint to its right, the midpoint below
and the centre of the cell. The next cell owns the next vertex and the
next two midpoints. A quadratic surface through the resulting 3 × 3
samples recovers the correction at any position. Adjacent cells use the
same three samples along their shared edge, so they agree on that edge.
The slope can change. Aliasing in the source can still change between sizes.

The source position is `(outPixel + 0.5) × source / output − 0.5` in
each axis. No intermediate image at 540p, 720p or another fixed size is
needed. The model sees the horizontal and vertical scales separately.
The CPU folds the learned tables into one set of weights per layer
when the size or sharpening changes. Both routes start with four terms.

```text
x = max(0.25, sourceWidth  / outputWidth)
y = max(0.25, sourceHeight / outputHeight)
weights = constant + horizontal × (1 − x²) + vertical × (1 − y²) + slider × sharpness
```

For the slider term, multiply the chosen strength by
`min(1, 10 × (1 − min(x, y)))`.

Both models add two more terms. With `m = 1 − (x² + y²)/2` and
`b = 4m(1 − m)`, their coefficients are `b` and `b(2m − 1)`. Both vanish
at native size. This lets the filter change shape between the endpoints
without a model switch. On GPU all six tables fold into 7,760 uniform
bytes. The NPU worker folds its tables before quantizing each kernel.
The HTP graph has the same tensor shapes at any coefficient count.

The conditioning saturates beyond 4× enlargement. Sampling continues
to use the true ratio. Near native size, sharpening fades, and a
[separate taper](TRAINING.md#gpu-model) pulls the shared vertex correction
toward zero. This leaves the midpoints useful when pixel centres fall
between samples. At native size the scaler skips the learned correction.

For spatial output, five bilinear samples move together. A clamp on the
corrected RGB uses those samples and the four source corners. Each corner
fades out as it leaves the cell. Five code values of headroom on either
side allow contrast without long bright or dark fringes. To restore
colour on a stroke, the shader measures how each channel changes with
brightness across the five taps. It adds the correlated part of the
colour change to the predicted luma correction, capped at about ten
code values per channel. Grey and constant inputs keep a neutral
correction. The [temporal accumulator](../temporal_bench/TRAINING.md)
also accounts for colour already recovered from previous frames.

In the single-frame output, a weak colour fit together with a small
predicted correction reduces the cubic boost and the correction together.
This limits grain on quiet backgrounds. The five taps already used to
fit colour supply the contrast measurement. The adjustment adds no
reads. The attenuation is strongest when there are at least two output
pixels per input pixel by area. Fade it out with a smoothstep from
0.50 to 0.94 input pixels per output pixel. Close to native size,
even a small change can remove the only evidence for a weak stroke.
Use both dimensions, including for unequal horizontal and vertical ratios.
A zero-strength control still uses the original cubic base, and
the separate missed-reply shader keeps its own edge estimate. The
`rgb` function in [knots.py](knots.py) mirrors the display. The training
target still uses the original luma base.

A smooth slope can have high contrast too. If the centre matches
the average of the left and right taps and of the upper and lower
taps in each channel, the local linear estimate needs no periodic
correction. [R8](../measurements/RAMPS.md) fades the correction on
these gradients. It retains strong predicted strokes and leaves
very low contrast to the existing grain control.

## Why the chips use different networks

| | GPU | NPU |
|---|---|---|
| Learned operations per source pixel | 4 × 4 luma and four outer pairs to 44 channels, then 1 × 1 to 16, 16 and 4 | 5 × 5 luma to 32 channels, then two 3 × 3 layers to 16 and a 1 × 1 projection to 4 |
| Spatial context | Sparse 6 × 6 | 9 × 9 |
| Representation | Shader arithmetic, four packed bytes | Quantization-aware training and eight-bit HTP operators, four packed bytes |
| Execution | One fragment pass for the network, one pass for the output | GPU luma fold, private HTP worker, GPU output using the reply for that source |

The GPU keeps the hidden layers local to a fragment. The NPU can afford
a wider view of the image. Both produce the same four-byte layout. The
GPU uses an allocation per in-flight context and reuses it while the
picture fits. The output shader samples only the active rectangle with
a one-texel rim, even after a shrink. The NPU path can import the shared
output buffer on a compatible Vulkan device. It can also copy the reply.

## When the NPU is waiting

One buffered source costs about 33 ms at 30 fps, 17 ms at 60 or 8 ms
at 120, before the rest of the presentation path. Monitor **correction
coverage** as well as frame rate. The private worker builds a graph for
the exact input, output and sharpening. It keeps up to eight serialized
contexts, each at most 2 MiB plus a header. A replaced executable, a changed
backend ID or different parameters cause a miss. Cache writes are optional.

A first size can start immediately. During rapid changes the compositor
uses the current picture. With no matching reply the single-frame NPU
route applies a [fitted edge correction](../measurements/MISSED.md)
in the existing output pass. A disabled or unavailable pipeline keeps
the plain base. The temporal route omits the missing neural correction.
After a resize the new graph needs both 100 ms at the same
size and an eighth consecutive draw there. At 30 fps that means about
233 ms before launch. This avoids starting a new graph for each short
stay, even if a frame stalls. For standalone scaling, wait for the same
two conditions before buffering a source or sending its luma to the
worker. Otherwise at 24 fps a four-frame stay can bring back the delay
before the replacement graph can start. Temporal history can collect
samples independently while the compositor shows the current picture.
At least 500 ms separate launches. Each accepted reply must
match the buffered source. Late replies are discarded. The compositor
does not run the GPU network to cover gaps. If the size keeps changing,
choose the GPU profile. See the [resize tests](../measurements/RESIZING.md)
for the effect on moving images and worker starts.

The NPU protocol accepts enlargement on either axis, no shrinking, at
least 64 pixels per input axis and at most 4096 per output axis. This is
a protocol limit. Tested dimensions and practical costs are narrower.
The worker uses the same four-byte result at exact and neighboring ratios.

## Integration and checks

- For the accumulator, both models supply unsharpened corrections at
  the history sample position. Display sharpening comes afterwards. The
  older four-phase resolve (`tsr=0`) has no input for these corrections.
- With generation enabled, the app keeps NPU SR on its existing Grid
  protocol. It remembers the upscaling-only NPU choice for when generation
  is turned off. A late or unavailable correction never switches the
  generation engine.
- [Training](TRAINING.md) covers the registered phase pairs, both models
  and regeneration of their tables. [Replay](../temporal_bench/README.md#qualifying-spatial-defaults)
  covers image quality, motion, phase boundaries, filtering and timing.
- The model tables are in [the GPU header](../compositor/zsr_weights.h)
  and [the NPU header](../npu_sr/knot_weights.h). The shared decoder is
  [zsr_cell.glsl](../compositor/zsr_cell.glsl). [The spatial output shader](../compositor/zsr_out.frag)
  and [the accumulator](../compositor/jsr_acc.frag) read it at their own sample positions.
