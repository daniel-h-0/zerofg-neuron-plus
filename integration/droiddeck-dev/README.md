# DroidDeck Zero: development source, 18 December 2026

*Status updated 19 December 2026, 21:45 UTC: [LAB-ANSWERS.md](LAB-ANSWERS.md) now carries the first Thor
runs of the fit stage for other sizes (17:28 UTC) and of the motion record's producer half (21:27 UTC),
both on local diagnostic builds. Vertical direction fix: shown working on the Thor in one
game (Gloomwood) at 13:44 UTC, on a local diagnostic build; not in this repository; the control title's run
(17:02 UTC) reached no verdict at its main menu (known issue 1). Since 10:27 UTC
[LAB-ANSWERS.md](LAB-ANSWERS.md) says reconstruction stays first for now; since 03:25 UTC it replies to
section 7 of the lab notes (the lab's v81 build runs on its SM8850; known issue 4 and
[BUILDING.md](BUILDING.md) say so). Since 03:10 UTC known issues 1 and 5 carry a second Gloomwood run on the
Thor: the layer picks the wrong vertical jitter direction in that game. Since 02:12 UTC the repository has
a [licence](../../LICENSE.md). The exported source is unchanged except the tree's README, re-exported at 10:42 UTC (two timing rows
relabelled, known issue 6).*

This folder holds the DroidDeck integration as it stands in the development workspace, so that the work
done since Zero 02 can be read and checked. **It matches no released APK.** The newest build is still
[Zero 02](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-02), and its matching source
stays in [integration/droiddeck](../droiddeck/README.md), unchanged. This folder changes nothing in the
repository's own engine sources (`bench/`, `rpc/`).

[Answers to the lab notes](LAB-ANSWERS.md) · [Building the client, owners and workers](BUILDING.md) ·
[Where every file came from](EXPORT.json)

## Known issues

Read these before building from this source or relying on its measurements.

