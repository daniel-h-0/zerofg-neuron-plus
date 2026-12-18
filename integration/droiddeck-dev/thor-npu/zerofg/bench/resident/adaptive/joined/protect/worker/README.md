# Mode 70 ×2 stroke protection on the 1080p HVX worker

The original experiment below has now run on Thor. See the
[two SR graph comparisons](THOR.md) for timing, coverage and quality.
The [new sparse A/B](sparse/README.md) has separate staging and hashes.

## Handoff for the isolated suite

Two local `-OutputRoot` directories are ready for the device operator.
They use **one different file** at `neuron_fg/1080/libresident_skel.so`.
Use the matching control A for timing. An installed worker or any other
build would also change the code layout. Do not install these files.

```powershell
# From Thor Workspace
. ./scripts/workspace_runtime.ps1
$python = Resolve-WorkspacePython
$s = 'tools/thor-npu/ideas/jitter_trial/suite'
$p = 'tools/thor-npu/zerofg/bench/resident/adaptive/joined/protect/worker'
$z = 'staging/zerofg-npu-20261212/paired-phase/worker-ab'
$glyphs = 'staging/zerosr-resolve/monoD'
$a = "$z/ready/A"
$b = "$z/ready/B"
& $python -B "$p/check_elf.py" "$z/ready"
```

| Component | SHA-256 |
|---|---|
| A, control | `a503f49b2ad09a001bd738f4b853892fd859e644c383a2fd9dfa57cd9221653c` |
| B, five-frame protection | `5f761eb18ecab6d2040092a590bb1370156ea5cf793973753138f87471c2055a` |
| Both, `turnip_replay` | `a49cba0a10d732a00bfd88b77a437c99b5e8900b2b643045f3d32ecc3eabc6e6` |
| Both, `pair_probe` | `092eeca9abb3a111025eec94f21cfd25ac3b1132b8208661b51771fade51dd1a` |
| `ready/SHA256SUMS`, all 18 files | `f64165a5a4e90310fb1483362acad0a9c6150a81327fe9fd23612b8fc4e07f5b` |
| `fixture/manifest.json`, all 97 data files | `c1d1a5e3e37c1e2bce474ae707dfcf55a177a6a7a4b8d16588e91713a1f6fa7c` |
| `fixture/reference.rgba`, host only | `dacc26431b2bd0c5f6ea15ed78818a375748fc73c1e243330d6c2c92d619cfc5` |

The common probes were rebuilt from the local suite, NDK 28.2.13676358,
API 33. The normal replay uses `DD_ZERO_REPLAY=1` with image uploads.
The replay and compositor inputs match `cf3dacd4`. The existing prepared
overlay supplied `effects_chain.c` (SHA-256 prefix `36fc23249b45`), the
loader, include dependencies and static libraries. The worker owner and
SR service match the F1 window evidence, prefixes `e719000287d7` and
`8e3e70d81569`. No change to the app, private child descriptors, owner,
wire format, SR context, shader or runtime options is necessary.
The suite supplies the standard `zerosr15_opt3.ctx` (`a4b78992f0be`)
and QNN libraries from workspace staging. Leave `-CandidateContext` off.
For a newer lab kit use [stage.py](stage.py) with both probes from that
kit. Keep other experiments fixed across arms.

### Measurement order

These commands are for a reserved Thor with the normal workspace checks,
Kit, recorder and `printk_delay=0`. They have **not** run here. Use a fresh
suite run per arm. Keep A and B in different directories.

```powershell
# One arm at a time. Set $root to $a, $b, $b, $a in that order.
$root = $a
& "$s/run_isolated.ps1" -OutputRoot $root -Fixture "$z/fixture/pair" -Frames 32 -Height 720 -Runs 96 -Cases '3-2-70,1-0-70'
& "$s/run_isolated.ps1" -OutputRoot $root -Fixture "$z/fixture/plain" -Frames 32 -Height 720 -Runs 96 -Turnip '1.7.0' -Sequence -Cases 'npu60,npu60m69'
# Separate phase check. The harness returns only one midpoint in this case.
& "$s/run_isolated.ps1" -OutputRoot $root -Fixture "$z/fixture/rgss" -Frames 32 -Height 720 -Runs 96 -Turnip '1.7.0' -Cases 'npu60j'
```

1. Start with `3-2-70`. Verify both opens, all eight warm midpoints, no
   edits on the first three pairs, `PASS`, owner drain and clean postflight.
   Compare p50 and p95 `fg_ms`, `service_ms` and `loop_ms`. Keep
   `1-0-70` as a separate cache control. Do not average the two cases.
