# DroidDeck Zero

Choose one Android host. Both use the same **Zero Lab** controls.

| Host | Start here |
|---|---|
| **DroidDeck Zero** · separate app, no root | [Phone installation and checks](phone/README.md). [Zero 13](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13) is the latest test pre-release ([Zero 12](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-12), [Zero 11](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-11), [Zero 10](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-10), [Zero 09](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-09), [Zero 08](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-08), [Zero 07](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-07), [Zero 06](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-06), [Zero 05](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-05), [Zero 04](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-04) and [Zero 03](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03) remain archived). |
| **Zero Lab 02** · overlay for regular DroidDeck | [Lab installer and recovery](lab/README.md). Included in [Zero 13](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13) as `Zero-Lab-02-cc7a51d.zip`. Requires root and an exact match to the DroidDeck preview `cc7a51d` (0.9.0). Keeps the existing library. |

Since Zero 05 one [jitter-aware accumulator](../TEMPORAL.md) replaces the four-phase resolve
and TSR of the earlier releases. Zero 06 keeps more detail in motion, and Zero 07 jitters many more games. Zero 08 is Zero 07 on a newer
DroidDeck. In Zero 09 Neuron+ keeps up in fast camera turns. In Zero 10 the Lab
no longer turns itself off. In Zero 11 DroidDeck's own background work takes less of
the game's cores, and in Zero 12 its repeated library search is much faster again.
Zero 13 is for a newer DroidDeck, and its Lab stays in effect after Android has compiled DroidDeck while idle.
A Lab ZIP fits one DroidDeck build: that of Zero 13 is for `cc7a51d`, those of Zero 08 to 12 are for `2943af0`, those of Zero 05 to 07 for `0525a46`,
Zero 04's for `8283f43`.

