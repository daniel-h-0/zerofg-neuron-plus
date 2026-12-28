# Can local contrast protect a clipped-edge correction?

**Keep Detail and its guards out of the app.** Clamping each changed
color to the original range nearby removed the pooled severe gradient
increase across all three input sets. It still introduced new severe
RGB errors in 241 recorded frames. On reconstructed inputs it raised
total gradient error even as the severe count fell.

The [edge taper](SEAM.md) and these tests use the same signed GPU
pictures. The control is the ordinary rendered image before any
Detail changes. The candidate is the full rendered Detail result.
This is an offline test of the effect of a guard after quantization.
A renderer would need a way to access both results and the adjacent
pixels. No timing claim or runtime implementation follows from this
comparison.

## Guard definitions

Each proposal sees just the two rendered pictures. Only the scorer
reads the withheld target. At each pixel, consider its four cardinal
neighbors, repeating the center at a physical display boundary.
Use the sum of absolute channel differences for each pair. Compare
the original contrast with two alternatives.

* The single change compares the proposed center with each original
  neighbor.
* The joint change compares the proposed center with each proposed
  neighbor, regardless of what the neighbor's own guard will decide.

`hard` keeps all changes. `bounded` clips each proposed channel to the
range across the original center and the four original neighbors.
Every other guard accepts the complete proposed center or retains
the original.

| Guard | Condition for accepting a change |
|---|---|
| descent | The single change reduces the sum of the four contrasts. |
| closed | Descent holds and the joint change does not raise the sum. |
| pin | Descent holds and none of the four single contrasts increases. |
| all_neighbors | No single contrast rises toward an unchanged neighbor. |
| solid | The previous condition holds, at least three neighbors change and the joint sum does not increase. |
| spread | At least three neighbors change and the joint sum does not increase. |
| interior | All four neighbors change. |
| guarded | All four neighbors change and the joint sum does not increase. |
| together | None of the four joint contrasts increases. |
| quiet | The previous condition holds and at least three neighbors change. |
| border | Descent and the unchanged-neighbor test hold, with at least one unchanged neighbor. |

These tests use the original proposal mask to make decisions.
After each guard, rebuild the actual change mask. A veto can move
the boundary into the interior of the original patch. Count each
incident RGB gradient once, and include transitions to unchanged
phases and both endpoints. The [scoring conventions](SEAM.md)
retain the actual endpoint errors for reconstructed inputs.
Severe means an absolute error of at least 64 in any channel.
The 32×32 local loss count is across generated images.

## Recorded inputs

The [raw receipt](nearby-raw.json) covers all 1,786 recorded phases
and includes all 13 choices. Selected results below give the frame
counts, severe spatial corrections and signed changes in severe
gradient counts. Negative changes mean fewer severe gradients.

| Guard | Better / worse frames | Severe RGB fixed / added | Crossing | Interior | Worse tiles |
|---|---:|---:|---:|---:|---:|
| hard | 599 / 90 | 4,798 / 898 | +904 | −34 | 4,505 |
| bounded | 618 / 70 | 4,091 / 539 | −257 | −271 | 3,508 |
| all_neighbors | 549 / 55 | 3,360 / 221 | −424 | −53 | 2,357 |
| pin | 436 / 2 | 96 / 5 | −103 | 0 | 1,773 |

Bounded retained 5,247,914 of the original 6,490,202 summed RGB
error reduction. Its combined gradient error fell by 229,318.
The strict pin condition reduced RGB error by only 96,889.
Every tested guard added a severe RGB error to at least five frames.

## Reconstructed inputs

The [chain receipt](nearby-chain.json) covers 90 RW1 midpoints
(`pre`) and 82 EV4 midpoints (`post`). For each choice, it also
retains every frame with a whole-image or transition loss. The
severe gradient change and summed gradient error combine crossing
and interior edges. The two columns can disagree.

| Chain | Guard | Better RGB and transitions | Frames with new severe RGB | Severe gradient change | Gradient error change |
|---|---|---:|---:|---:|---:|
| RW1 | hard | 86 | 29 | +44 | +603,003 |
| RW1 | bounded | 86 | 19 | −86 | +148,919 |
| RW1 | all_neighbors | 81 | 4 | −50 | +115,846 |
| RW1 | pin | 69 | 0 | −3 | −2,498 |
| EV4 | hard | 77 | 18 | +157 | +693,035 |
| EV4 | bounded | 77 | 6 | −67 | +187,022 |
| EV4 | all_neighbors | 76 | 1 | −49 | +160,829 |
| EV4 | pin | 59 | 0 | −6 | −2,022 |

Pin avoided new severe RGB errors on the two chains. It still raised
whole-image RGB error on 5 RW1 and 10 EV4 midpoints. This screen
covers nominal interpolation times. No alternative qualified for a
timing-offset or device-cost trial.

## Reproduction

Use the [same software setup](SEAM.md#reproduction) and the renderer
that includes all six arms through `detail`. Set the software Vulkan
driver explicitly and use the assigned CPU slots. From this directory,

```bash
set -eo pipefail
python3 -B test_nearby.py
python3 -B nearby.py "$RENDERER" --recordings "$CAP" | cmp - nearby-raw.json
python3 -B nearby.py "$RENDERER" --chain "$PACE" "$LAYERS" "$JOINT" "$WORK/chain" | cmp - nearby-chain.json
```

Both paths verify the original output hashes and reproduce every
Detail control score from the earlier comparison. The recordings,
reconstructed frames and sparse pixel caches stay private.
