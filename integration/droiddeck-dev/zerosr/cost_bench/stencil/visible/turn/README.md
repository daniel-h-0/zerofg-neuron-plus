# Camera turns mistaken for edits

A rapid camera turn and an edit can both have low same-pixel correlation.
The diagnostic in `probe.py` marks inferred cuts in alpha and verifies that the
RGB channels stay unchanged. In the first 60 turn stresses, 55 pairs emitted
B in every phase. An independent control bypasses just that final hold.
Neither diagnostic ships in the [optional build](../../../../app/gpu/CAMERA_TURN.md).

## What changes

Only the optimized ReallyZero context runs this hypothesis on an inferred
cut. The initial pass evaluates 1,305 combinations of yaw, roll and focal
length. Six seeds survive. A separate one-invocation shader rejects a bad
coarse cost before the four refinement levels. It writes one indirect
command for refinement and another for the RGB check. The check can reuse
the first command for output. The retained correlation is outside both.
Compute and indirect barriers protect both consumers.

The fit has to explain a majority of the visible scene in both directions,
beat the untranslated pixels and a displaced alternative, and avoid
disagreement with stationary patches. The selected output samples the real
endpoints at the projected phase. Both views contribute where available,
with the visible endpoint alone at a one-sided boundary. A double miss
preserves the old picture. The policy does not overwrite the cut decision
or the engine's correlation history.

A separate cost gate matters. On a diagnostic capture of 214 inferred cuts
preceding the fresh-texture test, the worst accepted coarse cost was 13.303.
A bound of 14 retained 61 of 61 repairs and rejected 98 of 100 inferred
edits early, including all 48 recognized cross-recording cuts. The RGB
check rejected the two remaining mirrored edits. Twelve other hard edits
had no inferred cut and could not trigger the extension. The coarse bound
was chosen after seeing this sample. `filter.json` pins the diagnostic and
the packet / output hashes across all splits.

**Rejected implementation.** A storage-dependent branch inside shaders
with workgroup barriers was unstable on system 720p. Removing the matrix
precomputation alone still changed 600,307 pixels on the second repeat of
packet 10 phase 1. Eight differed by at least 64 and the peak difference
was 109. The CRCs were `59c95208` and `eefb8e97`. The separate indirect
gate keeps these workgroups uniform. It reproduced the unfiltered device
predictions exactly. This isolates a failure mode without claiming a
particular compiler bug.

## Quality and scope

Both generators saw identical endpoints. The scalar Neuron+ comparison
uses its own solver and its own rule for which endpoint to show across a
cut. All errors use the original hidden intermediate RGB frames.
`results.json` contains all cases, including ties and losses. MAE in the
table is pixel weighted over **changed** phases only.

| Split | Pairs | Phases | Changed pairs | Changed phases | GPU control | Camera | Neuron+ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Initial turns and layers | 60 | 116 | 13 | 25 | 46.702 | 7.703 | 14.681 |
| Development axes and edits | 72 | 144 | 21 | 46 | 48.981 | 6.914 | 12.062 |
| Continuous recording, cross-cut, hold | 180 | 360 | 0 | 0 | — | — | — |
| Captured textures in generated motion | 32 | 70 | 2 | 4 | 28.902 | 0.997 | 2.160 |
| Held-out axes and edits | 96 | 180 | 25 | 50 | 51.305 | 6.912 | 15.129 |
| New texture motions | 32 | 60 | 0 | 0 | — | — | — |

The 25 held-out recoveries came from 30 inferred camera cuts. Across all 125
changed phases, whole-frame RGB, gradient, temporal error and severe counts
never increased. At 32 × 32 granularity there were 186,666 wins, 12 losses
and two ties. 95,975,648 severe pixels were corrected and 690,857 new ones
introduced. The severe threshold is a peak RGB difference of 64. On a
±4% shift of the hidden target time, RGB improved in every comparison but
six early and four late results lost on a temporal or gradient measure.
`timing.json` names them. Keep the distinction between improvements on
rendered challenges and evidence from real gameplay. The 1,786 recorded
and 172 reconstructed target predictions were bit-identical to the
existing GPU path.

### Rotation path and boundaries

`trajectory.py` replays the pinned coupled-rotation subset with the
independently verified Neuron+ fixed-axis generator. `regions.py` extends
that check to every repair, retaining the original geometry and layers.
It keeps the specialized fixed-axis transform for zero pitch and uses
Rodrigues rotation of the relative pose for the remaining turns. Every
anchor was matched to the earlier packet hash. The generator preserves
all observed bytes and all predicted bytes. Only evaluation targets change.

| Trajectory | GPU control | Camera | Neuron+ | Camera center | Camera sides | Camera corners | Worse 32² tiles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Euler | 49.024 | 6.966 | 13.643 | 6.384 | 7.416 | 8.102 | 12 |
| Fixed axis | 48.991 | 10.871 | 9.905 | 10.112 | 11.358 | 12.456 | 340 |

The central half of each dimension defines the center. The outer eighth
of one dimension defines the sides and the outer eighth of both defines
the corners. The remaining pixels form a fourth zone. No zone had higher
RGB or severe-count totals in any changed phase. Corner gradient error
increased on the 720p combined seed 247 Euler midpoint and the 1080p seed
202 fixed-axis midpoint. On the 47 combined-axis phases, camera / Neuron+
MAE was 6.96 / 15.89 for Euler and 15.73 / 7.58 for fixed axis. Endpoints
alone do not identify the hidden path. See `trajectory.json` and
`regions.json`.