1. **The game layer in this source switches itself off in at least one DXVK game.**
   [jitter_trial_layer.c](thor-npu/ideas/jitter_trial/jitter_trial_layer.c) now refuses `mode=spirv` when the
   application passes the `bufferDeviceAddress` feature structure with the feature left off. It logs
   `<device>: OFF (bufferDeviceAddress disabled by application)`. The condition is at line 2455.
   - Seen on 18 December in Gloomwood on DD-Turnip 1.8.0 on the Thor. No sample positions were injected, and
     upscaling ran from single frames.
   - The game picture gives no sign of it. By the code, the Zero readings in the app then show
     `Four-step jitter history on 0/N frames` and no reason. That screen was not looked at during the run.
   - The layer of Zero 02, in the APK and in [integration/droiddeck/layer](../droiddeck/layer), predates this
     change. It switches the feature on in the application's structure instead of refusing, so Zero 02 does
     not fail this way.
   - **A fix ran on the Thor on 18 December, 23:28 to 23:42 UTC, and it works at the layer.** It creates the
     device from a private copy of the feature list with the feature switched on, and leaves the application's
     structure untouched. In Gloomwood, both Vulkan devices of the game then logged `ACTIVE mode=spirv`, where
     the unfixed layer had logged `OFF` twice. The layer jittered the 3D title scene, about 297 draws
     a frame.
   - **Behind it a second stop appeared.** About a minute and a half after the game started, the
     compositor's own check (the TAA probe in
     [jitter_sr_hook.h](thor-npu/ideas/jitter_trial/compositor/jitter_sr_hook.h)) measured a shift gain of
     0.333, logged `TAA probe AUTO-SKIP` and switched the layer off for that process.
     80 frames had a full jitter history by then, and none after. The same game had passed this check by
     17 December with older builds, at gains of 1.033 and 0.651.
   - **A second run found the reason, for this game: the layer picks the wrong vertical jitter direction.**
     It ran on the Thor on 19 December, 02:18 to 02:59 UTC, in a local diagnostic build that carries the layer
     fix and the two proposals of issue 5, with the automatic skip switched off (`auto_skip_taa=0`). One game
     process, the same title scene, no input. Between the readings below only the layer's `flip_y` setting
     changed, and the layer took each change up while the game ran.
     - With the layer's own choice (`flip_y=auto`), the layer reported the vertical direction as flipped. The
       check found that the picture does not follow its labels and held the resolve. That verdict comes from
       the position check of issue 5, which this folder's source does not have. The reason it logs, "no
       jitter in this game's picture", misnames what happened here.
     - With `flip_y=0` forced, the layer reported the direction as not flipped. The check passed 1.7 s after
       the change (`TAA probe PASS`, gain 1.021). The counter of frames with a full jitter history then rose
       by 2700 over the 2700 frames of the next 90 s.
     - With the launch settings back, the check refused again within 4 s and that counter stopped.
     - Frames dumped in both states agree with that, though the analyser of record formally refuses them
       because the title scene has moving parts (see the next point). With the layer's choice the picture
       moves as labelled sideways and opposite to its labels vertically. With `flip_y=0` it moves as
       labelled both ways, at 0.99 of the labelled size, with no lag, to under 0.01 px.
   - **How far that reading goes.**
     - The run's plan fixed a rule for the dumped frames in advance, and that rule needs a still scene. Parts
       of the title scene move, so by the plan's own rule the frames name no direction. The fit above comes
       from the same frames, outside that rule. The conclusion rests on three records that agree: the check,
       the flag the layer reported, and the fit.
     - One game was tested. No rule for the direction was tried against a second title.
     - The first run measured a gain of 0.333. A host simulation of one direction opposite at full response
       gives 0.40. The difference is not explained.
     - The picture was not judged. The gain and the frame counts are counters, and no output frame was kept.
     - Why the layer's rule is wrong for this game is not established. The layer takes the direction from the
       sign of the viewport height of a scene draw
       ([jitter_trial_layer.c](thor-npu/ideas/jitter_trial/jitter_trial_layer.c), line 1056). How the game
       stores its scene has not been read, in the game or in its translation layer.
   - **Where the code stands.** The layer fix is on a local branch and is not in this folder's source, which
     still refuses as described at the top of this issue. Which other games pass the structure like this has
     not been surveyed. The compositor has the pixels and can measure the vertical direction itself, where
     the layer can only guess it from a viewport; that is the fix in progress below. The layer in this
     folder infers `flip_y=auto` by the same lines as the build that ran, and `flip_y=0` or `flip_y=1` in
     its settings sets the direction by hand (see the tree's [README](thor-npu/ideas/jitter_trial/README.md)).
   - **Fix in progress (compositor only, 2026-12-19).** The compositor's own jitter check now also tests
     whether the picture moves opposite to the vertical label. When four of its windows covering all four
     starting phases read that way, it inverts the vertical label for that game process (its check, its
     history and the reconstruction), logs `TAA probe FLIP-Y`, and then checks again against the corrected
     labels. The layer is unchanged. The setting `auto_flip_y=0` switches it off (default on).
     - On a desktop host it is built and tested with unit tests, a software-Vulkan run in which a
       synthetic picture with an inverted vertical flips once and then passes while a correct picture never
       flips, and a pixel test of the reconstruction with the mirrored jitter pattern.
     - **On the Thor, 19 December, 13:44 UTC: Gloomwood only, on a local diagnostic build.** At launch the
       check found the picture moving opposite to the vertical label (gain 0.117 against the labels as
       given, 0.873 against the labels with the vertical inverted), logged `TAA probe FLIP-Y`, and then
       passed at a gain of 0.993, with locked draws rising. A reading of dumped pixels found the corrected
       labels right in 22 of 22 readings. With the fix switched off (`auto_flip_y=0`) the check refused the
       game as before (DEAD). With the layer's `flip_y=0` set by hand, the check left the labels alone and
       the pixels read right in 20 of 20. No automatic skip was logged.
     - Not shown: any other game. Slot t68 (2026-12-19, Skyrim Special Edition as the control title, Lab J):
       CONTROL NOT AVAILABLE (main menu). In 300 s at the main menu the compositor's check reached no verdict
       (one waiting line, 0 locked frames), although the layer was jittering, so whether the direction try
       leaves a right-way-up game alone is still unread and zero/direction-try stays unmerged. An in-world
       rerun waits on the owner's word and a fixed kit.
     - It does not handle exchanged axes or a label that lags its picture, and with the GRID2X2 pattern a
       label two frames early looks the same to it as an inverted vertical. At the check's default level the
       frames before the flip are resolved with the uncorrected labels.
2. **The Pathogenic records do not qualify the jitter resolve.** In a check on 18 December, Pathogenic's
   picture did not move with the injected sample positions (`mode=spirv`, `require_depth=1`, `w_guard=1`).
   [PATHOGENIC.md](thor-npu/ideas/jitter_trial/suite/PATHOGENIC.md) stands for frame generation, pacing and
   the correction counters. It says nothing about reconstruction from jitter.
3. **No Zero 03 build has been released.** Side-by-side builds of this source exist on the development
   machine. None has passed the checks a release needs.
4. **v81 (SM8850) has not run on our side.** The v81 HTP contexts and HVX workers are cross-compiled only.
   That includes the faster symmetric-padding contexts described below.
   The lab built the HVX workers from this source and ran them on an SM8850 on 19 December: both sizes
   open and generate there (section 7 of its notes; [LAB-ANSWERS.md](LAB-ANSWERS.md) has our reply). The
   lab also tried the **released Zero 02 app** twice on the same chip. Both attempts exited before
   confirming the SR output layout. The HTP startup stage remains unknown. See the
   [phone result and next check](LAB-ANSWERS.md#reply-to-sections-8-through-11).
5. **Two proposals are not in this source.** One checks that the picture really moves with the injected
   positions before the resolve trusts them. The other lets the app capture the layer's log. Both exist as
   local branches. The log capture ran on the Thor in both Gloomwood sessions of 18 December, and it is how the
   refusal in issue 1 was found. The position check ran on the Thor on 19 December at its default level,
   with the automatic skip off. It refused the wrong vertical direction and passed the right one, as issue 1
   describes. Its strict level, which holds the resolve until the check has passed, has not run on hardware.
6. **The tree's own [README](thor-npu/ideas/jitter_trial/README.md) is a running lab summary**, written across
   several sessions. Where it disagrees with this note or with a measurement file under `suite/`, the
   measurement file is right. Its two FG-NPU timing rows were labelled "Live" and mode 70 until 19 December;
   since then they say what the log shows: bench runs on one still Gloomwood frame shifted sideways, mode 70
   for ×2 and mode 69 for ×3 and ×4, not a game. [LAB-ANSWERS.md](LAB-ANSWERS.md) has the details.

## What is here

| Path | Content |
|---|---|
| [thor-npu/ideas/jitter_trial](thor-npu/ideas/jitter_trial) | The integration tree, 260 files, unedited: game layer, compositor hook and shaders, the Neuron+ backend, both NPU workers, the Android front end, tests and measurement records |
| [thor-npu/zerofg](thor-npu/zerofg) | 61 engine files that this repository does not have: offline experiments on Neuron+ ×2 after jitter reconstruction (58 files under `adaptive/joined`, see below), the optional pair-timing header in two forms, and the workspace's own README for the resident bench |
| [engine-since-zero-02.patch](engine-since-zero-02.patch) | The changes since Zero 02 to 18 engine files that this repository does have |
| [zerofg-c9c8f14-clean-sync.patch](zerofg-c9c8f14-clean-sync.patch) | A small synchronization fix for the public ZeroFG source, described in [LAB-ANSWERS.md](LAB-ANSWERS.md) |
| [EXPORT.json](EXPORT.json) | The workspace commit, the patch proof and a SHA-256 for every exported file |
| [BUILDING.md](BUILDING.md), [build_workers.sh](build_workers.sh) | Written in this repository on 19 December, not exported: how to build the client, the owners and the v81 and v73 workers from a fresh clone |

Paths below `thor-npu/` are the workspace's paths below `tools/thor-npu/`, kept so that most relative links and
the scripts' own path logic still hold. Of 214 relative links in the Markdown files, 46 point at workspace
files that are not exported (reports, earlier upscaler experiments, the RPC helpers). 33 of those are in
`thor-npu/zerofg/bench/resident/README.md`.

All files are text. There are no game frames, captures or game logs here, and no binaries.

### Applying the engine patch

Use [prepare_engine.py](prepare_engine.py) from a clone containing commit `108f5eb4`. It verifies
the [export hashes](EXPORT.json), extracts the engine base recorded there, applies
[neuron.patch](../droiddeck/neuron.patch) followed by [engine-since-zero-02.patch](engine-since-zero-02.patch),
and adds only the listed engine files and worker build script. It leaves the checkout untouched.

**Do not apply the two patches directly to the standalone engine.** Both can apply without conflicts
while silently including the mode 71 changes. The development snapshot uses mode 70.

```sh
python3 integration/droiddeck-dev/prepare_engine.py ../neuron-dev
cd ../neuron-dev
bash check.sh
```

After both patches, 16 of the 18 files are identical to the workspace's copies. `bench/resident/adaptive/profile.sh`
and `bench/resident/present/link/INLINE.md` keep this repository's path and wording where the two already
differed.

Checked on that result: the repository's host tests, `bash check.sh`, pass with g++ 13 on Linux, all 26 checks
at 720p and 1080p.

Built from this repository on 19 December, on a Linux host only: the inline client (plain and with the
timing read), both owners and the HVX workers for v73 and v81, with the Android NDK and the Hexagon SDK.
[BUILDING.md](BUILDING.md) has the commands. Use `build_workers.sh` for the owners:
`bench/resident/build.sh` leaves out the 128 KiB stack setting that the app's owners link. None of these
binaries has run on a device. An earlier version of this paragraph named different paths to the RPC helpers
as the obstacle to building here. That was wrong: the four `tf_*` helper sources in `rpc/` differ from the
workspace's in comments only.

## What changed since Zero 02

Each item names the record that supports it. "Thor" means AYN Thor, Hexagon v73, Adreno 740.

### Measured on the Thor

- **Faster ZeroSR on HTP from one-cell symmetric padding.** With 1280 × 720 input and Neuron+ active, the
  median `graphExecute` time fell from 5.48 to 1.32 ms, and the paired worker time from 16.00 to 11.65 ms.
  Same weights, a different compiled context. [HTP.md](thor-npu/ideas/jitter_trial/suite/HTP.md)
- **Neuron+ motion estimation, 0.28 ms less per call** in the paired 1080p worker (mean service time 8.644 to
  8.364 ms over four paced replays). [HVX.md](thor-npu/ideas/jitter_trial/suite/HVX.md)
- **Neuron+ opens without blocking the first frames.** In a cold-start offscreen test the longest prepare
  call fell from 176.4 to 3.5 ms and the first real frame arrived at 47.6 ms instead of 221.0 ms. The first
  generated frame came 9 to 25 ms later than before.
  [native_tests/README.md](thor-npu/ideas/jitter_trial/native_tests/README.md)
- **Paired scheduling choices**: Normal, Early start, Current frame and Parallel.
  [SCHEDULING.md](thor-npu/ideas/jitter_trial/suite/SCHEDULING.md)
- **An optional per-pair timing read** in the Neuron+ client, `zfn_last_timing`: round trip, owner time and six
  stage times on the DSP. It is off in the default build.
  [timing.h](thor-npu/zerofg/bench/resident/present/link/timing.h), documented in the patch to `INLINE.md`
- **ZeroSR leaves RPC polling to the driver**, which stops the caller spinning through an inference.
  [POLLING.md](thor-npu/ideas/jitter_trial/suite/POLLING.md)
- **Rolling motion history and a spatial-only resolve** in the temporal shader path, an optional Temporal
  Detail mode, and a constant-tap Grid head.
  [resolve_tests/README.md](thor-npu/ideas/jitter_trial/resolve_tests/README.md) ·
  [DETAIL.md](thor-npu/ideas/jitter_trial/suite/DETAIL.md)
- **Direct RGBA8 output in ReallyZero**, compared on three Turnip versions.
  [DIRECT.md](thor-npu/ideas/jitter_trial/suite/droiddeck/gpu/DIRECT.md)
- **A workaround for Grid15 on DroidDeck's bundled Turnip** (driver ID 18, version 24.99.99), which reported
  completion and left the readback untouched. [gpu/README.md](thor-npu/ideas/jitter_trial/suite/droiddeck/gpu/README.md)
- **Replay and gameplay records**: [TURNIP.md](thor-npu/ideas/jitter_trial/suite/TURNIP.md),
  [PAIR.md](thor-npu/ideas/jitter_trial/suite/PAIR.md),
  [PRESENTATION.md](thor-npu/ideas/jitter_trial/suite/PRESENTATION.md),
  [QUEUE.md](thor-npu/ideas/jitter_trial/suite/QUEUE.md) and, with the caveat above,
  [PATHOGENIC.md](thor-npu/ideas/jitter_trial/suite/PATHOGENIC.md).

These are replays and short game runs on one unit. The records state their own limits. None of them
establishes 120 Hz play, display latency or thermal behaviour in general.

### In the source, in no released build

- **The Android front end is restructured**: typed settings, presets, per-game profiles, live status records and
  one set of Kotlin sources for both hosts. Its tests run on the host. It has run on the Thor in local test
  builds only. [frontend.md](thor-npu/ideas/jitter_trial/suite/droiddeck/frontend/frontend.md)
  and the tests in [suite/droiddeck/test](thor-npu/ideas/jitter_trial/suite/droiddeck/test). The three Kotlin files
  of Zero 02 (`ui/Phone.kt`, `ZeroLab.kt`, `ZeroPanel.kt`) are superseded by `core/`, `android/`, `phone/` and
  `lab/`.
- **A self-contained GPU check**, `libzerogpucheck.so`, which runs Grid and ZeroFG offscreen on the stock
  driver or a Turnip build and reports a result code. Its offscreen test ran on the Thor with five drivers.
  [gpu/README.md](thor-npu/ideas/jitter_trial/suite/droiddeck/gpu/README.md)
- **v81 builds** of both workers and both contexts, cross-compiled only. See known issue 4.

### Experiments that stay out of the default path

Modes 69 and 70, the app and the existing kits are unchanged by all of these.

- **A full-frame pass that protects fixed HUD strokes across five frames.** With the original SR graph it
  improved the fixed compass and tally in the test clip, added about 3.1 ms to generation and made the real-time
  path lose most SR corrections: rejected. With the faster symmetric SR graph the same replay kept all 96
  corrections. It rests on one synthetic scene and stays experimental.
  [THOR.md](thor-npu/zerofg/bench/resident/adaptive/joined/protect/worker/THOR.md)
- **A sparse variant of that pass**, meant to bound the time the NPU is busy. It has no timing on hardware.
  [sparse/README.md](thor-npu/zerofg/bench/resident/adaptive/joined/protect/worker/sparse/README.md)
- **Rules for weak motion votes**, tested on the host only. One edge check fixed a real failure in the F1
  recording and did little elsewhere.
  [weak/README.md](thor-npu/zerofg/bench/resident/adaptive/joined/protect/weak/README.md)

## Standalone builds

[Neuron+ RC1](../../distribution/README.md) adds mode 71, a constant-rate video stream and packaging
scripts for Android v73 and Windows scalar replay. The kits are private candidates. Hardware acceptance
is pending. This change does not upgrade either DroidDeck snapshot in `integration/`.

[ZeroSR RC1](https://github.com/daniel-h-0/ZeroSR/tree/782b4bcb3a28ab7f9444a55783a21e9db5db0a37/distribution)
adds Grid and Grid Lite in Arena, a resident Vulkan upscaler that streams RGBA frames, and checks
of Neuron+ 70 and 71 against full endpoint renders.
