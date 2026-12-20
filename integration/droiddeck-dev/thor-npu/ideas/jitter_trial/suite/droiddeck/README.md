# DroidDeck Zero

Choose one private Android host. Both use the same **Zero Lab** controls.

| Host | Start here |
|---|---|
| **DroidDeck Zero** · separate app, no root | [Phone installation and checks](phone/README.md). Zero 03 is the private release. Zero 04 is a development candidate. |
| **Zero Lab 02** · overlay for regular DroidDeck | [Lab installer and recovery](lab/README.md). Requires root and an exact match to a supported DroidDeck 0.8.0085 APK. Keeps the existing library. |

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

### Combining the processors

| Reconstruction | Frames off | ZeroFG GPU | Neuron+ |
|---|---|---|---|
| Off | Zero off | ZeroFG GPU only | Neuron+ only |
| Reconstruct | Select Reconstruct and Off | Select Reconstruct and ZeroFG GPU | Reconstruct + N+ |
| Grid Lite | Grid Lite only | Lite + GPU | Lite + N+ |
| Grid Full | Select Full under Image | Select Full and ZeroFG GPU | Select Full and Neuron+ |
| NPU SR | NPU SR only | NPU SR + GPU | NPU pair |

The named profiles are starting points. Select **Image → Reconstruction**
and **Frames → Engine** independently to keep your other settings.
**DroidDeck** delegates generation to the regular menu. Its queued or
LSFG NPU path can omit NPU SR correction. For NPU SR use one of the
three explicit choices in the table.

If NPU access is unavailable, Zero suspends the entire saved NPU profile,
including any GPU half. A missed Neuron+ job leaves the real frame on
screen. Zero never switches motion estimation to the GPU automatically.

### Render size and Neuron+ fitting

Set the render size separately in **Follow** or **Game resolution**.
Use **75%** or **Custom %** (12.50–99.99%). Each dimension rounds to
the nearest pixel and then drops an odd pixel. Game resolution has a
320×240 minimum. At 75%, a 1920×1080 panel gives 1440×810 and a
2048×1152 panel gives 1536×864. Verify the actual input in **Checks**.
A game may keep its old resolution after a desktop change.

A near-native percentage can round to native size. NPU detail needs
at least one growing axis and no shrinking axis, a source of at least
64 pixels per side and output sides up to 4096. At 960×540 or 1280×720
to 1920×1080, Hexagon produces the correction directly. For other
supported ratios it extracts Lite features at the original size and
the GPU reconstructs the output. GPU Grid offers both Lite and Full.

Neuron+ takes 1280×720 or 1920×1080 RGBA8 directly. For other output
sizes Zero 04 defaults to **Real frames only**. If the generator cannot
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
- **Four-step jitter history** tracks temporal lock. The optional **Detail**
  filter has its own counter. Neither measures Grid coverage.
- **Submitted fps** includes generated frames. The panel can skip or
  repeat them. Each counter covers its own intervals.

Paired scheduling needs a supported canvas and a ready generation queue.
A worker still opening or a failed queue can leave only base reconstruction.
A rejected size uses the separate real-frame path. See
[scheduling](../SCHEDULING.md) and [worker sharing](../PAIR.md).

## Frame pacing

A loaded Vulkan layer applies the cap and submission waits.
[ZeroSettings.kt](core/ZeroSettings.kt) derives the effective settings
on each write. The copied report shows saved choices.

| Active settings | Layer behavior |
|---|---|
| Paired NPU with jitter | **Max wait for compositor submission** sets `queue_us`. The value is a ceiling. |
| Grid Lite with jitter, ZeroFG GPU or Neuron+ and exactly 60 fps | `queue_us=25000` and `queue_next=2` move the previous receipt check and cap to the next present. |
| Zero 04 Grid Lite, RGSS 4, phase delay 0, Neuron+ ×3, 40 fps | **Frame pacing at 40 fps (experimental)** offers Off (default), Fixed and Adaptive. Both enabled modes request a post-present receipt with a 25 ms deadline including present time. |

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

