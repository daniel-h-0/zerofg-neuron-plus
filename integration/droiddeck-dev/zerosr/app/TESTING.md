# Compare two gameplay settings

Start with the [phone checks](phone/README.md) or the
[Lab installer guide](lab/README.md). Use the Zero 13 test
pre-release. Zero 12 has the same image on an older DroidDeck, but its Lab can lose its effect while the device is idle. Zero 11 has the same image, but DroidDeck takes 6 to 8.5 minutes to list the library again. Zero 10 has the same image, but DroidDeck's own background work takes more of the game's cores. Zero 09 has the same image and speed, but its Lab can turn itself off. Zero 08 has the same image, but Neuron+ falls behind in fast camera turns. Zero 07 has the same image on an older DroidDeck. Zero 06 jitters fewer games. Zero 05 also keeps less detail
in motion. Zero 04 and Zero 03 predate the temporal accumulator, so report which version and ID your build shows. Run a game you already know performs
consistently. Choose a GPU profile if the NPU is unavailable.

The Neuron+ checks warm up eight times, then verify six midpoints.
Earlier reports count 13 routine refills of the previous frame at 720p.
The 1080p checks process bands, so the same counter reads zero.
Both results are normal.

## Set up a repeatable scene

1. Try 1280×720 input, 1920×1080 output and 120 Hz. Keep both game and
   compositor drivers fixed. On an Adreno 740, DroidDeck's `DD-Turnip_v1.8.0`
   as released can hang a full GPU. Turn off extra frame limiters, dynamic
   resolution and in-game upscaling for this comparison.
2. Before launch, open **Steam → Zero Lab → Frames → Vulkan layer**.
   Choose **Preload** to switch jitter and caps during play. **As needed**
   loads the layer only if launch settings request jitter or a cap.
   **Omit** keeps it out of the next launch. Restart the game to add or
   remove the layer.
3. During play, open **Frame generation → Zero Lab**. When available,
   select **This game** or **Desktop** to override **General**. Choose
   **Use general settings** to remove that override.
4. Select a preset, make the edits below, then use **Profiles → Save A**.
   Configure the other side and choose **Save B**. These slots are shared
   across games. **Apply A** and **Apply B** write to the selected scope.

## Change one setting

| Compare | A | B |
|---|---|---|
| GPU generation | Lite + GPU with **Frames → Engine → Off** | Lite + GPU |
| GPU and NPU generation | Lite + GPU | **More pairs → Lite + N+** |
| Jitter | Grid Lite only | Same with **Image → Jitter pattern → RGSS 4** |
| Paired queue wait | 60 → 120 | Same with **Frames → Max wait for compositor submission → Off** |

Use the last row only after a successful paired check. **60 → 120**
requests ×2 generation, buffers one source frame and allows up to 25 ms
for compositor submission. A target rate is not a guarantee. For a slower
game try **40 → 80** or **30 → 60**. Grid Lite with jitter and generation
at exactly a 60 fps cap has its own [pacing policy](README.md#frame-pacing).

## Measure and report

1. Apply A and wait for the scene to settle. In **Checks**, look for the
   expected input size and Vulkan layer activity if testing jitter or a cap.
   A game can keep its own resolution when the desktop changes. If Checks
   reports a mismatch, set the game to the indicated input dimensions.
2. Tap **Measure 15 seconds**, close the menu and play. Sampling starts
   after five seconds. Hold still briefly, then pan across thin edges,
   small text and the HUD. Avoid changing settings or opening menus.
3. Repeat with B in the same scene. Reopen **Checks** to compare **Latest**
   and **Previous**. Look for flicker, doubled edges or slower response.
   Check correction coverage, **Jitter history** and generated frames.
   Counters cover different intervals and stop before display scanout.
4. Use **Copy test report**. Add the game, input and output dimensions,
   refresh rate, both driver versions and one observation. If the game
   exited, include the last setting changed. Omit saves and full logs.

**Profiles → DroidDeck** returns control to the usual renderer.
**Zero off** also suppresses DroidDeck generation. To test with the layer
absent, choose **Omit** after the preset and restart the game.

## Audit a captured counter window

For a lab trace with one `START`, `METRIC` lines and one `END`, run
`python3 ../suite/gameplay.py --counters run.log` from this directory.
The first clock in each boundary line is boot time in microseconds.
Metric timestamps use milliseconds. The reader drops the opening SR
and Neuron+ batches, whose start times are unknown. It keeps a compositor
batch only if its whole interval fits. Duplicate polls count once.

The result separates SR corrections and temporal lock (S2/S3), worker
jobs (N2/N3) and compositor groups (P2). N3 records the actual frame
size, fit method and picture rectangle. A saved setting alone cannot
establish that a frame was fitted.

Current P2 adds a group after submission of the real frame and all
surviving extras. The [Skyrim runs](../measurements/SKYRIM.md#method-and-evidence)
used an earlier counter that could record slots before the real frame
was submitted. Check the source revision when comparing logs. Neither
counter measures presentation on the panel.

Omit `--counters` for a
[Pathogenic display trace](../measurements/PATHOGENIC.md). For comparisons based on
source and compositor counters, see [Skyrim](../measurements/SKYRIM.md).

## Historical builds

The original Zero 01 test used DroidDeck `c83d4bc` and v73 workers.
Its **Status**, **Load A / Load B** and **Paired 60** labels are obsolete.
Use the [current phone guide](phone/README.md) for install and update steps.
