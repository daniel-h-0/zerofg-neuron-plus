# Frame cadence in a 120 fps F1 recording

[**Download the offline report**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/reference-v1/Neuron-F1.html) · [Window and phase totals](f1.csv) · [Run the test](../../../examples/clip_quality.md#measuring-a-recording)

Mode 69 beat both endpoint copies and a crossfade on **382 of 384** midpoints in driving views with regular changes on every picture. In sections with a change every third picture it beat all three on **0 of 264**. The difference matters when choosing a recording as a reference for frame generation.

## Two examples

Open the report in a browser. Leave the first task selected and choose a time on the chart. Each bar represents 49 consecutive pictures.

* **0:30** — Mean RGB error was 5.449 for mode 69 and 7.906 for a crossfade. All 24 midpoints improved against all three controls.
* **4:50** — Mode 69 averaged 7.997 and a crossfade averaged 5.520. None of the 24 midpoints beat every control. Select **hide 3 between 0 and 6**. Mode 69 now averages 5.386 against 14.110 and wins all eight comparisons. Spacing the inputs three pictures apart also changes the hidden targets. Keep both scores.

## Results at 1280 × 720

The test covers one 49-picture window centered in each complete 20 seconds of the recording, from 0:10 through 10:50. The [scanner](../../../examples/clip_reference.py) classified windows before scoring. All 16 windows with regular changes on every picture showed driving views. The 11 with a three-picture rhythm included replays and the podium. Four more were uneven, one was quiet and one contained a large jump.

For ×2 at step 1, the renderer sees pictures 0 and 2 and predicts 1. Step 2 uses 0 and 4 to predict 2. Step 3 uses 0 and 6 to predict 3. For ×4 it sees 0 and 4 and predicts 1, 2 and 3. The next pair begins where the last one ends.

| Windows | Factor | Step | Targets | Copy A | Copy B | Blend | Mode 69 | Wins | Severe |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| All 33 | ×2 | 1 | 792 | 5.950 | 5.955 | 5.244 | 4.280 | 384 | 1.093% |
| Every picture | ×2 | 1 | 384 | 8.949 | 8.977 | 7.560 | 4.840 | 382 | 0.885% |
| Every third | ×2 | 1 | 264 | 2.739 | 2.774 | 2.733 | 3.521 | 0 | 1.040% |
| Other six | ×2 | 1 | 144 | 3.839 | 3.726 | 3.669 | 4.181 | 2 | 1.743% |
| Every third | ×2 | 3 | 88 | 8.081 | 8.101 | 6.383 | 2.857 | 75 | 0.420% |
| All 33 | ×2 | 2 | 396 | 8.342 | 8.557 | 7.329 | 5.555 | 259 | 1.502% |
| Every picture | ×2 | 2 | 192 | 11.056 | 11.046 | 9.446 | 6.489 | 192 | 1.547% |
| All 33 | ×4 | 1 | 1,188 | 8.196 | 8.354 | 6.599 | 5.403 | 737 | 1.467% |
| Every picture | ×4 | 1 | 576 | 10.765 | 10.768 | 8.834 | 6.183 | 557 | 1.438% |

Error is the mean absolute difference per RGB channel out of 255. Lower is better. A win requires strictly lower error than copying either endpoint and blending them at the requested fraction. Severe is the percentage of generated pixels where any channel missed by at least 64. Rows overlap. All 396 shared ×2 step-2 and ×4 midpoint outputs had identical hashes. Pictures in a window are correlated.

### Why the rhythm matters

On 170 of the 264 unadjusted three-picture midpoints, the error from copying one endpoint was more than ten times the error from copying the other. No target had that imbalance in the 88 step-3 tests or the 384 driving midpoints. This diagnostic uses the hidden picture and cannot choose a prediction at runtime.

Of the 384 driving midpoints, 329 had [modest motion](../midpoints/README.md) between the endpoints. On those, mode 69 averaged 4.886 and a crossfade averaged 7.781. The renderer beat all three controls on 327.

### Source checks

The 3840 × 2160 HEVC recording stores 80,203 pictures with limited-range BT.709, 8-bit 4:2:0 color. Timestamps advance by exactly 750 ticks at 90,000 ticks per second. The file cannot establish the original game update rate or whether any prior interpolation occurred.

Of 80,202 adjacent pairs, 147 matched on the combined and all three plane checksums. Checksums can collide. On the 320 × 180 reduced luma image, 25,305 pairs changed by less than 0.20 levels on average. Compression, overlays, slow motion and still scenes can contribute. The jump screen flagged 177 transitions. One edit can produce several flags. No adjacent pictures in the sampled windows matched all four checksums.

## Builds and verification

* **Desktop renderer** — [Neuron+ 1273157](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/12731573daa0a1f5fa96e20625c1663b666bd701), scalar mode 69 compiled with Clang 18 on Linux at 720p. It receives only the real endpoints. Camera poses, timestamps and hidden pictures stay outside the renderer. There are no device timing results here.
* **Source audit** — Two native Windows scans with FFmpeg `9ab2a437a1` agreed on all source checksums and change statistics. Linux FFmpeg 6.1.1 had a read failure on a long scan of the mounted file. The scoring pass checked each short seek against the native timestamps and plane checksums before scaling.
* **Reproduction** — The lab used a renderer that also contained an experimental mode. Only its mode 69 results appear here. The standalone renderer reproduced the 33 decoded window hashes and all 2,464 generated image hashes for these 33 windows across the four schedules. These counts include the 396 shared midpoints. The [study table](f1.csv) contains 176 window, schedule and phase combinations. No footage is included.

| SHA-256 | Digest |
|---|---|
| Recording | `21200a5ec34d342e3adea006fc7b9ffd44de89dbe71839f57ae102040dbc6a48` |
| Windows scan | `4dcf0dae60f03c2a795be135b9b96c5dcbb6a01528475009fd8dc5d42bbb4b23` |
| Original lab renderer | `7fae5bee247644721d571bbc8e0152194c95c0f71d7cb86678c06a6f780e8d50` |
| Standalone 720p renderer | `84a73b311fa63cb3deb4e7a18814c04b77066ad8bcf58d4a140c10945800c233` |
| Offline report | `9a6a96c7a88ca0446a6a15db21f9e03118f140ea2c3837af8b9ab0adbff2aad2` |

The lab tools were committed at `e4712a6b` and the measurements at `a7981a4a`. Different FFmpeg versions may produce different scaled pixels. Different NumPy builds can package identical arrays differently. Check the decoded and generated hashes when comparing results across hosts.

## Table fields

`stride` gives the detected cadence, with zero for unclassified windows. `sample_stride` is the scoring step. `quiet` and `same` count quiet transitions and four-checksum matches within each window. `rgba` hashes all 49 scaled RGBA pictures in order. `outputs` hashes the concatenated lowercase SHA-256 hex strings for generated images in chronological order for that row.

For a group of rows, sum absolute errors before dividing by 1280 × 720 × 3 × total targets. Divide severe counts by 1280 × 720 × total targets. `lower` compares with A and the blend. `lower_all` includes B. `near` counts the tenfold imbalance described above. `pause` counts cases where one half of the interval moved less than 0.25 pixels and the other moved more than 0.5 pixels with sufficient tracking support.

To compare a fresh 720p mode 69 run against the table, run `python examples/clip_reference_check.py scores.csv` on the per-target output. The [checker](../../../examples/clip_reference_check.py) verifies sample indices, decoded hashes, ordered output hashes and phase totals. It accepts a different scan or renderer build if the inputs and scores agree.

To rebuild the offline report from the checked table, run `python docs/progress/pack.py --reference Neuron-F1.html` in the repository root with a new output name.