Use the [gameplay comparison](TESTING.md) to evaluate image quality and
frame delivery. For menu changes, use the [frontend rebuild guide](frontend/frontend.md)
with a matching export. The [full build](#private-build-inputs) requires
additional native sources, SDKs and private signing material.

## Development profiles

In **Profiles**, presets reset engine tuning. They preserve the selected
Vulkan layer and logging options except **DroidDeck** and **Zero off**,
which reset both. A and B are shared across games. A session can override
**General** for **This game** or **Desktop**.

- **Lite + GPU** combines Grid Lite upscaling with ZeroFG GPU ×2.
  **Grid Lite only** disables generation and jitter. To compare temporal
  reconstruction, choose **Image → Jitter pattern → RGSS 4**.
- **NPU pair** combines NPU super-resolution (SR) with Neuron+ ×2.
  It allows a 25 ms submission wait. **60 → 120** adds a 60 fps cap.
  **40 → 80** and **30 → 60** cap source frames without waiting.
  **Uncapped** removes both the cap and the wait.
- For a 120 Hz panel, try **30 → 120** in **NPU upscaling and generation**
  or **Lite + N+ 30 → 120** in **Other profiles**. Both request a 30 fps
  source, RGSS 4 and Neuron+ ×4 without a queue wait. The former runs
  NPU SR, the latter Grid Lite on the GPU. The Vulkan layer supplies the
  cap and jitter. Choose **Frames → Vulkan layer → As needed** or
  **Preload** before launching. Compare the readings in **Checks** with
  the [Skyrim example](#skyrim-at-75-input).
- **NPU SR only**, **Neuron+ only** and **ZeroFG GPU only** isolate one
  stage. **More pairs** offers **Reconstruct + N+**, **Lite + N+** and
  **NPU SR + GPU**.
- On frames the accumulator resolves, **Image**'s **Filter**, **Edge weighting**, static
  and motion thresholds and camera gate do nothing. **Phase delay in frames**
  still acts. Any value but 0 turns off the probe's own search for that lag.
  **Detail** still turns off Adaptive [pacing](#frame-pacing)'s frame matching.

The phone build includes two copies of the layer. Android Wine uses
the Bionic build. For a Proton launch inside Linux the guest script
selects the glibc build for that run, leaving Steam’s tool choice alone.
Enabling the layer in the menu requests jitter. A lock during play
confirms the compositor is receiving the phase signal.

### Combining the processors

| Reconstruction | Frames off | ZeroFG GPU | Neuron+ |
|---|---|---|---|
| Off | Zero off | ZeroFG GPU only | Neuron+ only |
| Reconstruct | Select Reconstruct and Off | Select Reconstruct and ZeroFG GPU | Reconstruct + N+ |
| ZeroSR GPU | ZeroSR GPU | Select ZeroSR GPU and ZeroFG GPU | Select ZeroSR GPU and Neuron+ |
| ZeroSR NPU | ZeroSR NPU | Uses the Grid route below | **NPU model with Neuron+ → ZeroSR (trial)** |
| Grid Lite | Grid Lite only | Lite + GPU | Lite + N+ |
| Grid Full | Select Full under Image | Select Full and ZeroFG GPU | Select Full and Neuron+ |
| NPU SR | NPU Grid + jitter | NPU SR + GPU | NPU pair |

The named profiles are starting points. Select **Image → Reconstruction**
and **Frames → Engine** independently to keep your other settings.
**DroidDeck** delegates generation to the regular menu. Its queued or
LSFG NPU path can omit NPU SR correction. For NPU SR use an explicit
choice in the table.

If NPU access is unavailable, Zero suspends the entire saved NPU profile,
including any GPU half. A missed Neuron+ job leaves the real frame on
screen. Zero never switches motion estimation to the GPU automatically.

### Render size and Neuron+ fitting

Choose one percentage for the size you want to change.

- **Session resolution** determines the output Zero sees. **Follow screen**
  tracks the window. Choosing **75%** here reduces the session itself.
- **Game resolution** is available with **Start without Steam**. It uses
  the session output as its base. With **Follow screen** the base is the whole
  window, whatever percentage the session has. To upscale from 75% to the full panel,
  set the session to **Match screen**, then choose **75%** for the game.
  To render at the session resolution, choose **Session output** instead.

At 75%, a 1920×1080 session requests 1440×810. A 2048×1152 session
requests 1536×864. With *both* controls at 75% on that second panel, session
and game are both 1536×864, and nothing is left to upscale. (Up to Zero 07 the
game got 1152×648. DroidDeck changed what a game's percentage counts from.)

**Custom %** accepts 12.50–99.99%. Both dimensions round to the nearest
pixel, then down to an even size. Game resolution has a 320×240 minimum.
The ≈ labels estimate the next launch. Rotation, window changes or the
game's saved settings can change the result. Verify both sizes in **Checks**.

A near-native percentage can round to native size. NPU detail needs
at least one growing axis and no shrinking axis, a source of at least
64 pixels per side and output sides up to 4096. **ZeroSR NPU** uses
one network for all supported ratios. The **Grid** NPU path uses a
different set of networks. At
960×540 or 1280×720 to 1920×1080 it produces the correction directly.
For other supported ratios it extracts Lite features at the original
size and the GPU reconstructs the output. GPU Grid offers both Lite and Full.

Neuron+ takes 1280×720 or 1920×1080 RGBA8 directly. For other output
sizes Zero defaults to **Real frames only**. If the generator cannot
use that size, a supported NPU scaler can still correct real frames.
For example, at 1536×864 → 2048×1152 the scaler uses the original input
and the generator needs fitting. To enable it, choose
**Frames → Other output sizes → Fit to NPU** with Neuron+ selected.
The GPU pads or scales a copy for generation, preserves aspect ratio
and returns generated frames to the requested dimensions. Grid still
processes the original scene. Scaling can soften detail. Unsupported
inputs stay real. Presets reset this option. Check the reported input size,
padding or scale, and worker size before comparing runs.

### NPU scheduling

For continuous NPU scaling with Neuron+, choose **NPU pair**, then
**Image → NPU model with Neuron+ → ZeroSR (trial)**. This choice is
independent of the NPU model used with generation off. It is available
with **Normal** and **Early start**. Switching to **Current frame** or
**Parallel** uses Grid and keeps the trial selection for when you switch
back. Applying a preset clears the trial. Existing profiles stay on Grid
with Neuron+ until you select the trial. Allow time for the NPU graph to
load on the first frame and after a size change.

The 12 ms wait in **Image** applies to NPU SR without Neuron+.
For NPU SR with Neuron+, use **Frames → Processor options → NPU frame timing**.
The default, **Normal**, buffers one source frame. **Early start** begins SR
sooner with the same buffer. **Current frame** removes that buffer and
waits up to 6.2 ms for detail. A miss leaves the base image. **Parallel**
overlaps work on the current frame and uses Current frame when unsupported.
The last two are experimental. While playing, open **Checks**.

- **Correction applied** counts frames that used Grid. Check this first.
  A late or skipped correction leaves the base image.
- **Current source** and **Parallel** count how often those paths ran.
  Both can reach 100% even with no corrections. If most frames on the
  current-source path lack corrections, compare with **Normal**.
- **Jitter history** counts frames that got temporal reconstruction. Builds
  before 22 December 2026 call it **Four-step jitter history**. The **Detail** counter belongs to the older
  filter and can count while the accumulator ignores it. Neither measures Grid
  coverage.
- **Groups/s** counts complete groups submitted by the compositor. Each
  has one real frame and any extras. **Submitted fps** counts the frames
  in those groups. A group with no extras still counts. Neither measure
  tells you how many distinct frames reached the panel. Each counter
  covers its own intervals.

Paired scheduling needs a supported canvas and a ready generation queue.
A worker still opening or a failed queue can leave only base reconstruction.
A rejected size uses the separate real-frame path. See
[scheduling](../measurements/SCHEDULING.md) and [worker sharing](../measurements/PAIR.md).

## Frame pacing

A loaded Vulkan layer applies the cap and submission waits.
[ZeroSettings.kt](core/ZeroSettings.kt) derives the effective settings
on each write. The copied report shows saved choices.

| Active settings | Layer behavior |
|---|---|
| Paired NPU with jitter | **Max wait for compositor submission** sets `queue_us`. The value is a ceiling. |
| Grid Lite with jitter, ZeroFG GPU or Neuron+ and exactly 60 fps | `queue_us=25000` and `queue_next=2` move the previous receipt check and cap to the next present. |
| Grid Lite, RGSS 4, phase delay 0, Neuron+ ×3, 40 fps | **Frame pacing at 40 fps (experimental)** offers Off (default), Fixed and Adaptive. Both enabled modes request a post-present receipt with a 25 ms deadline including present time. |

On entering the 60 fps policy, the layer spaces four publications 25 ms
apart to clear the backlog. Measurements used RGSS 4 and ×2. The same
policy applies at ×3, ×4 and Grid 2 × 2. Older layers ignore `queue_next` and wait after
present. Both versions need a compositor that supplies Lite receipts.

At 40 fps, Fixed sets `lite_pacing=1`. Adaptive sets `lite_pacing=adaptive`
and adds `queue_feedback=1`. Both preserve the cap on a missed receipt.
For locked 720p → 1080p reconstruction, a fresh worker input fence time
above 9 ms can extend one source period by a quarter of the excess, up to
1.25 ms. Other sizes retain Fixed behavior. Changing route suspends this
option. A preset clears it. Save with Off for older profile readers.

At 720p → 1080p with Standard, Adaptive checks which frame the compositor
drew. If Zero cannot match the frame to a jitter offset, it uses spatial
reconstruction and sends no receipt. This can persist after startup or a
mode change. If **Checks** shows “Waiting for a matching game frame” and
jitter history stays at zero, switch to **Fixed**. See
[delayed frames](../measurements/PACING.md#delayed-frames).

### Skyrim at 75% input

Try **30 → 120** or **Lite + N+ 30 → 120** if the game can sustain
30 fps. With TAA off at 1440×810 → 1920×1080 on Thor, both held
four-step history and applied Grid correction on over 99% of measured
frames (measured before the accumulator). The compositor counted about 120
output slots per second. The panel, unique frames and input latency were
unmeasured.

For [other routes and frame rates](../measurements/SKYRIM.md), compare lock,
correction coverage and throughput together. See also the
[earlier pacing comparisons](../measurements/PACING.md#earlier-skyrim-timing-comparisons).

## Runtime and diagnostics

The standalone launcher and Steam page share the same Zero Lab panel.
The frame generation menu opens it in `GlideDialog` on the host display.

The compositor and worker executables run under the app UID. They use
private socket pairs. Closing a client ends its worker. Neither host
activates the DSP or launches a root shell during gameplay.

- The [GPU check](gpu/README.md) and [NPU checks](phone/README.md#individual-checks)
  use synthetic patterns. The private NPU probe takes `720 3 2 6 70`
  for the pair. Zero 04 and newer also accept `--sr`, `--features`, `--neuron 720` and
  `--neuron 1080`. Each check stages only the requested worker assets.
  Its children exit if the probe dies. The app removes the temporary
  report after parsing and keeps a bounded verdict in memory.
- SR checks request fixed startup tags only from their own SR child.
  **Last SR step** reports a recognized tag when a failure occurs before
  layout verification. Older workers may omit it.
- [ZeroStorage.kt](android/ZeroStorage.kt) publishes compositor and layer
  files by separate atomic renames. The layer polls every 500 ms. The
  launch environment preserves other layer names and removes stale Zero
  entries from the launch copy. Per-game overrides or a different Vulkan
  loader can prevent injection.
- **Frames → Log layer counters from the next game start** writes
  `jitter-trial.log` to `files/jitter-trial` or `files/zero-lab-02`
  in the host's private data. Five-second intervals show draws and shifted
  draws. A positive `queue_us` adds queue counters. The log can span
  launches. With logging enabled a new environment publication removes
  logs larger than 1 MiB.
- [ZeroSummary.kt](core/ZeroSummary.kt) explains missing jitter history
  using the layer's `layer.state`, phase ledger and compositor's `hold.live`.
  A process can report setup trouble before presenting a frame. Helper
  processes also write records. The reader uses process identity to match
  records and leaves IDs out of reports. The layer formats are
  documented in [SETTINGS.md](../SETTINGS.md#why-the-temporal-part-is-not-running).

## Private build inputs

This source builds Zero 13 for DroidDeck 0.9.0 at `cc7a51d`. The report ID in the
app's footer tells two builds of the same version apart. To rebuild a release, use
its own source ZIP. Keep SDK
files, keys and binaries outside version control. Use disposable Linux
directories. Export the named paths as absolute paths and run commands
from this directory.

1. Prepare the [frontend toolchain](frontend/frontend.md#inputs), Android
   NDK `28.2.13676358`, PowerShell 7, CMake, Hexagon SDK 6.4.0.2 and
   QAIRT 2.52.0.261104.
   Put Android Build Tools and `apkanalyzer` on `PATH`. Set `HEX` and `SDK`
   to the Hexagon and QAIRT roots. Scope any QAIRT host libraries to the
   Qualcomm tools. Use `QNN_HOST_LIBS` for additional host dependencies.
2. Put the matching publisher APK at `OLD/official.apk` and its exact
   `git archive --format=tar` source at `OLD/pinned.tar`. Extract it to a
   fresh `V/dd`. Verify the publisher digest and signer. Prepare `KIT`
   with the pinned mode 70 Neuron+ owners and v73 workers, their generated
   stubs, and [both quantized SR plans](../measurements/HTP.md#build-both-contexts).
   Set `NEURON` to that engine source,
   `RPC` to its FastRPC helpers and `MODEL` to `selftest_model.cpp`.
3. Set `V73` to an empty directory. Build the v73 contexts with
   `OUT="$V73" bash ../suite/compile_sr.sh v73`.
   Stage those contexts under `PAYLOAD/ctx` and the matching v73 QAIRT
   libraries in `PAYLOAD` as listed in [prepare.py](prepare.py).
   Export `OUT` as a different, fresh directory and run
   `bash phone/compile.sh` for the v81 contexts and workers.
4. Use a new output root `B` under workspace `staging/`. Place the same
   engine's `neuron_fg/libzfn.a` there.
   Run [build_overlay.ps1](../suite/build_overlay.ps1) with `-BaseRevision cc7a51d`,
   `-ZeroLab`, `-OutputRoot` set to `B`, local `-DroidDeck` and `-ZeroFG`
   repositories, and the publisher's `libdroiddeckwayland.so` (`-Reference`)
   and `libc++_shared.so` (`-Runtime`) for ABI checks. In the
   private export use `-FromExport`, a directory named `staging` and
   `neuron_fg/inline.h`. Build the [GPU probe](gpu/README.md#android-build)
   in `B/gpu`. Run the layer and SR build below once per staging tree.

```sh
python3 -B phone/components.py "$B" --ndk "$ANDROID_HOME/ndk/28.2.13676358" --qairt "$SDK"
```

Set `KEY_STORE` and `KEY_PASSWORD_FILE` for the private signer. Run
`python3 -B phone/build.py`. It signs the standalone APK and
checks the signer, alignment and runtime contents. Keep its receipts beside
the APK. With `DD_REPO` set as in the frontend guide and `FRONTEND` a new
directory, export the paired frontend and run the Kotlin host tests.

```sh
python3 -B export_frontend.py --output "$FRONTEND" --dd-source "$DD_REPO" \
  --apk "$B/DroidDeck-Zero-09-arm64.apk"
bash phone/test_phone.sh
```

For **Zero Lab 02**, build a second native tree at `Z` with
`-DroidDeckLab` in place of `-ZeroLab`. Set `ZERO_APK` to the signed
standalone APK with its matching receipts and `ZERO_SHA256` to its reviewed
digest. For this step set `B` to the directory containing `official.apk`
and `pinned.tar`. Set `DD` to a fresh extraction of that tar and `ZLAB` to
an empty work directory. Run `python3 -B lab/build_lab.py` followed by
`python3 -B lab/bundle.py "$Z"`. The ZIP includes the signed runtime,
metadata, pinned installer and recovery guide.
