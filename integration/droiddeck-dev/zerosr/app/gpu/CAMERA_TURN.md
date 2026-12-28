# Experimental camera recovery for GPU ZeroFG

A fast camera turn can look like an edit. ReallyZero normally repeats the newer
frame B across a detected cut. This optional build tries to recover a turn from
the same two RGB inputs. It has no access to game motion vectors, depth or
withheld reference frames.

**Keep this off for ordinary use.** The largest benefits came from deliberate
camera stress tests. The existing 1,786 recorded frames and 172 frames
reconstructed through the RW1 / EV4 study produced exactly the same output
bytes with and without the change. A recovery can consume several milliseconds.

## Enable or remove

Set `ZERO_GPU_CAMERA_TURN=1` for every native build in a matching pair, or pass
`-GpuCameraTurn` to `suite/build_overlay.ps1`. This implies the qualified GPU
dispatch build. Keep both the probe and compositor from that same build.
The value of `gpuDispatch` is the SHA-256 of `camera-turn.json`, distinct from
the dispatch-only receipt. No new Android setting or worker hash is needed.
Build again with the camera option unset for rollback. Keep
`ZERO_GPU_DISPATCH=1` for the existing optimized path, or unset both for the
default build. Neither choice changes the Neuron+ worker.

From this folder, a fresh standalone export and optional Android checks use

```bash
python3 -B export_zerofg.py --gpu-camera-turn "$ZEROFG" "$WORK/turn" > "$WORK/turn.json"
python3 -B check_dispatch.py --gpu-camera-turn "$WORK/turn"
python3 -B export_zerofg.py --verify-dispatch "$WORK/turn.json" "$WORK/turn" \
  --linked "$NATIVE/libdroiddeckwayland.so" --nm "$LLVM/llvm-nm"
python3 -B export_zerofg.py --verify-dispatch "$WORK/turn.json" "$WORK/turn" \
  --linked "$GPU/libzerogpucheck.so"
python3 -B check_dispatch.py --gpu-camera-turn "$WORK/turn" --apk "$APK"
```

Run the linked and APK checks only after building those artifacts.
The GPU check runs as a hidden-symbol executable. Only the compositor uses
the shared-library ABI check. The source exporter accepts one overlay choice. It applies the base patch,
then the verified dispatch patch, then `zerofg-camera-turn.patch`. A complete
linked build has seven ordinary shaders, seven optimized counterparts and
five extra camera modules. The ABI and build receipts must still match.
Source and SPIR-V checks require the tools in the [GPU build guide](README.md).

## When the alternative can run

The optimized context requires ReallyZero Auto on Adreno 740 with Vulkan
driver ID / version 8 / 2150252597 or 18 / 109457507. Camera fitting additionally
requires a full-size 1280 × 720 or 1920 × 1080 pair, an indirect dispatcher,
the normal cut policy and working pipelines. Failure to create any required
camera shader or pipeline disables the extension. The other paths are intact.

The first pass evaluates possible camera motions on the image pyramid. A
single invocation checks the best coarse cost and writes two disjoint indirect
commands. A rejected pair skips refinements and the full RGB check. The
remaining candidates must beat the unwarped and displaced alternatives with
enough visible support, low RGB error and little disagreement on stationary
features. A successful check updates the generated picture only. Pixels
outside both views keep B. A frame with no inferred cut keeps the previous
output, as do forced cuts and rejected hypotheses.

## Measured limits

The 472-pair software replay included turns, stills, edits and warm sequences.
61 pairs changed, covering 125 generated pictures. RGB MAE in 8-bit levels
fell from 49.02 to 6.97 on those pictures. Every changed picture improved
overall. Across all frames, 12 scored 32 × 32 regions had higher RGB
error. Moving the target by ±4% of a source interval still improved average
RGB on all changed pictures, with ten individual temporal or gradient
regressions across 250 checks.

On 25 recovered held-out compound-turn pictures, the same GPU predictions
had MAE 6.76 against the Euler trajectory and 14.94 against fixed-axis rotation
through the identical endpoints. The scalar Neuron+ reference scored 14.78
and 6.91 respectively. Two pictures alone do not identify the path.

