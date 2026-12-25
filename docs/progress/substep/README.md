# Mode 70 midpoint sampling

[**Download the offline viewer**](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/download/mode-70-substep/Neuron-Substep-70.html) · [How it works](../../algorithm.md#mode-70-midpoint-sampling) · [Replay commands](../../../examples/clip_quality.md#comparing-modes-69-and-70)

Mode 70 adjusts local samples when generating a single halfway image. On the 120 fps F1 recording, it reduced the error on **367 of 384** midpoints where the picture changed regularly every frame. In OpenMW, the two modes usually produced identical output. Most of the OpenMW gain came from a single frame. In F1 sections where the source changed every third picture, the new filter increased error on 141 of 264 midpoints when given every picture.

## OpenMW at 720p

| Mode 69 | Mode 70 | Real frame 11 |
|---|---|---|
| ![Retrace in 69](retrace-11-before.png) | ![Retrace in 70](retrace-11-after.png) | ![Retrace reference](retrace-11-ref.png) |

Start with **Retrace · 11**. In the change map, mint means lower absolute RGB error and orange means higher error. The full-frame mean dropped from 1.64521 to 1.63075. Across that frame 91 severe misses disappeared and 47 appeared. Within the selected region the counts go the other way. Five disappeared and 26 appeared. Choose **Largest loss** and **Show error ×4** to see where.

| Frame | Full-frame RGB MAE, 69 → 70 | Changed pixels | Observation |
|---|---|---:|---|
| Retrace 11 | 1.64521 → 1.63075 | 144,160 | Largest improvement |
| Heel 17 | 8.92678 → 8.92904 | 962 | Largest regression |
| Heel 7 | 8.62427 → 8.62479 | 903 | Six severe misses fixed, six introduced |
| Heel 9 | 7.13871 → 7.13857 | 378 | Small gain with no change in severe misses |
| Orbit 7 | 2.57458 → 2.57458 | 0 | Unchanged control |

[All 121 comparisons](pairs.csv) use the [same 11 routes](../changes/README.md#renderer-and-reproduction). Error fell on three midpoints and rose on four. The other 114 matched. Mean absolute RGB error fell from 3.1010824 to 3.1009863 out of 255. Of the 148,593 pixels that changed, 80,906 got closer to the reference, 63,532 got farther away and 4,155 tied. A severe miss means that at least one channel was off by 64 or more.

The viewer shows 480 × 272 regions selected by the [same procedure](../changes/README.md#viewer-regions) as the earlier comparison. Its table measures that region only. The three close-ups show the same 96 × 96 square. Frame numbers start at zero. The real frame between the two inputs is used only for scoring.

## F1 at 120 fps

[Phase totals and output hashes](f1.csv) · [Cadence analysis](../reference/README.md) · [Paired score checker](../../../examples/clip_substep.py)

Each row compares both modes on the same hidden targets. **Better** and **worse** count frames by mean absolute RGB error out of 255. **Severe** counts pixels. The first row contains the next three groups. The other rows use separate sampling schedules.

| Schedule | Targets | Changed | Better | Worse | MAE 69 | MAE 70 | Severe 69 | Severe 70 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| ×2, every input picture | 792 | 651 | 421 | 230 | 4.28046 | 4.24285 | 7975011 | 7937202 |
| ×2, regular changes every picture | 384 | 384 | 367 | 17 | 4.84007 | 4.75094 | 3133012 | 3046559 |
| ×2, three-picture rhythm | 264 | 176 | 35 | 141 | 3.52052 | 3.53074 | 2529237 | 2560287 |
| ×2, quiet, jump or uneven | 144 | 91 | 19 | 72 | 4.18139 | 4.19347 | 2312762 | 2330356 |
| ×2, sample every second picture | 396 | 381 | 270 | 111 | 5.55536 | 5.51424 | 5479945 | 5462217 |
| ×2, sample every third on repeated sections | 88 | 88 | 87 | 1 | 2.85709 | 2.75769 | 340240 | 332308 |
| ×4, all phases | 1188 | 0 | 0 | 0 | 5.40309 | 5.40309 | 16060065 | 16060065 |

The three-picture sections illustrate why the input schedule matters. With all source pictures, 35 midpoints improved, 141 regressed and 88 matched. Taking every third source picture gave 87 improvements and one regression. This second test changes both the endpoints and the set of targets. It cannot establish that dropping frames during playback improves quality.

These 33 windows use the original 20-second spacing and start with empty history. The scorer checked all 2,464 mode 69 targets against the earlier results. It compared mode 70 at the same timestamps with the same controls. All 1,188 ×4 output hashes matched, including the halfway phase inside the three-output group. The full recording and decoded frames are excluded. The additional 10-second schedule is available for separate experiments and contributes no rows to these totals.

## Build and limits

* **Desktop** — [Standalone a2a99672](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/a2a996729ec12bd72c51da89207373ba199ad596), Linux x86-64, Clang 18.1.3, `-std=c++17 -march=native -ffp-contract=on -O3 -Wall -Wextra -Werror -pthread -DRESIDENT_HEIGHT=720`. Executable SHA-256 `b32c16c5f9310b2fe81f574112015659278e331d95c1212bcb1c5fc5874efa5b`. The replay sends only endpoints to synthesis, without source timing. [OpenMW hashes and scores](measurements.json) include both modes and the held-back references.
* **Regression tests** — [Host checks](../../../check.sh) cover 720p and 1080p. The new filter passed AddressSanitizer and UndefinedBehaviorSanitizer at both heights. Mode 70 kept mode 69 motion records in all 48 shared-motion cases. A separate short timed sequence preserved ×3 and ×4 output. These tests do not measure frame time in a game.
* **Other material** — The original research build `e549731e` reported a regression on repeating ground textures in a native 1080p SuperTux test. That sequence was outside this standalone replay. The simulator also showed added work. These two observations are separate from the tables above.
* **Android and Hexagon** — The Android client checks and the v73 worker and owner builds passed at both heights. [Times on the Thor](../../../integration/droiddeck-dev/zerosr/measurements/COST.md#neuron-by-size-multiplier-and-setting) were taken later. There is no power result for mode 70. Use matching client and worker builds and select 70 explicitly.

Rebuild the viewer with Python 3.11+, NumPy and Pillow. From the repository root, run `python -B docs/progress/substep/pack.py Neuron-Substep-70.html` with a new filename. The [packer](../midpoint_viewer.py) verifies the PNGs, recomputes the region scores and checks the jump locations before embedding the images.
