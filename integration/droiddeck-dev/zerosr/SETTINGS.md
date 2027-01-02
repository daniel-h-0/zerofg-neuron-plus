# Settings and state files

The reference for every key ZeroSR reads and every state file it writes. In the app you don't need any of this:
**Zero Lab** sets the keys through its [profiles](app/README.md#development-profiles). For how the parts work
together, start at the [overview](README.md).

The regular DroidDeck display filter uses `zeroSrSharpness` in percent
(default 0). Zero leaves the learned correction on. An existing saved
value still takes precedence. Other filters retain `upscaleSharpness`.
This preference and the [Zero profiles](app/README.md#development-profiles)
are independent.

| File | Written by | Read by | Holds |
|---|---|---|---|
| `jitter-trial.conf` (`JITTER_TRIAL_CONFIG`) | the app | the game layer | [Layer settings](#layer-settings) |
| `compositor.conf` | the app | the compositor | [Compositor settings](#compositor-settings) |
| `jitter-state.bin`, the phase ledger (`JITTER_TRIAL_SHM`) | the game layer | the compositor | Which shift each frame was drawn with ([`jitter_shm.h`](layer/jitter_shm.h)) |
| `auto-skip.state` | the compositor | the game layer | A game whose picture does not follow the jitter, and [what to try](#which-parts-of-a-frame-are-jittered) |
| `layer.state`, `hold.live` | layer, compositor | the app | [Why the temporal part is not running](#why-the-temporal-part-is-not-running) |

**Defaults on this page are those of the layer and the compositor**, for a key that is missing. The app writes the keys it manages itself, so what you
set there counts. With ZeroSR off in the app, for example, it writes `enable=0` and the layer's `mode=off`. Its exact files for each profile come from
[`ZeroSettings.kt`](app/core/ZeroSettings.kt).

## Layer settings

The layer starts with environment defaults. It checks `JITTER_TRIAL_CONFIG`
at frame boundaries every 500 ms for live overrides.

- `mode=off|viewport|spirv` (`JITTER_TRIAL_MODE`). The standalone
  default is `viewport`. Android uses `spirv` for scene jitter on Adreno 740.
- `arm=0|1` (`JITTER_TRIAL_ARM`, default `0`). Starting with `mode=off`
  and `arm=1` prepares the device for later changes. With both off,
  changing the file alone cannot install hooks in the running game.
- `pattern=off|rgss4|grid2x2` (`JITTER_TRIAL_PATTERN`,
  default `rgss4`). Offsets use sixteenths
  of a pixel. Each axis stays between −7/16 and +7/16.
- `center_on_resize=1` applies only to SPIR-V, `rgss4` and `step_on=present`.
  Zero sets it for the continuous GPU and NPU jitter profiles with frame
  generation off. After the game's Vulkan swapchain changes size, draw the
  first picture at the centre and publish an inactive ledger entry.
  Repeated changes extend this to the longest recent stay, up to seven
  presents. Eight presents at one size reset the next hold to one.
  At low frame rates the compositor's 100 ms timer may expire sooner.
  The layer can still centre those last few samples before jitter resumes.
  The first swapchain and a replacement at the same size start normally.
  Omit the key to keep jitter on through changes of size.
- `reach=wide|classic|ortho` (`JITTER_TRIAL_REACH`, default `wide`): [which parts of a frame are jittered](#which-parts-of-a-frame-are-jittered)
  with `mode=spirv`. The other modes always use the classic rules. So does a file or an environment that sets `skip` or `match_res` and no `reach`.
- `skip=swapchain,ldr,depthonly,fullscreen,small` (`JITTER_TRIAL_SKIP`, default `swapchain,ldr,fullscreen,small`), a classic rule
- `require_depth=1` (`JITTER_TRIAL_REQ_DEPTH`) requires a depth attachment under the classic rules.
  `require_depth_state=1` (`JITTER_TRIAL_REQ_DSTATE`) requires depth testing
  or writing. `w_guard=1` (`JITTER_TRIAL_W_GUARD`) skips vertices with an
  exact `w == 1.0` in SPIR-V mode. Set any of these defaults to 0 to
  disable the corresponding check. The wide rules rely on that vertex check,
  so `w_guard=0` also selects the classic ones. `require_depth_state` works
  only with `mode=viewport`.
- `skip_alpha_test=0|1` (`JITTER_TRIAL_SKIP_ALPHA_TEST`, default `0`) leaves alpha-tested
  pipelines unjittered. `auto_skip_upscale` (default `1`) turns jitter off while the game
  uses DroidDeck's in-game upscaler. The layer reads that from the upscaler's live status
  (`DROIDDECK_UPSCALE_STATUS_FILE`): an upscaler that is loaded, but that the game has not called
  for ten seconds, does not count. `auto_skip_scaled` (default `1`) limits `match_res=auto` to passes at the
  swapchain size, within 4 pixels, under the classic rules.
- `match_res=auto|any|WxH` (`JITTER_TRIAL_RES`, default `auto`)
- `flip_y=auto|0|1` (`JITTER_TRIAL_FLIP_Y`, default `auto`, latched once per frame boundary)
- `step_on=present|submit` (`JITTER_TRIAL_STEP_ON`, default `present`). Use `submit` for headless offscreen tests.
- `pace_fps=<30..120>` (optional game-side present rate cap, off by default, overrides the adaptive rate; e.g. `40` for `paired-40`, `60` for `paired-60`)
- `queue_us=<0..25000>` (Linux/Android, off by default: optional bounded wait for the compositor's receipt, its notice that it has submitted the frame, after present; e.g. `25000` for `paired-adaptive` / `paired-60`)
- `queue_feedback=1` enables Adaptive feedback only with `mode=spirv`, `pattern=rgss4`,
  `step_on=present`, `pace_fps=40`, `queue_us=25000` and no deferred receipt.
  The [Android profile](app/README.md#frame-pacing) has additional eligibility checks.
- `image_tags=1` records the presented image index on an active single swapchain
  with `step_on=present`. The native trial supports image indices 0 through 13.
  Indices 7 through 13 use the high bits of the flags word. The 384-byte
  ledger advertises version 2 while any such slot remains in its eight-entry
  ring. Version 1 readers reject the entire snapshot, including a narrow
  head after a wide slot. A larger index clears the tags and breaks the chain.
  A matching receipt for the previous publication is recorded even when the
  wait is deferred. Timeouts and chain replacement give no such evidence.
  Pair it with `commit_phase=1` below for a strict test.
- `queue_next=2` (optional, SPIR-V without the paired NPU route, with a positive `pace_fps` and `queue_us`; Linux/Android).
  The app sets it for Grid Lite with generated frames at a 60 fps cap:
  the previous present's receipt is awaited and the cap applied on entry to the next present instead of after the current one.
  With exactly `pace_fps=60` and `queue_us=25000`, each entry into this mode first spaces four publications 25 ms apart
  (40 fps) to drain a compositor backlog, then resumes 60 fps. A changed `queue_next`, `pace_fps`, `queue_us`, `mode`, `pattern` or `step_on` counts as a new entry. Rereading
  an unchanged file does not. Once 5 s have passed since the last drain, a new swapchain, or a gap of at least 33.3 ms
  after 120 stable periods, re-arms it. Only the literal value `2` is recognised. Any other value, or no key, keeps the
  post-present receipt and cap. The layer cannot detect a paired route, so leave this key out of paired configs.
- `log_every=<sec>` (`JITTER_TRIAL_LOG_EVERY`, default `5`), `dump=<token>` (dumps one frame's passes/draws; `JITTER_TRIAL_DUMP=1` does it at the start),
  `JITTER_TRIAL_LOG` (log file, else stderr),
  `JITTER_TRIAL_AUTOSKIP` (where `auto-skip.state` is; beside the ledger if not set).

### Which parts of a frame are jittered

A frame is made of many passes: shadow maps, the scene, effects, the page of text over it. Only the scene may move. The layer cannot ask the
game which pass is which, so it has rules, the same for every game.

**Wide rules** (`reach=wide`). The layer moves single vertices and leaves those with `w == 1` alone, so flat pages and full-screen effects stay where
they are in any pass. The rules only have to find the scene:

- A pass needs a depth buffer and the size of the scene. That size is where the draws that test and write depth went in the last frame: the largest size
  with at least a quarter as many of them as the busiest one. It may be the output's shape at a third to four times its size, or a part of the
  output with bars or for one player. Square targets and small copies are no scene. A new size counts after eight frames, one between 0.6 and 1.15 times
  the present one at once, for games that change their resolution as they run.
- Colour format and swapchain do not matter. A game that lights its scene in 8-bit targets, or draws straight into the window, is jittered like any other.
- The shift is measured in pixels of the output. A scene drawn at 70 % of it moves 70 % as many of its own pixels.
- Direct3D 12 games, through vkd3d, and some through DXVK give the driver only a fingerprint of a shader that an earlier run already compiled. The layer
  needs the shader, so it answers that the driver does not know it, and the game sends the shader. Without this such a game moved on its first
  start only. `shaders asked for=` in the log counts them; loading takes a little longer for it.
- vkd3d also splits passes on this kind of GPU: it suspends one and resumes it later. The resumed half counts like the first, because most of the solid draws can be there.
- OpenGL games run through zink, which is Vulkan as well, so the same rules hold for them.
- A game that has drawn nothing with a depth buffer for its first 60 frames gets the jitter in its passes at the output's size. The compositor then waits for a `PASS`
  before it uses the history, also with `verify_jitter=1`.

**Classic rules** (`reach=classic`), those of Zero 06 and before: more than 8 bits of colour or none, a depth buffer, not the swapchain, and
exactly the swapchain's size. Many games light their scene in 8 bits and were not jittered at all, others only in part of their passes.

The compositor's check decides what happens when the picture does not follow. It writes one line for one process and one run of the detection:

| Line in `auto-skip.state` | When | The layer then |
|---|---|---|
| `classic_pid=PID@epoch` | `AUTO-SKIP` under the wide rules. Also when the picture moves twice as far as labelled in fifteen windows: then a picture of the scene was moved once more | goes back to the classic rules, and the check starts again |
| `ortho_pid=PID@epoch` | `DEAD` with 50 or more draws in a frame, three more such windows, and never a `PASS` in this process | also moves vertices with `w == 1` in passes with a depth buffer, because an orthographic camera gives that to every vertex. Only the corners of a full-screen quad or triangle stay (`x` and `y` both at 1 or 3) |
| `skip_pid=PID@epoch` | `AUTO-SKIP` under the classic rules | stops jittering |

[Which games the jitter reaches](measurements/JITTER_REACH.md) has the results from the Thor.

What stays without jitter: a game whose own TAA or upscaler averages the shift away, a purely flat 2D game (also one with a depth buffer), particles drawn without a depth buffer over
a scene that has one, mirrors at another size, and geometry from mesh shaders. With `log_every` the layer logs the scene's size and the draws refused by
each rule, and `dump` names the rule for each pass.

## Compositor settings

The compositor looks at `compositor.conf` four times a second and reads it again when it has changed. The file is in
the app's private data, which only root can read: `files/zero-lab-02/` with Zero Lab in regular DroidDeck, `files/jitter-trial/` in the
DroidDeck Zero app. The app writes it anew when a game starts and whenever a setting changes, so an edit by hand does not last. Keys for ZeroSR, with their defaults:

| Key | Meaning |
|---|---|
| `enable=0\|1` (0) | Off leaves DroidDeck as it is |
| `mode=0..3` (1) | 0 DroidDeck's own scaler, 1 ZeroSR, 2 split screen (left spatial only), 3 the sample count in colours |
| `grid=any\|lite\|full\|npu\|off` (lite) | ZeroSR GPU, Grid Lite or Full on GPU, the selected NPU model, or no neural correction |
| `pipeline_cache=0\|1\|fg` (0) | Private builds only. `1` keeps one shared SR and FG cache on any chosen driver. `fg` caches GPU ZeroFG separately on the tested Adreno 740 system (ID 8, version 2150252597) and Turnip (ID 18, version 109457507) drivers. Other drivers and upscaling bypass the FG-only cache. Each file holds up to 4 MiB of driver data. Leave off for cold tests. |
| `post_motion=0\|1` (0) | Motion detail trial in Image. Requires continuous ZeroSR GPU or NPU, normal Output view, RGSS 4 and default phase verification, delay and direction. It combines four inputs and estimates motion and stationary overlays from the pictures. Costs extra GPU time. Test for lost edges on filtered games. The app omits the key when inactive and retains the saved choice. |
| `npu_knots=0\|1` (0) | With `grid=npu`, 1 requests ZeroSR NPU at every supported ratio. 0 keeps the existing fixed and Grid models. The app has separate choices for scaling alone and for buffered Neuron+ (`paired_knots` in a saved profile). Both write this native key. Current frame and Parallel keep Grid |
| `grid_strength` (1.0) | How much of the network's correction is applied |
| `npu_sync=0\|1` (0) | With `grid=npu` and without Neuron+: 1 waits up to 12 ms for the correction, 0 uses it only if it is there. With Neuron+ the [NPU frame timing](app/README.md#npu-scheduling) decides |
| `temporal=0\|1` (1) | 0 shows the spatial picture only |
| `commit_phase=0\|1` (0) | Native trial. Require a matching visible producer and image tag before using a temporal phase. Keep `phase_lag=0`. A missing or ambiguous match withholds temporal history. |
| `tsr=0\|1` (1) | 1 selects the accumulator. With continuous GPU or NPU corrections it uses the [learned history filter](temporal_bench/TRAINING.md). 0 selects the older four-phase resolve |
| `sharp=0..1` (0.20) | Display sharpening. The [spatial profiles](app/README.md#development-profiles) start at 0 on both processors. They still apply the full correction. With the accumulator, sharpening applies after history |
| `sign=1\|-1` (1), `phase_lag=0..3` (0) | Corrections to the labels, for diagnosis |
| `shm`, `autoskip_file` | Where the phase ledger and the skip file are |
| `sigma_inv`, `static_thresh`, `motion_lo`, `motion_hi`, `cam_lo`, `cam_hi`, `temporal_detail` | Belong to the four-phase resolve. They do not change the accumulator's picture. `temporal_detail` is on if the key is missing or 1, and off for anything else |
| `dump_dir`, `dump_frames`, `dump_burst` | [Recording a game](temporal_bench/README.md#recording-a-game) |

Frame generation reads the same file:

| Key | Meaning |
|---|---|
| `fg=ui\|off\|gpu\|neuron` (ui) | Who makes the frames between: as set in DroidDeck, nobody, ReallyZero, Neuron+ |
| `fg_force_mult=0\|2\|3\|4` (0) | A fixed multiplier. 0 leaves it to DroidDeck. Only with `fg=gpu` or `fg=neuron` |
| `neuron_mode=52..70` (70), `neuron_corner=1..3` (1), `neuron_workers=1..4` (4) | [Mode](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/main/docs/algorithm.md#mode-guide), NPU power level and threads of Neuron+ |
| `neuron_import=auto\|dmabuf\|ahb` (auto) | How the worker's planes reach Vulkan: [whichever import the driver offers](tests/native/README.md#native-android-planes), or only the named one |
| `neuron_blit=0\|1` (0) | Trial [native Neuron+ blits](tests/native/README.md#native-neuron-blits) from the completed output planes. Queued presenter at `5e3228a` only |
| `neuron_exchange=0\|ready\|1` (0) | Trial [native SR target exchange](tests/native/README.md#native-sr-target-exchange) at `5e3228a`. Start in `ready` or `1` to provision compatible images |
| `neuron_fit`, `neuron_fit_canvas`, `neuron_fit_route`, `neuron_fit_check`, `neuron_fit_time` | [Sizes other than 720p and 1080p](tests/native/README.md#neuron-sizes) |

The timing keys `early_fold`, `same_source` and `async_source` belong to the paired NPU path.
[NPU scheduling](measurements/SCHEDULING.md) explains them, and the comment at the top of
[`jitter_sr_hook.h`](compositor/jitter_sr_hook.h) gives their limits and the values of the four-phase keys. Those of the frame generators are read in
[`framegen_neuron.cpp`](compositor/framegen_neuron.cpp).

Two native experiments affect only Current and Parallel. Leave both unset for the
usual schedule. `fold_budget_us` selects 6200 (default), 8300, 10400, 12500 or
14600 microseconds from the original sample through the fold and HTP response.
`fold_priority=1` lets generation wait for a submitted fold to return the DSP or
reach that deadline. At 2 it can also wait for the next fold when consecutive
source timestamps agree with the requested cadence. This forecast starts at
most 3.2 ms early and ends 0.65 ms after the expected arrival. The default (0)
disables both waits. Neither setting interrupts an active DSP call. A higher
correction count can cost presentation time, so measure both before selecting a
schedule.

## Verifying the jitter

The layer labels every frame with the shift it was drawn with. A label can be wrong: the game may smooth the shift away, turn the picture
over, or show an older frame. So the compositor has a **probe**. It compares four frames of a still view, a *window*, and measures the
*gain*: how much of the labelled shift is in the picture, 1 for all of it and 0 for none. These words are in the log:

| Word | What the window showed | What follows |
|---|---|---|
| `PASS` | The picture moves as labelled | After 2, the probe stops |
| `LOW` | It moves less than 0.35 of the shift, because the game's own TAA averages it away | After 15, `AUTO-SKIP`: the layer tries its [classic rules](#which-parts-of-a-frame-are-jittered), and after the next one stops jittering this game |
| `DEAD` | At rest, almost nothing moves with the label | After 4, no history until a later window passes. After 7, the layer tries an [orthographic camera](#which-parts-of-a-frame-are-jittered), once |
| `FLIP-Y` | It moves as labelled sideways and opposite up and down | After 4, the compositor turns the label over |
| `PHASE` | It moves like the label of a neighbouring frame | The compositor shifts the labels to match |

These `compositor.conf` settings control it. *Lock* means that the history may be used.

- `auto_skip_taa=0|1` (default `1`): when the probe finds the game's own TAA damping the jitter (gain
  below `0.35`, fifteen windows at 50 or more draws), write `auto-skip.state` so the layer stops
  jittering that process. With `0` (DroidDeck writes it for any pattern but `rgss4`, or when the user
  turns TAA detection off) a LOW vote counts for nothing: no file and no hold.
  Since Zero 04 each run of RGSS 4 detection has a positive `taa_epoch` in both
  configuration files. The layer accepts only a line with `PID@epoch` for its own process
  and current run. Turning detection off or choosing another pattern disables the pause.
  Turning it back on starts a new run, so a late write from the old one is ignored.
  Ordinary settings writes and focus changes keep the same run. Legacy configurations
  without an epoch still use `skip_pid=PID` with RGSS 4.
- `verify_jitter=0|1|2` (default `1`): the lock gate in `compositor/jitter_verify.h`. The layer credits a
  draw when it patched it, not when it moved pixels, and one draw per draw call whatever its instance
  count, so labels alone can name jitter that is not in the picture. `0` locks on admitted labels alone
  (the behaviour before this key). `1` locks provisionally while each of the last 8 frames had at least
  50 jittered draws, as perspective play does, until the probe refutes it (DEAD: at rest, fewer than
  10 % of the textured pixels move with the labels and their median gain is below `0.10`, in four
  windows that voted neither PASS nor LOW; or AUTO-SKIP); a PASS confirms it. Below 50 draws
  nothing locks until the probe passes windows at that level. After any PASS the lock needs, in each
  of the last 8 frames, at least half the fewest draws seen in the passing windows (between 2 and
  50), so a batched renderer locks, a game verified at 60 draws still locks at 40, and a one-draw
  menu does not. The accumulator counts these 8 frames with gaps allowed, and after a PASS at 50
  draws or more it asks for the newest frame only. `2` locks only after a PASS. With `1` or `2` the probe runs even when
  `auto_skip_taa=0`. Windows below 50 draws (by their fewest) have their own verdict, PASS or DEAD,
  never AUTO-SKIP, so a menu cannot write the skip file for play nor end play's probe. At 50 draws or
  more a window counts towards AUTO-SKIP only with 600 responsive edges: HUD glyphs over a drifting cloud
  have fewer, and had switched the jitter off for a whole session of Ace Combat 7. Verdicts belong
  to the game process and the layer's mode, pattern and flags. Replacing the history images
  clears the verdict. After DEAD the probe copies one
  5-frame window per 245 eligible frames, or at once when the draws more than double. Each reason
  for resolving spatially is logged once, for example `no jitter in this game's picture: temporal
  resolve off` (at 50 draws or more) or `no jitter in the picture on this screen (menu or 2D game)`.

  After a continuous GPU or NPU resize, the probe can read each new labelled input as soon
  as there is a history image. It checks the first five observations on input six. With
  automatic phase detection, a positive first window and at least 50 draws on every input,
  the default accumulator can start provisionally on input six or seven. A gap, conflicting
  direction, lower draw count or an inconclusive window leaves the usual gate in place.
  The strict setting and games without depth still need two passing windows at the new size.

  At the default setting, that first check can also delay provisional use of history.
  This happens if all five textured crops are identical despite changing labels, or if
  TAA detection measures a weak response in the expected direction. A new window must
  renew the delay. A gap or a large change from the same phase four inputs ago clears
  it early. The decision uses a one-frame-delayed readback, so a sudden return of
  jitter can still cost a frame. The usual DEAD and AUTO-SKIP thresholds still apply.
- **Automatic phase alignment** (RGSS4 and GRID2X2) runs with verification enabled, at least 50
  credited draws per frame and the default `phase_lag=0`. The layer publishes before calling present.
  A coherent ledger head can run ahead of the image arriving through the compositor.
  Using the same three measured shifts, the probe compares all rotations with both vertical
  signs. The winning positive gain must fall within 0.55–1.45, leave at most 15% unexplained
  and beat the next fit by 25 percentage points. Four distinct starting phases must agree.
  `TAA probe PHASE` records the rotation added modulo four. This determines sample positions
  only. Producer indices, receipts, frame pacing and the layer stay unchanged.
  The four-phase resolve then discards old history and waits for a fresh PASS. The accumulator
  also finds the lag itself in every frame (`jsr_acc_phase.frag`): at the default
  `verify_jitter=1` it keeps its history unless the vertical direction changed.
  After PASS it periodically checks another window and checks again after a sequence break.
  Changing game identity or rebuilding the history clears calibration. Explicit nonzero
  `phase_lag` turns the probe's search off; the accumulator's own check still runs. With
  GRID2X2 a vertical inversion equals a rotation by two, so only the four rotations are scored.

  In a Skyrim SE outdoor test on the Thor (20 December 2026), the same game process
  at 1280×720 with TAA off and auto-skip on followed **2 → 0 → 2** as the layer
  changed from ordinary delivery (~40 fps) to 30 fps and back. Verification stayed
  enabled throughout. The two recalibrations passed on fresh windows after 600 and
  450 ms respectively, measured from the PHASE events. Detection can take longer
  because checks run after 240 eligible frames and need stationary texture.
  Rotation counts positions in a repeating pattern. It cannot measure latency or
  identify the responsible buffer queue. Keep the default lag at zero.
- `auto_flip_y=0|1` (default `1`): the direction try in `compositor/jitter_verify.h`. The layer picks the
  vertical direction of the jitter from the viewport of the scene pass. It cannot see whether the game
  turns its picture over afterwards (a scene drawn upside down into a render texture and turned in
  the final copy), and then the picture moves as labelled in x and opposite in y. The probe sees
  this in the three shifts it already solves for each window: they fit the labels with the vertical
  inverted (gain in the PASS range, at most 15 % of the shift unexplained) and do not fit the labels
  as given. Four such windows in a row, over all four start phases, log `TAA probe FLIP-Y` and
  negate the vertical label the compositor uses for that game: in the probe, in the history and in
  either resolve. The layer is left as it is. The first twelve such windows of a run count neither as
  LOW nor as DEAD, so a game with a working jitter is not switched off or held for the direction
  alone; a run that goes on longer without covering all four start phases votes as before. A PASS
  at 50 draws or more ends the try. The try is
  part of the probe, so it does not run with `auto_skip_taa=0` and `verify_jitter=0` together. The
  four-phase resolve takes its sample positions from the labels it is given (`pc.j0..j3`), not from a
  phase table, so it follows the inverted labels; the accumulator drops its history and does the same. Frame dumps end their record with `yflip=1` when the
  label in it is the inverted one. After DEAD the probe looks at one window per 245 frames, so a
  game that turns from a still picture to an inverted one waits about 1000 frames for the flip.
  Status: host-tested in `suite/verify_test.cpp` on synthetic pictures (the other 31 arrangements
  of lag, exchange and signs never invert). On the Thor it flipped Gloomwood's label and then
  passed (19 December 2026). Not yet shown there: that it leaves a correctly marked game alone.

## Why the temporal part is not running

Check `layer.state` for device and process status, then `hold.live` for the
compositor’s decision. Both live beside the ledger. The app reads them
directly without parsing log text.

- `layer.state` (Linux and Android builds of the layer; `JITTER_TRIAL_SHM`'s folder). One line per
  process that loaded the layer: `L1 <CLOCK_BOOTTIME ms> <process id> <code>`, the time being when
  that process first gave that code. Written after `vkCreateDevice` and from the 500 ms settings
  tick of the present hook, when the code changed or the line is no longer in the file. A process
  rewrites the file through its own temporary file (`layer.state.<pid>.tmp`, mode 0600) and a
  rename, keeping the other processes' lines, the newest seven. A failed write is tried again at
  the next tick and never reaches the game.

  | Code | Meaning |
  |---:|---|
  | 1 | the device lacks `bufferDeviceAddress` |
  | 2 | the application declared `bufferDeviceAddress` off and its feature list cannot be copied |
  | 3 | protected queue requested |
  | 4 | legacy buffer address extension enabled |
  | 5, 6, 10 | not used since the sample location mode was removed |
  | 7 | `vkCreateDevice` rejected the injected features |
  | 8 | the feature list could not be allocated |
  | 9 | the uniform buffer could not be allocated |
  | 11 | the device was not prepared for the mode now asked for |
  | 12 | created with `mode=off` and unarmed: no hooks, so it cannot follow the settings |
  | 20 | settings: `mode=off` |
  | 21 | the game is using DroidDeck's in-game upscaler (in the last ten seconds) |
  | 22 | the compositor's check named this process in `auto-skip.state` |
  | 100 | the device can jitter in the mode asked for |

  The process-wide states (21, 22, 20) come first. A device that is off and unarmed has no hooks:
  its line is written once, at `vkCreateDevice`. A process with several devices has one line,
  which follows the device that presented last.
- `hold.live` (the compositor's private build, beside `sr.live`, same publishing and mode):
  `H1 <CLOCK_BOOTTIME ms> <hold> <verdict> <low> <process id>`. `hold` is the OR of the
  `JSR_HOLD_*` bits of the frames since the last 500 ms boundary (1 UNVERIFIED, 2 DRAWS, 4 DEAD,
  8 SKIP, 16 NOPROBE, 32 SCREEN), or 64 alone when the picture's tag matches no frame in the
  ledger; `verdict` and `low` are the check's verdicts for the two draw
  classes (0 none, 1 PASS, 2 SKIP) and the process they belong to (0 when none is bound). It is
  written at each 500 ms boundary while frames arrive and, at most once in 100 ms, when a bit, a
  verdict or the process is new.
  A verdict outlives its game: after AUTO-SKIP the layer stops jittering, no frame is admitted,
  and the line keeps `verdict` 2 for that process.