An offscreen Adreno replay covered 21 pairs and 34 phases per driver,
with eight repeats per process and two processes per build. All repeated
outputs agreed. The 17 changed phases improved on both drivers. The table
shows median added GPU milliseconds per source interval, measured by taking
the median within each case then the median across cases. Positive means more
work. The offscreen replay excludes presentation and scanout.

| Driver and height | Ordinary | True edit | Recovered turn |
| --- | ---: | ---: | ---: |
| System 720p | 0.020 | 0.080 | 1.978 |
| System 1080p | 0.017 | 0.077 | 3.896 |
| Turnip 720p | 0.034 | 0.139 | 1.438 |
| Turnip 1080p | 0.032 | 0.131 | 2.523 |

A rejected 1080p camera case still cost about 1.03 ms on system and
0.87 ms on Turnip. The most expensive successful 1080p ×4 case added
5.33 ms on system. Initial creation and resize added roughly 63–72 ms
on the tested drivers. These figures do not establish in-game cadence.


## Continued turns

Use this separate experimental build to test rapid turns across a
sequence of real frames. On a sustained pan, the detector can flag the
first pair as a cut and accept the remaining pairs as ordinary motion.
The original experiment considers the flagged pair alone. The new one
can check the next pair if the previous camera command succeeded and
the current co-located correlation is below 0.30. Each new fit must
still win its own image checks, including full-resolution RGB windows.
A sparse color test on the two images rejects some partial edits
outside their geometric overlap.

Only a camera fit that passes the checks can shorten later direct
RGBA8 passes. The first output still runs the usual full warp to
advance the HUD history. Later outputs keep an ordinary outer band
where both projected rays might miss. A missing border pipeline keeps
the full warp for that variant. A missing required camera pipeline
disables camera recovery. Other drivers use ordinary dispatch.

Enable `ZERO_GPU_CONTINUED_TURNS=1` on both builds or pass
`-GpuContinuedTurns` on 5e3228a or cc7a51d. This implies GPU dispatch.
Combine it with `-GpuFastDrop` or `-GpuPacedGroups` to exercise the
GPU scheduler. The original `-GpuCameraTurn` is mutually exclusive
with all three of those switches. Each native and probe pair must
carry the exact same `gpuDispatch`. This variant uses the SHA-256 of
`continued-turns.json`. Build again without the option to remove
the continuation. No Android preference, NPU worker or shared timing
header changes.

```bash
python3 -B export_zerofg.py --gpu-continued-turns "$ZEROFG" "$WORK/continued" > "$WORK/continued.json"
python3 -B check_dispatch.py --gpu-continued-turns "$WORK/continued"
python3 -B export_zerofg.py --verify-dispatch "$WORK/continued.json" "$WORK/continued" \
  --linked "$NATIVE/libdroiddeckwayland.so" --nm "$LLVM/llvm-nm"
python3 -B export_zerofg.py --verify-dispatch "$WORK/continued.json" "$WORK/continued" \
  --linked "$GPU/libzerogpucheck.so"
python3 -B check_dispatch.py --gpu-continued-turns "$WORK/continued" --apk "$APK"
```

The linked set has 21 modules. Both camera experiments reject a
partial, duplicated or mixed camera set in either binary. A private
1080p offscreen test compared the same paired scheduler with and
without continued turns. At jittered 30 Hz ×4 the median group ready
times from scheduled source arrival were 15.76 to 16.36 ms on the
system driver and 12.10 to 12.03 ms on Turnip. For continued turns
the median first-insert targets were 29.58 and 25.35 ms from the
planning call. Median time to the fence plus the modeled latch lead
was 26.54 and 22.26 ms respectively. The scheduler still supplied
only one of the three expected inserts for three periods after a
60 to 30 Hz return. The benchmark did not measure visible delivery.

On 156 synthetic turn intervals the continuation changed 50 generated
pictures across 19 intervals. Mean absolute RGB error on those pictures
fell from 21.46 to 6.63. Another 71 moving pairs improved 29 pictures,
from 25.37 to 8.04, with no whole-picture losses. Inverting a corner
covering 1/64 of the image and labeling the result an instant edit
exposed a weakness. Two edits now repeated B exactly, but a third
increased severely wrong pixels from 838,246 to 992,646 at 1080p.
Small regions can still lose detail on a better frame. Pass known
cuts explicitly. Keep this option off for ordinary use.