2. Interleave A/B/B/A for `npu60`. Run `npu60m69` as a bypass control.
   Use `turnip_metrics.py <run-directory> --reference "$z/fixture/reference.rgba"`
   on unjittered runs. Compare `interval95`, `due95`, time over one period,
   skips, correction coverage, real-frame differences and worst patches.
   The timing ends at readback. It does not include scanout. The probes
   exclude warm-up from their timing rows. Report cold opens separately
   if measured. Check the same pair order on held-out ordinary F1
   gameplay before judging net benefit. Use that clip's own labels.
3. Check the four actual subpixel offsets with `npu60j`. Only the world
   projection moves with the phase. Fixed UI stays in screen space.
   Do not use `-Sequence` here. This single observation cannot establish
   temporal stability. Replay phase records alone do not verify game hooks.
4. Stop on allocation, service, phase, integrity or ownership failures.
   Preserve the run receipts. Never substitute GPU generation. If B causes
   deadline misses or the benefit is too small, leave this standalone
   pass out of the live path.

### Score a matched pair of run directories

Use the two matching `run-...` directories printed by the suite as
`$runA` and `$runB` for each command. Results are RGB MAE on a 0–255 scale.
The scorer checks input hashes, arm order, case, run count and the
non-worker payload. For Turnip it also checks driver, timeline and grid
coverage at the captured frames. If `real.matched` is false, inspect the
reported real-frame errors before attributing any change to the worker.
The pair-only probe does not return real images.

```powershell
& $python -B "$p/score.py" pair "$z/fixture" $glyphs "$runA/3-2-70.rgba" "$runB/3-2-70.rgba" --kit "$z/ready"
& $python -B "$p/score.py" sequence "$z/fixture" $glyphs "$runA/npu60-mid.rgba" "$runB/npu60-mid.rgba" --kit "$z/ready"
& $python -B "$p/score.py" single "$z/fixture" $glyphs "$runA/npu60j-mid.rgba" "$runB/npu60j-mid.rgba" --kit "$z/ready"
```

Use the private 32-input fixture for this scorer only. `plain` and `rgss`
contain 1280×720 packed RGBA8. `pair` contains folded luma plus the
bicubic base per source. The analytic world moves 4.25 pixels per
source step and reverses at input 16. Screen-fixed masks come from
native OpenMW opacity proxies. The extra caption moves six pixels per
step and the changing digits update on alternating sides of the midpoint.
`reference.rgba` contains 64 packed 1920×1080 RGBA8 frames. Real input
`i` maps to `2i` and the preceding midpoint to `2i−1`. The pair labels are
1, 3, …, 15. Sequence labels are 23, 25, …, 45. The single label is 29.
Only source inputs enter the device payload. Keep all pictures private.

## What changes inside the experiment

[materialize.py](materialize.py) verifies the production `worker.cpp`
blob and writes a separate translation unit. Both v73 libraries use one
link. [check_elf.py](check_elf.py) finds the private, read-only, four-byte
`protect::enabled` object. Its low byte at file offset `0x160e10` is 0
for A and 1 for B. All other bytes match, including the executable code.
Use the file digests to identify arms. Rebuilding may change ELF layout.
QAIC `resident.h`, imported symbols and resident entry names also matched
the earlier kit with skeleton digest prefix `d28d3d891190`.

Only the ordinary timed, single midpoint request `mode=70, schedule=0x102`
is eligible. The unmodified inline client checks the previous real ID and
attached plane and resets the sequence on a mismatch. The worker receives
the sequence and plane indices, not the IDs. [transaction.h](transaction.h)
requires the previous successful slot and plane. It must run under the
original serialized session contract. A changed phase projection without
a client history reset is invisible to the worker. Never infer continuity
from ring positions alone.

B lazily allocates 2,235,136 bytes of aligned private DSP memory plus
allocator overhead and 256 bytes of slack. Four disjoint bands operate
after drawing and before the render timestamp and existing output flush.
Each uses its own 40,320 bytes of scratch. No endpoint pointer survives the
call. The pair VTCM lease stays live through this pass, which could delay
the next HTP job. The continuity token commits after successful flush and
lease release. A cut or unsupported dispatched call clears history.
Failures propagate. The normal pre-dispatch argument rejections remain.
Closing the handle destroys the pool and frees private state. Clocked,
progressive, legacy and multi-output paths do not apply protection.

## Offline results

The host harness uses the worker control flow and scalar renderer with
mocked RPC, memory, cache calls, scheduling and power. Inputs are the
fixture's **bicubic bases without HTP residuals**. These estimates do
not establish live quality, cache coherence or device cost.

