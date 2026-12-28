# Do GPU boundary repairs create new edges?

They can. On 20 retained recordings the [Detail rule](README.md)
reduced the count of severe RGB errors by 3,900 and increased the
severe gradient count across its own repair boundaries by 904.
Reusing the Neuron+ four-layer fade reduced that increase to 95. Giving
the outermost pixel only a quarter of the proposed correction removed
the increase on this set. The same treatment still added 17 severe
boundary gradients on the EV4 replay. Keep Detail and its fades off.

## Measurement

Replay the two exact shaders, including downstream cleanup. On each
withheld phase a pixel belongs to the proposed repair when its 8-bit
RGB differs. Inspect every horizontal and vertical edge incident on
that set once. A crossing has one changed pixel. An interior edge has
two. Keep those sets fixed across methods, including where a weaker
weight rounds back to the original color. The physical display edge
does not add a neighbor. The sparse implementation retains the union
of all changed positions over a source interval plus a one-pixel halo.

Let `e(i)` be rendered RGB minus withheld RGB at pixel `i`. For each
directional edge measure `e(i) - e(j)` in signed units. Use the same
formula between consecutive frame errors, including the transitions
from A and to B. Raw recordings have exact endpoints. Reconstructed
inputs use their own measured error against the original targets.
Sum absolute channel errors and report severe events separately.
A severe event has at least one absolute channel value ≥64. Track
new and fixed events against the unchanged control on identical
support. All deltas below use trial minus control.

This is a post-render diagnostic. It mixes two quantized images using
integer eighths, with half units rounded up. The mask uses the paired
renders alone. Reproducing a blend before cleanup in a live shader
would require a separate evaluation of quality and cost.

* `hard` keeps Detail as rendered. `quarter`, `half` and `three` give it
  2, 4 and 6 eighths everywhere it changes RGB.
* `fade` uses 4, 5, 6, 7 and then 8 eighths from the outermost changed
  pixel inward. `linear` uses 2, 4, 6 and then 8. Count layers with
  four-neighbor connectivity.
* `border` and `rim` use 4 and 2 eighths respectively on the outermost
  layer and the full correction elsewhere. `smooth` uses 4 plus the
  number of changed neighbors, counting a missing physical neighbor
  as a copy of the current pixel.

## Retained recordings

The [receipt](seam-results.json) covers 1,786 generated frames. Detail
changed 1,483,377 pixels, with 2,323,137 crossing edges and 1,731,160
interior edges. Counts below are severe deltas except for the first
two numeric columns. A negative delta improves the total. RGB here
is the sum of absolute channel errors across the entire replay.

| Method | Better / worse frames | RGB delta | Severe RGB | Crossing | Interior | Temporal |
|---|---:|---:|---:|---:|---:|---:|
| Hard | 599 / 90 | −6,490,202 | −3,900 | +904 | −34 | −7,501 |
| Fade | 612 / 73 | −4,229,372 | −3,176 | +95 | −156 | −6,070 |
| Border | 613 / 73 | −4,644,743 | −3,574 | +95 | −168 | −6,807 |
| Rim | 614 / 63 | −3,450,770 | −3,159 | −32 | −180 | −5,974 |
| Linear | 617 / 60 | −2,890,162 | −2,700 | −32 | −157 | −5,113 |

Rim fixed 790 crossing events and introduced 758. It still produced
new severe RGB errors in 184 frames and raised total RGB error in
3,391 individual 32×32 regions. Report the interior gradients too.
A soft outer layer can simply shift the error to the next pixel.

## Reconstructed endpoints

The [stacked replay](CHAIN.md) has the original 90 RW1 and 82 EV4
midpoints. The [second receipt](seam-chain.json) includes all nine
weights, every whole-frame exception and both spatial and temporal
scores. The counts below are pooled over 720p and 1080p.

| Source | Method | Better RGB and time | RGB delta | Severe crossing | Severe interior |
|---|---|---:|---:|---:|---:|
| RW1 | Hard | 86 / 90 | −725,828 | +94 | −50 |
| RW1 | Fade | 87 / 90 | −413,634 | 0 | −36 |
| RW1 | Rim | 86 / 90 | −309,973 | −22 | −45 |
| EV4 | Hard | 77 / 82 | −815,695 | +201 | −44 |
| EV4 | Fade | 76 / 82 | −462,000 | +122 | −24 |
| EV4 | Rim | 76 / 82 | −359,076 | +17 | −24 |

RW1 retains a temporal loss at the 720p slats frame 14 under Fade
and a one-unit spatial loss at clean frame 17 under Rim. In EV4,
Rim still raises total crossing error by 54,566 units and interior
error by 98,507. The lower severe interior count can coexist with
many more small errors. A frame average cannot qualify this feature.

The [local contrast comparison](NEARBY.md) tests a different veto on
these same frames. It rebuilds the affected edge set after masking
each correction. It still finds new severe errors on real material.

The [full-frame controls](CONTROLS.md) also compare the normal GPU
path with holding, selecting or blending the real endpoints.

## Reproduction

Use the [software-only renderer](README.md#rebuild), recordings root
and assigned CPU allowance. Regenerate the signed [chain inputs and
row files](CHAIN.md#reproduction) first. Pair and image hashes fail
closed on mismatches. The checks make no device or GPU timing claim.

```bash
set -eo pipefail
python3 -B seam.py "$RENDERER/replay/fg-720" "$CAP" | cmp - seam-results.json
python3 -B seam_chain.py "$RENDERER" "$PACE" "$LAYERS" "$JOINT" "$WORK/chain" | cmp - seam-chain.json
python3 -B -m unittest discover -s . -p 'test_seam.py'
```
