# Repeated edges after jitter-assisted reconstruction

Keep this experiment outside the installed renderer. A moving foreground
with two recurring colors can be reconstructed very accurately on some
inputs. Choosing when that foreground moved is a harder problem. The same
two input pictures support incompatible intermediate pictures. A held HUD
stroke can also match one of the moving colors.

## What the shader does

The starting point is the separate layer-repair export. Three passes reuse
its existing buffers. One examines 4,096 deterministic samples per axis
for a recurring edge, then 16,384 samples to estimate how both edges of
the foreground moved. Another compares the two colors at 561 shifts using
up to 256 supporting points. The last scores the shifts against the
observed footprint. That guard matters on a repeating fence where the
wrong period can look like an excellent match. The first version sometimes
chose −12 px for a +6 px displacement.

Only an identified continuation of the preceding pair can use its vote.
The axis, ordered palette and motion have to agree. A camera cut clears
the vote. Generated phases never advance it. The final pass looks for
consistent neighbors in both real pictures, the contrasting color at the
destination, adequate support for a fractional shift and at least 48
levels of disagreement with the ordinary output. The conservative variant
also checks endpoint separation and whether an already plausible ordinary
pixel would be moved away from both endpoints. Neither interpolator sees
the truth image or ownership mask.

## Device comparison on 27 December 2026

Real input to the interpolator here means a rendered RW1 source frame.
The moving slats, reversing colors and fixed UI are authored controls.
They were inserted into the low-resolution scene before reconstruction.
The moving foreground uses the scene jitter labels. The fixed overlay is
drawn last on the screen grid. RW1 processes 24 frames with temporal
reconstruction and post motion. We discard 14 warm-up frames and take the
first seven of the ten retained. The separate target uses screen-resolution
geometry at the chosen intermediate tick.

Each case supplies six ×2 pairs one frame apart, three ×4 pairs two frames
apart and two ×3 pairs three frames apart. The last two schedules deliberately
test wider motion. They are decimated cases with exact labels. Each height
also has six ×2 pairs with unknown sequence numbers and six with broken
continuity. Four passes swap the run order. The final pass records and
discards the first attempt for each pair before retrying. Repeated rows
have to match the original inputs, targets and output fingerprints.

A severe pixel has at least 64 levels of absolute error in any RGB channel.
Counts below are across unique generated pictures, scored once. Fixed and
added count crossings of that threshold. Worse counts pixels whose sum of
absolute RGB errors increased. Tables in `device.json` and `software.json`
also separate ×2, ×3 and ×4.

| Driver | Height | Phases | Fixed | Added | Worse | Added inside UI |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| System | 720 | 126 | 266,604 | 10 | 18 | 2 |
| System | 1080 | 69 | 256,321 | 2 | 8 | 2 |
| Turnip | 720 | 126 | 266,346 | 10 | 17 | 2 |
| Turnip | 1080 | 69 | 254,919 | 2 | 7 | 2 |

The complete hardware comparison contains 1,560 phase rows. All three
×3 schedules per driver at 1080p and all six at 720p were unchanged.
The first pair after each reset, unknown and broken IDs, clean cases,
alpha and all pixels outside the scoring rectangles were unchanged.
The two added UI errors at every height and driver are a failure to
protect the overlay. There was no such error on the 1080p ×2 subset.

GPU costs are the median of paired differences over passes two and three.
A timestamp covers a whole pair including every phase. A pair counts as
active if at least one phase changed.

| Driver | Height | All pairs | Active | Clean scenes |
| --- | ---: | ---: | ---: | ---: |
| System | 720 | +1.430 ms | +1.671 ms | +0.334 ms |
| System | 1080 | +1.508 ms | +2.131 ms | +0.357 ms |
| Turnip | 720 | +1.322 ms | +1.547 ms | +0.316 ms |
| Turnip | 1080 | +1.433 ms | +1.982 ms | +0.360 ms |

These are isolated dispatch costs. No gameplay delivery or display
observation is implied.

## What can go wrong

