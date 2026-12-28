# Endpoint and crossfade controls

On the 20 recordings, the normal GPU output beat a byte crossfade on
RGB error in 1,761 of 1,786 generated frames. The 25 losses include
24 at ×3 or ×4. The same check after reconstruction found 168 wins,
four ties and no losses. Keep the ordinary interpolation path.

These are software Vulkan replays. They use signed recordings and the
same regenerated RW1 and EV4 midpoints as the [boundary study](SEAM.md).
They do not establish displayed cadence or what an observer prefers.

## Comparison

For source interval A to B with gap g, target k is the original image
between the endpoints at k/g. The controls hold A, take the nearest
real (favor A at half), or mix the stored RGB bytes as
`floor(((g − k) A + k B + floor(g/2)) / g)`. No linear-light assumption
is made. Each generated result has the same target. Inputs to the
renderer exclude all missing images.

The table compares Joined, the [paired control](../dispatch/README.md),
with the byte crossfade. RGB MAE is in 8-bit levels per color channel.
Counts are Joined wins / losses with ties omitted. Percentages compare
pooled errors with the crossfade. Negative values mean lower error.
[Recorded scores](control-raw.json) include separate factors.
[Reconstructed scores](control-chain.json) use `pre` for RW1 and
`post` for EV4.

| Inputs | Frames | GPU MAE | Fade MAE | RGB | Gradient | Temporal | Severe RGB change |
|---|---:|---:|---:|---:|---:|---:|---:|
| Recorded ×2 | 472 | 2.785 | 4.923 | 471 / 1 | 471 / 1 | 471 / 1 | −77.68% |
| Recorded ×3 | 636 | 3.120 | 5.440 | 624 / 12 | 634 / 2 | 564 / 72 | −77.88% |
| Recorded ×4 | 678 | 3.424 | 5.804 | 666 / 12 | 676 / 2 | 598 / 80 | −72.46% |
| All recordings | 1,786 | 3.147 | 5.442 | 1,761 / 25 | 1,781 / 5 | 1,633 / 153 | −75.37% |
| RW1 ×2 | 90 | 7.135 | 13.947 | 90 / 0 | 90 / 0 | 90 / 0 | −49.76% |
| EV4 ×2 | 82 | 4.943 | 11.121 | 78 / 0 | 78 / 0 | 78 / 0 | −58.97% |

For an interior frame record its absolute RGB errors, horizontal and
vertical differences of the signed errors and the difference from
the preceding frame's signed errors. The final interior frame also
accounts for the transition to B. Endpoints have zero error on the
recordings. The reconstructed inputs use the original A and B as
references. Count a severe event once when any channel reaches 64.
Colors and ordered adjacent differences exclude alpha.

On the recordings, total gradient and temporal errors fell 25.42%
and 38.45% relative to the fade. The GPU retained 80.6% of the target's
total absolute edge amplitude, versus 84.2% for the fade. The same
figures were 72.2% and 78.5% for RW1 and 70.9% and 72.8% for EV4.
Preserving edge energy alone cannot verify the position or direction
of an edge. Both methods leave a detail deficit on these inputs.

## Reproduction

Use the [same software setup](SEAM.md#reproduction) and a C++17
compiler. Set the software Vulkan ICD and the host slot limits. From
this directory run the following commands within the assigned CPU
share. The JSON includes hashes over all individual scores. The
full-frame sums must reproduce the sparse reference deltas for RGB,
gradients, time and the severe events on each input family. The
original Detail branch is only a check on these measurements.

```bash
set -eo pipefail
python3 -B test_control_score.py
python3 -B control_score.py "$RENDERER" --recordings "$CAP" | cmp - control-raw.json
python3 -B control_score.py "$RENDERER" --chain "$PACE" "$LAYERS" "$JOINT" "$WORK/chain" | cmp - control-chain.json
```

## Rapid camera motion

The [camera study](turn/README.md) checks these controls against the
opt-in GPU camera path alongside rotation, edits, trajectory ambiguity
and delivery through the complete offscreen adapter.
