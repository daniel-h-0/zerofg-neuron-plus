# Boundary corrections after reconstruction

This offline check pairs the [detail rule](README.md) with two
preserved GPU ZeroSR input sets at 60 Hz. It uses ten real endpoints
per main clip after fourteen warm-up frames. Independent 120 Hz
renders supply the midpoint truth. Nothing in the generator receives
the truth, object labels or scored residuals.

* In the RW1 set, positions of the foreground are sampled on the
  jittered input grid before reconstruction, with stationary UI on the
  unshifted grid. Slats, blind and clean controls supply 45 ×2 pairs at
  each height. The replay uses all ten retained endpoints. The
  [ink study](../ink/README.md) uses a smaller subset.
* In the EV4 set, the foreground and UI are composed on the target grid
  after reconstruction, with separate clean and held controls. The
  schedule and ground-truth hashes are those of the joint study, with
  41 ×2 pairs at each height. The held control fixes the true sequence
  to the same retained endpoint throughout.

The sets differ in content and composition. Their scores cannot rank
the upscalers. No footage, generated image or application cache is
stored in this folder.

## What changes

Let `e(A)`, `e(M)` and `e(B)` denote the signed RGB error against the
corresponding truth at a fixed screen coordinate. The transition score
is the sum of `abs(e(M) − e(A)) + abs(e(B) − e(M))` across channels and
pixels. Use the actual reconstructed endpoint errors in both arms.
A smaller midpoint error can coincide with a larger transition score.
The frame score, severe threshold and 32×32 tile measures follow the
[main study](README.md#scoring).

| Inputs | Pairs | Better RGB | Better transitions | Better on both | RGB wins with worse tile | RGB wins with new severe pixel | Severe fixed / added |
|---|---:|---:|---:|---:|---:|---:|---:|
| RW1, 720p | 45 | 42 | 42 | 41 | 29 | 4 | 94 / 7 |
| RW1, 1080p | 45 | 45 | 45 | 45 | 44 | 25 | 392 / 45 |
| EV4, 720p | 41 | 38 | 38 | 38 | 30 | 1 | 80 / 1 |
| EV4, 1080p | 41 | 39 | 39 | 39 | 39 | 17 | 312 / 23 |

There was one RGB loss and one transition loss, both at 720p on RW1.
They concern different inputs. In `forest_slats_1_rw1`, source 14→15
saved 18 summed RGB codes and cost eight in the two transitions
(+26 into the midpoint, −18 out). In `forest_clean_0_rw1`, source
17→18 cost one RGB code and saved 12 in the transitions (−13, +1).
All remaining comparisons were improvements or ties.

No changed pixel fell on an authored moving body, its exposed region
or its HUD panel. The observed gains therefore concern other image
content. The local losses remain common, including at least one
regressed tile in every winning 1080p EV4 frame. Keep the boundary
rule experimental.

## Reproduction

Use the [software renderer and CPU allowance](README.md#rebuild).
`PACE` contains the original low inputs, targets, EV4 results and
`chain-720.json` and `chain-1080.json` manifests. `LAYERS` holds the
private `rw1-<scene>-<height>-<kind>-<version>` folders, each with
`info.json` and the ten reconstructed images in `real.rgba`. These are
the original RW1 outputs checked against the worker, jittered input,
manifest, coverage and retained-output fingerprints. `JOINT` is the
Neuron+ study directory `adaptive/foreground_study/joint` containing
the pinned `occluder.py` and support modules. `RENDERER` is the
directory produced by the ordinary `rim_probe.py` build, with
`replay/fg-720` and `replay/fg-1080`.

```bash
set -eo pipefail
python3 -B chain.py "$WORK/chain" --render "$RENDERER" "$PACE" "$LAYERS" "$JOINT" | cmp - chain-results.json
python3 -B chain.py "$WORK/chain" | cmp - chain-results.json
python3 -B test_chain.py
```

The second command rechecks the recorded rows, including the complete
endpoint and truth hashes, both transition components, labels and
per-frame extrema. Keep these larger rows in private scratch.