| Host window | Compass ink A → B | Fixed tally ink A → B | Full image A → B | Severe pixels fixed / introduced |
|---|---:|---:|---:|---:|
| First eight pairs | 51.29 → 43.93 | 43.13 → 38.81 | 10.8498 → 10.8362 | 2,313 / 7 |
| Twelve through reversal | 51.88 → 40.85 | 44.02 → 37.07 | 10.6199 → 10.5992 | 5,249 / 28 |

Compass error improved on every reversal-window midpoint, from 52.37 to
42.30 going out and from 51.54 to 39.81 coming back. B changed 11,984
pixel positions there, including one fence pixel. The moving caption,
changing digits and cable regions had no edits in either window. A severe
error has at least one RGB channel off by 64 or more. The worst increase
in 32×32 patch MAE was 0.173 on the reversal window. Patches in the last
partial row use the same padded area denominator as the original study.

* Original and A matched all eight images. B matched the independent
  single-band adapter, including alpha. Edits per pair were 0, 0, 0,
  1,002, 1,013, 1,005, 993 and 1,050. B matched across worker cache flags
  0, 2, 18 and 32. Slot zero matched a fresh session after warm reuse.
* Tested invalid schedules and previous planes, unsupported calls, a forced
  cut, acquisition, allocation, partial pool, flush and release failures,
  recovery at slot zero, close and reopen. Direct worker retries are test
  probes only. The real client treats a failed call as a session failure.
* The v73 QuRT four-worker stress simulation agreed with the scalar
  output and history signatures at passes 0, 3 and 4. These are rolling
  signatures, not a bytewise proof. The first pass measured 1,415,834
  simulated core cycles. Four warm passes measured 2,889,316, 2,894,710,
  2,886,160 and 2,903,913, median 2,892,013. This times the added pool
  call with history, excluding the renderer, RPC and cache flush.
* QuRT printed semaphore-in-use diagnostics on teardown and returned 0.
  The same five pool warnings plus one runner warning reproduced in a
  four-thread integer-only control. The issue is independent of the new
  kernel in this simulation. Verify actual service teardown on the device.

## Rebuild locally

Use fresh output paths. The scripts never edit production sources.
The tested toolchain was Hexagon SDK 6.4.0.2, Tools 19.0.04, v73,
128-byte HVX. In WSL set `p` and `z` to the same relative paths as
above, `sdk` to the SDK root, and use a new scratch directory for `z`.

```bash
bash "$p/build.sh" "$sdk" "$z/paired"
bash "$p/pool.sh" "$sdk" "$z/sim"
bash "$p/pool.sh" "$sdk" "$z/control" --control
bash "$p/host_test.sh" "$z/paired"
```

In PowerShell, point `$z` at that new directory, `$kit` at a compatible
suite output root, and `$probes` at the matching executables. Omit
`--probes` if both programs are in the kit. The staged example used
`staging/zero-next-native/test6r8` for common dependencies and the two
newly compiled programs in `replay-kit`. Use the standard suite builds
for fresh probes. [stage.py](stage.py) copies a fixed allowlist.

```powershell
& $python -B "$p/fixtures_ab.py" "$z/fixture" $glyphs
& $python -B "$p/stage.py" "$z/paired" $kit "$z/ready" --probes $probes
& $python -B "$p/test_score.py"
```

Run the host binaries with the prepared fixture from WSL.

```bash
set -e
d="$z/paired/work"
"$d/original-host" "$z/fixture/pair" 32 "$z/other.rgba"
for arm in A B; do
    "$d/$arm-host" "$z/fixture/pair" 32 "$z/$arm.rgba"
    "$d/$arm-host" "$z/fixture/pair" 32 "$z/seq-$arm.rgba" sequence
done
cmp "$z/other.rgba" "$z/A.rgba"
for cache in 0 2 18; do
    "$d/B-host" "$z/fixture/pair" "$cache" "$z/other.rgba"
    cmp "$z/B.rgba" "$z/other.rgba"
done
```

Use the adapter from the [parent study](../README.md) for the independent
single-band test. Keep reports in ignored staging.

```powershell
& $python -B "$p/check_host.py" "$z" "$z/../protect/adapter.dll"
& $python -B "$p/score.py" host "$z/fixture" $glyphs "$z/A.rgba" "$z/B.rgba" > "$z/host.json"
& $python -B "$p/score.py" host-sequence "$z/fixture" $glyphs "$z/seq-A.rgba" "$z/seq-B.rgba" > "$z/seq.json"
```