### History matters

`chronological.py` renders three adjacent intervals with no reset inside
the sequence. It checks 12 original center intervals by hash and adds 40
disjoint sequences with bare turns, moving slats, translucent panels,
strips and narrow foreground objects. Of 156 intervals and 342 phases,
the camera build changed 11 first intervals covering 29 phases. None of
the remaining 104 intervals changed. Seven of the anchored pairs had
changed in isolation. None changed when warmed. The existing cut check
can already suppress a false cut using flow correlation if the pair has
history. `chronological.json` separates these outcomes.

### When a plausible turn is an edit

A separate negative control reuses 20 recordings and eight signed turn
pairs. It evaluates 156 edits, with a declared-cut control for each edit.
The forced-cut policy held A for every phase. Neither arm receives cut
metadata in the main comparison. The unchanged fast path ordinarily
holds B when it detects a cut. For a hard edit at the beginning of the
interval, the counterfactual target is therefore B in every phase.

| Untagged challenge | Pairs | GPU camera changed | MAE on changes against B |
| --- | ---: | ---: | ---: |
| Jump within one recording | 20 | 0 | — |
| Black or white flash and return | 112 | 0 | — |
| Replace the central quarter of B | 8 | 0 | — |
| Replace the central sixteenth of B | 8 | 4 | 48.134 |
| Jump between two views of the same scene | 8 | 6 | 48.489 |

The last row has identical inputs to a genuine turn. No two-frame image
rule can infer the edit timing there. A spatially concentrated change is
more informative. Four small edited panels passed the global fit and
introduced 7,241,179 severe pixel errors under the early-cut assumption.
These are deliberately adverse targets. They do not estimate the rate of
such errors in play. An unchanged result also need not be a correct hold.
See `cuts.json` for both counts. Keep the camera build optional.

## Reproduction

Use separate source, output and scratch directories. Set `VK_DRIVER_FILES`
to a single software Vulkan ICD and `LP_NUM_THREADS` to the granted CPU share.
Use the host slot helper for long runs. The renderer checks for llvmpipe.
`STUDY` is the Neuron+ `adaptive/foreground_study` tree with the signed
`turns` and `reflected` fixtures. `CAP` holds the 20 private recordings and
`TEXTURES` the signed texture cache named by the parent study. No pictures
are stored here. The public export uses the [GPU recipe](../../../../app/gpu/CAMERA_TURN.md).
The solver reference uses the earlier `joined.py option` recipe from the
[dispatch study](../../dispatch/README.md), kept separate from the current
production-selector library.

```bash
python3 -B probe.py "$JOINED" "$DD" "$WORK/ref"
python3 -B probe.py "$JOINED" "$DD" "$WORK/trial" --candidate
python3 -B verify.py "$WORK/trial" --policies "$WORK/ref" "$STUDY" | cmp - policy.json
python3 -B cuts.py "$STUDY" "$CAP" "$WORK/ref" "$WORK/trial" | cmp - cuts.json
python3 -B device_build.py "$DISPATCH" "$DD" "$WORK/host" --diagnose
python3 -B production.py "$WORK/host" "$DD" "$WORK/selector"
python3 -B turn_score.py "$STUDY" "$CAP" "$TEXTURES" "$WORK/ref" "$WORK/selector" --rows "$WORK/rows" | cmp - results.json
python3 -B timing.py "$WORK/rows" "$WORK/selector" "$STUDY" "$TEXTURES" | cmp - timing.json
python3 -B trajectory.py "$WORK/rows" "$STUDY" "$WORK/ref" "$WORK/selector" | cmp - trajectory.json
python3 -B regions.py "$WORK/rows" "$STUDY" "$TEXTURES" "$WORK/selector" | cmp - regions.json
python3 -B chronological.py "$WORK/rows" "$STUDY" "$WORK/ref" "$WORK/selector" | cmp - chronological.json
python3 -B turn_packet.py "$WORK/rows" "$STUDY" "$CAP" "$TEXTURES" "$WORK/clips"
python3 -B fallback.py "$WORK/host" "$WORK/clips" "$DD" | cmp - fallback.json
python3 -B verify.py "$WORK/selector" --recordings "$CAP" | cmp - recordings.json
python3 -B verify.py "$WORK/selector" --chain "$PACE" "$LAYERS" "$JOINT" "$WORK/chain" | cmp - chain.json
python3 -B device_build.py "$DISPATCH" "$DD" "$WORK/android" --ndk "$ANDROID_NDK_HOME" --diagnose
python3 -B device_score.py "$BEFORE" | cmp - original.json
python3 -B device_score.py "$AFTER" --filtered | cmp - device.json
python3 -B test_turn.py
```

`DISPATCH` is the pinned dispatch-only export. The selected and ordinary
host libraries are linked into distinct processes. Only the CPU selector
probe simulates a qualifying driver identity for the branch query.
`device_score.py` verifies the actual driver IDs, module sets, executable
digests, frame hashes, repeat order and reference contrast in each
retained device archive. The selected 21 pairs contain 34 phases per
driver and eight renders per process. All 2,176 phase rows matched the
earlier unfiltered images at the corresponding driver, build and repeat.
The [adapter study](WORKER.md) covers history, deadlines and the cost of
scoring images on uncached memory.