The additional software replay keeps the original endpoints, generated
images and background truth fixed. Only the target position of the moving
layer changes. Under constant velocity it is halfway between observations.
Under an early step it has reached the next position. Under a late step it
remains at the previous position. All three would produce exactly the same
input sequence. The 18 primary 720p slat phases give these net reductions
in severe pixels. Negative means more severe errors.

| Candidate | Uniform | Early | Late |
| --- | ---: | ---: | ---: |
| Ink | 99,231 | −76,646 | −75,136 |
| Conservative | 5,072 | 2,741 | 999 |

The conservative arm still increased total RGB error by 81,885 on early
steps and 963,443 on late steps. Its severe count alone would obscure
these regressions. On 27 additional challenge phases the stronger arm
saved 124,671 severe pixels for uniform motion but added 64,741 early and
69,205 late. The broad 99-phase challenge included an aliased period,
lower contrast, half transparency and a faster traversal. All four of
those cases produced no changes. The inverted palette added two severe
errors. Results on the other seven cases appear in `controls.json`.

Two separate broad comparisons ran on llvmpipe. Both this experiment and
the independent joined dispatch optimization matched 1,786 generated RGB
fingerprints from 20 retained source recordings at ×2, ×3 and ×4, with
opaque alpha. The cut, burst and retry suite matched the 448 ordinary
phase records and their 448 retries except for time and fill counts.
That is useful regression coverage. This experiment provided no measured
improvement on those retained recordings.

An independent screen of 18 changes to the stationary-detail weight in
`df_down.comp` had no common winner. Each added severe errors on either
the 72-phase four-recording subset or 45 primary RW1 phases. For example
the soft variant saved 967 on the former but added 19,648 on the latter.
`controls.json` retains each exact change as a list of zero-based source
line ranges with exclusive ends and replacement text. Apply from the
last range to the first to the pinned ordinary source and check the
resulting shader hash. This is separate from both foreground variants.

## Reproduction in the source workspace

Use fresh working directories and the pinned ordinary and layer-repair
exports. `study.py` requires glslangValidator, SPIRV-Tools and the same
export toolchain as the parent study. The archive build requires the
DroidDeck source export. The optional arm64 path uses the Linux NDK.
No command here connects to a device.

```bash
python3 -B test_ink.py
python3 -B study.py "$FAST" "$LAYER" "$WORK/conservative" --arm conservative
python3 -B study.py "$FAST" "$LAYER" "$WORK/host" --replay "$DD"
python3 -B study.py "$FAST" "$LAYER" "$WORK/arm" --replay "$DD" --ndk "$ANDROID_NDK_HOME"
```

The exact Android binaries are in the original local packet. The rebuild
check reports the real SHA-256 and accepts a difference solely in the
20-byte GNU build ID when all other stripped bytes match. The original
file is never modified. The control is the ordinary export. The new
overlay is built in a separate C++ namespace.

The scene generator requires NumPy, the retained joint study inputs
(`pace267`), and the pinned RW1 worker or its retained outputs. The
source manifest, low-resolution pixels, labels, post-motion coverage,
reconstructed frames, cropped targets and compressed packet are checked.
The worker needs the same llvmpipe environment as the original run.
Use the workstation slot wrapper for sustained parallel builds and runs.

```bash
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
export VK_ICD_FILENAMES="$VK_DRIVER_FILES" LP_NUM_THREADS="${THOR_JOBS:-1}"
python3 -B clips.py "$PACE267" "$WORK/inputs" --worker "$RW1"
for height in 720 1080; do
    (cd "$WORK/inputs" && "$WORK/host/replay/fg-$height" > "host-fg-$height.csv")
done
python3 -B score.py "$WORK/inputs" --host
python3 -B score.py "$CAPTURE"
python3 -B controls.py "$HOST_MATRICES" "$EXPERIMENTS" "$ORDINARY_RECEIPTS"
```

Run with alternate route and smoke variables unset for the four-pass
check. For a retained run replace the worker argument with
`--retained "$LAYERS"`. The host output hashes include timing fields.
Compare the `measurements` digests for identity. The hardware scoring
step consumes the owner-run CSVs, their per-run JSON and the exact
`SHA256SUMS`. The final command summarizes the wider retained screening
matrices, including the counterfactual labels and rejected HUD variants.
The private images, binaries and timing logs stay outside this directory.