After an Adaptive timeout, the newest jitter offset can belong to the
next frame. At 720p → 1080p with the Standard filter, Zero now checks
which buffer the compositor drew. An ambiguous match uses spatial
reconstruction and sends no receipt. See [delayed frames](../PACING.md#delayed-frames).

### Skyrim measurements

These private Thor diagnostics cover a single Skyrim SE outdoor orbit,
720p → 1080p at 40 fps, in 30-second windows. Fence times measure
compositor entry to output completion. They exclude scanout and any
extra wait inside the game. Compare settings within each build only.

| Build and timing policy | Windows | Groups/s | Fence median / p95 (ms) | Over 60 ms | Submit gaps over 33⅓ ms |
|---|---:|---:|---:|---:|---:|
| t78 game cap alone | 4 | 40.00 | 28.26 / 68.09 | — | — |
| t78 receipt wait | 4 | 39.86 | 29.20 / 43.38 | — | — |
| t80 Fixed | 5 | 39.80 | 25.82 / 64.16 | 348 of 5,972 | 64 |
| t80 Adaptive | 5 | 39.11 | 33.52 / 44.06 | 0 of 5,869 | 12 |
| t82 Fixed | 5 | 39.89 | 28.53 / 65.30 | 344 of 5,987 | 52 |
| t82 Adaptive | 8 | 38.98 | 35.72 / 44.68 | 0 of 9,359 | 13 |
| t82 trial at 10 ms | 8 | 39.16 | 33.68 / 44.31 | 0 of 9,401 | 29 |

Adaptive reduced the longest waits at the cost of median time and
throughput. t78 and t80 used diagnostic settings. t82 used app-written
settings, the integrated layer and compositor, Zero 03 workers and no
GPU timestamp commands. The 10 ms trial had three submit gaps over
60 ms in one window. The threshold remains 9 ms. See the
[trace patch and scorer](../PACING.md).

Separately, two 30-second Thor Skyrim orbits at 1440×810 → 1920×1080
with **Lite + N+ 30 → 120** held temporal lock. The compositor delivered
5,402 of 5,403 requested extra frames. Panel presentation was unmeasured.

### Skyrim at 75% input

For a 120 Hz target, start with **30 → 120** or **Lite + N+ 30 → 120**
if the game can hold 30 fps. On Thor, both submitted 119.98–120.01 fps
with Grid detail on every measured SR frame. The compositor reports
submissions. Panel delivery and input latency were unmeasured.

| 30 fps, RGSS 4, Neuron+ ×4 | Real frames | Generated | Temporal lock |
|---|---:|---:|---:|
| NPU SR + Neuron+ | 2,261 | 6,783 | 2,274 / 2,275 |
| Grid Lite + Neuron+ | 2,257 | 6,771 | 2,258 / 2,258 |

Each row combines three 25-second windows. The last four used
NPU, Lite, Lite, NPU. Temporal lock counts SR frames aligned to the
jitter sequence. SR and submission counters sample separate intervals.

With ZeroFG GPU, both scalers held lock at 30 ×2 and ×3 (60 and 90
submissions/s). At ×4, Lite reached 111.66 and NPU SR 113.77 in one
window each. At 40 ×3, the NPU pair used Grid detail on only 33–51%
of SR frames across two windows. A 60 fps cap yielded about 40 real
frames/s, so this run cannot validate 60 → 120.

These are selected results from 46 windows in one outdoor Skyrim SE
orbit on 20 December 2026 (t89). The private Lab overlay used
`zerofg-neuron-plus` build `5fcb27e`, 1440×810 → 1920×1080 and game
TAA off. The paired rows used Normal scheduling and no queue wait.
The **30 → 120** preset was added later with the same settings.

## Runtime and diagnostics

The standalone launcher and Steam page share the same Zero Lab panel.
The frame generation menu opens it in `GlideDialog` on the host display.

The compositor and worker executables run under the app UID. They use
private socket pairs. Closing a client ends its worker. Neither host
activates the DSP or launches a root shell during gameplay.

- The [GPU check](gpu/README.md) and [NPU checks](phone/README.md#zero-04-independent-checks)
  use synthetic patterns. The private NPU probe takes `720 3 2 6 70`
  for the pair. Zero 04 also accepts `--sr`, `--features`, `--neuron 720` and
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
  documented in `jitter_trial/README.md` in the source tree.

## Private build inputs

For the Zero 04 candidate use DroidDeck 0.8.0085 at `8283f43`. Keep SDK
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
   stubs, and [both quantized SR plans](../HTP.md#build-both-contexts).
   Set `NEURON` to that engine source,
   `RPC` to its FastRPC helpers and `MODEL` to `selftest_model.cpp`.
3. Set `V73` to an empty directory. Build the v73 contexts with
   `OUT="$V73" bash ../compile_sr.sh v73`.
   Stage those contexts under `PAYLOAD/ctx` and the matching v73 QAIRT
   libraries in `PAYLOAD` as listed in [prepare.py](prepare.py).
   Export `OUT` as a different, fresh directory and run
   `bash phone/compile.sh` for the v81 contexts and workers.
4. Use a new output root `B` under workspace `staging/`. Place the same
   engine's `neuron_fg/libzfn.a` there.
   Run [build_overlay.ps1](../build_overlay.ps1) with `-BaseRevision 8283f43`,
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
  --apk "$B/DroidDeck-Zero-04-arm64.apk"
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
