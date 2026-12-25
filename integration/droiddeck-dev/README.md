# DroidDeck Zero: the current source

This folder builds **DroidDeck Zero** (a separate app, no root) and **Zero Lab 02** (an overlay for regular DroidDeck, root). For how the parts fit together see [ZeroSR and Neuron+ in DroidDeck](../README.md).

**Use the [Zero 13 test pre-release](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-13)** for the latest signed no-root APK (`DroidDeck-Zero-13-arm64.apk`), rooted overlay ZIP (`Zero-Lab-02-cc7a51d.zip`), and matching source archive. [Zero 12](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-12), [Zero 11](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-11), [Zero 10](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-10), [Zero 09](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-09), [Zero 08](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-08), [Zero 07](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-07), [Zero 06](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-06), [Zero 05](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-05), [Zero 04](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-04), [Zero 03](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-03) and [Zero 02](https://github.com/daniel-h-0/zerofg-neuron-plus/releases/tag/dd-zero-02) remain available for comparison.

**Zero 13 is for DroidDeck `cc7a51d`,** a preview of 25 December 2026. In it DroidDeck's setup work every five minutes waits for the game to end, and the overlay [stays in effect](zerosr/app/lab/README.md#recovery) when Android compiles DroidDeck while the device idles. DroidDeck now lists the SD card again on the cores games leave free by itself, which Zero 12 did for it. Zero 08 to 12 are for `2943af0`. Since Zero 11 DroidDeck's [own background work](zerosr/app/lab/README.md#changes-to-droiddecks-own-background-work) takes less of the game's cores. Since Zero 10 the overlay no longer [turns itself off](zerosr/app/lab/README.md#recovery) when the device starts DroidDeck ahead of time. The rest is Zero 09, whose Neuron+ costs [about half as much in fast camera turns](zerosr/measurements/COST.md#fast-camera-turns). Everything else there is as in Zero 08, which is Zero 07 on a newer DroidDeck. Zero 05 to 07 are for `0525a46`. Zero 07 [jitters many more games](zerosr/measurements/JITTER_REACH.md), which ZeroSR needs to add up frames. Zero 06 brought more detail and less flicker while the picture moves. Since Zero 05, ZeroSR's two temporal stages (four-phase resolve, then TSR) are replaced by one recursive, jitter-aware accumulator (`tsr=1`, the default; `tsr=0` keeps the four-phase resolve). [How ZeroSR adds up frames](zerosr/TEMPORAL.md) explains it with drawings and pictures. The report ID is on the release page. For DroidDeck `8283f43`, use Zero 04.

## Zero 13 testers

| Target | How it runs |
| --- | --- |
| [DroidDeck Zero 13](zerosr/app/phone/README.md) | Side-by-side app with its own data. No root required. Open **Zero Lab → Checks** in this installation. |
| [Zero Lab 02](zerosr/app/lab/README.md) | Optional rooted overlay for regular DroidDeck at `cc7a51d`. It uses that installation's library, sign-in and settings. |

The [Linux build](BUILDING.md#complete-android-candidate) produces the app first. The optional overlay reuses its signed worker payload and has its own installer. The overlay version is independent of the app version.

## What to try

- With the game closed, run [Checks](zerosr/app/phone/README.md#individual-checks).
  Test system GPU and Turnip separately. The NPU checks isolate fixed SR,
  fractional SR and each Neuron+ size. The pair uses a 720p correction
  and 1080p generation. It can run even if 720p generation failed.
- In [Profiles](zerosr/app/README.md#development-profiles)
  choose GPU or NPU independently for scaling and generation.
  **Fit to NPU** pads or resizes only the generation copy.
  If the NPU is unavailable, choose a GPU profile explicitly.
- For [Skyrim SE at 75% on Thor](zerosr/measurements/SKYRIM.md),
  start with **30 → 120** or **Lite + N+ 30 → 120**. Both recorded about
  120 output slots/s with Grid correction and jitter history
  each above 99%. Check both percentages. A high rate can hide lost detail.
  These runs did not measure how many frames reached the panel. They used
  an earlier release's four-phase resolve, not the accumulator.
- For 75% game input and native output, set the session to **Match screen**.
  With **Start without Steam**, set **Game resolution** to **75%**.
  [Scaling both](zerosr/app/README.md#render-size-and-neuron-fitting)
  applies the second percentage to the smaller session.

## Known issues

- DD-Turnip v1.8.0, which DroidDeck's `auto` driver setting picked on our
  Thor (Adreno 740), can hang the GPU when it is full (22 December 2026). Our
  Thor runs a copy with the fix, which no release has yet. If the picture freezes at
  full GPU load, choose another DD-Turnip version in the game's settings.
- The paired check still needs confirmation on SM8850. For a startup
  failure, send the last completed check and the copied report. See the
  [lab answers](LAB-ANSWERS.md#10-the-sm8850-phone-test).
- [Lite pacing at 40 fps](zerosr/app/README.md#frame-pacing)
  defaults to Off. Adaptive can stay on spatial reconstruction at 720p
  after launch or a settings change. If jitter history stays at zero,
  use Fixed. See the [pacing tests](zerosr/measurements/PACING.md).
- With GPU generation in Skyrim at 810p, start at 30 ×3. A separate
  [diagnostic run](zerosr/measurements/SKYRIM.md#810p-diagnostic-follow-up)
  lost history at 40 ×3 and ended with a GPU hang in the game's context.
  The cause is unknown.
- With NPU SR and Neuron+, choose Normal or Early first. Current and
  Parallel can miss the correction deadline even at 30 fps.

## Engine changes

[Continuous Grid](https://github.com/daniel-h-0/ZeroSR/blob/main/networks/CONTINUOUS.md) handles fractional
input and output sizes. The GPU projects Lite or Full weights once per
geometry. The fractional NPU path extracts Lite features at source
resolution for GPU reconstruction. At 1440×810 → 1920×1080 on Thor,
[median graph time](zerosr/measurements/HTP.md#continuous-grid-lite-on-thor)
fell from 6.95 to 2.02 ms. That excludes transfers and rendering.
[Host checks](BUILDING.md#cross-repository-checks) compare models and pixels with ZeroSR.

[Camera fitting](../../docs/validation.md#shared-search-and-camera-scratch)
uses one worker buffer to reduce stack use. [Shared motion](BUILDING.md#shared-motion-bench)
is a separate mode 70 experiment. It stays off in the Android app and
the standalone mode 71 engine.

## What is here

| Path | Content |
| --- | --- |
| [zerosr/](zerosr/README.md) | **ZeroSR and the app**: game layer, compositor, shaders, NPU workers, Zero Lab controls, tests, measurements |
| [zerosr/TEMPORAL.md](zerosr/TEMPORAL.md) | How the temporal stage works, with drawings, pictures and a glossary |
| [zerosr/SETTINGS.md](zerosr/SETTINGS.md) | Every setting and state file |
| [htp_models/](htp_models/README.md) | The quantized spatial network for the NPU |
| [zerofg/](zerofg) | **Neuron+, mode 70**: engine files added since Zero 02, and the shared-motion experiment. Together with the patch below they make the app's engine |
| [BUILDING.md](BUILDING.md), `build_*.sh` | Building the app, the overlay and the workers |
| [prepare_engine.py](prepare_engine.py), [prepare_motion.py](prepare_motion.py) | Put together the mode 70 engine, and the shared-motion experiment (with `motion.patch`) |
| [droiddeck/](droiddeck) | The check that a rebuilt compositor library fits the original app |
| [LAB-ANSWERS.md](LAB-ANSWERS.md) | Answers to testers' notes, 18 to 20 December 2026 |
| [HISTORY.md](HISTORY.md) | How the wrong vertical jitter direction was found, 18 and 19 December 2026 |
| [engine-since-zero-02.patch](engine-since-zero-02.patch) | Changes to existing engine files since Zero 02 |
| [zerofg-c9c8f14-clean-sync.patch](zerofg-c9c8f14-clean-sync.patch) | Separate synchronization fix for the public ZeroFG source |
| [EXPORT.json](EXPORT.json) | Workspace revision, patch comparison and hashes of the listed files |

`zerosr/`, `zerofg/` and `droiddeck/` are exported from `tools/thor-npu/` of the development workspace. In older notes and commits ZeroSR's folder is called `thor-npu/ideas/jitter_trial`. Some older notes refer to external fixtures. The tree excludes game captures and worker binaries.

### Applying the engine patch

Use [prepare_engine.py](prepare_engine.py) from the repository root. It verifies the manifest, extracts commit `108f5eb4` of this repository, which the manifest names, applies [neuron.patch](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/dd-zero-02/integration/droiddeck/neuron.patch) (part of that commit) and [engine-since-zero-02.patch](engine-since-zero-02.patch) in order, then copies the listed engine files and [worker builder](build_workers.sh). The checkout stays untouched.

**Do not apply the patches directly to standalone HEAD.** Both can apply cleanly while pulling mode 71 code into the mode 70 build.

```sh
python3 -B integration/droiddeck-dev/prepare_engine.py ../neuron-dev
(cd ../neuron-dev && bash check.sh)
```

Use a new output directory. The [build guide](BUILDING.md#commands) continues from this tree with the Android client, owners and v73/v81 workers. The [simulator check](BUILDING.md#check-shared-motion-search) runs from the repository root.
