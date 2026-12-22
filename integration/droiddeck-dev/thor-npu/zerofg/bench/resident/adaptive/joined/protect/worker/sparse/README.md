# Sparse stroke protection, isolated 1080p ×2 worker

See the [counter experiment and separate replay packet](DETAIL.md) for
the follow-up. This page describes the original sparse reference.
The follow-up has since [run on Thor](HARDWARE.md) (18 December 2026).

**Test cost first. Keep the feature out of production.** The
[full pass](../THOR.md) recovered more text on the symmetric SR graph.
This variant aims to bound how long the NPU is busy and reduce false
locks. It has no timing on physical hardware. Normal modes 69 and 70,
the app and existing kits are unchanged.

## Device request

Use `staging/zerofg-npu-20261212/paired-phase/stroke-cost/ready/A` and
`ready/B` under the same parent. The **only replacement** is
`neuron_fg/1080/libresident_skel.so`. A and B are one link with one
different byte. The pinned probes, owner, SR service, driver hooks and
symmetric graph are identical between arms. The operator can use the
current launcher without early fold. The probes are the ones from the
matched [previous kit](../README.md), which predate early fold.

| Artifact | SHA-256 |
|---|---|
| v73 A | `8d83d0151e0768bd3114a22b66b9207da2c09b1a354a4d873a1d366f76796acf` |
| v73 B | `397fe145c14073966f46a5425c3535a7d7e7627d70232de83ab6fb40635d5e49` |
| `ready/SHA256SUMS`, 20 files | `c311621662f608d9b2888f47b28c66f59dd77a1eba3e2bfe1bfc7a06dba5cdd4` |
| v81 A, build only | `763f24418c6db53bd39cb49c76c2b315f19b370fed5a6caf322018872363a420` |
| v81 B, build only | `6eabda293c524cbd23075092bb88eabe7647cf1a2ed95b9f1fafc24ccb4df2c4` |

Use the existing private [inputs and labels](../README.md#score-a-matched-pair-of-run-directories).
Run on reserved, idle hardware under the workspace device procedure.
Start with the pair probe to isolate generation. Repeat in A/B/B/A
order on the same graph. If useful, measure Turnip cadence and coverage
on both the plain sequence and phase sample. Keep mode 69 as a bypass
control. Run each command separately for each arm.

```powershell
$s = 'tools/thor-npu/ideas/jitter_trial/suite'
$base = 'staging/zerofg-npu-20261212/paired-phase'
$fixture = "$base/worker-ab/fixture"
$kit = "$base/stroke-cost/ready"
$graph = 'e909c55fb9b052534a24f79c02c9d5b7f7386fc5eb717f0cdaf9eb00d5f5493f'
$run = @{OutputRoot="$kit/A"; CandidateContext=$graph; Height=720; Frames=32; Runs=96; IdleOnly=$true}
& "$s/run_isolated.ps1" @run -Fixture "$fixture/pair" -Cases '3-2-70'
& "$s/run_isolated.ps1" @run -Fixture "$fixture/plain" -Turnip '1.7.0' -Sequence -Cases 'npu60,npu60m69'
& "$s/run_isolated.ps1" @run -Fixture "$fixture/rgss" -Turnip '1.7.0' -Cases 'npu60j'
```

Set `OutputRoot` to the corresponding arm each time. Use the parent
`score.py` with `--kit $kit`. Compare FG and loop p50/p95, SR corrections,
skips, interval and due p95, unchanged real samples and the worst local
regression. Reject a coverage loss. Only compare HUD quality on matched
endpoints. An improvement in a paced worker wait interval alone cannot
measure the cost of the new pass.

## How it limits work

[select.h](select.h) uses both existing quarter-resolution luma images.
In each 512×128 region it ranks 128×16 tiles containing a stable two-axis
extremum. At most two win. A region with more than four qualifying tiles
is too busy. Only selected tiles run the original per-pixel five-frame
test. Each history slot is tagged by tile identity. Missing evidence
starts a new history. A row with at least 16 supported marks suppresses
the entire tile before any edit. This is a heuristic against periodic
motion, not a way to identify every game overlay.

The 36 independent tasks touch at most 72 of 2,010 eligible tiles.
Each active task uses stack scratch. Private context is 152,320 bytes
before allocator slack. The old transaction still controls acquisition,
phase, cut, pool completion, cache flush, failure and invalidation.
No second RPC, model, camera flag or GPU work is required.

## What we measured

* **Matched device frames, selector evaluated offline.** Twelve real
  endpoints from the fast A sequence yield eleven usable midpoint pairs.
  We restart history at the first available real image. From the fourth
  pair the scalar full selector reproduced B exactly. Sparse edited 614
  pixels, all a subset of the full decisions. It fixed 500 severe errors,
  introduced none and increased absolute error on five pixels. Compass
  ink MAE went from 53.88 to 48.76, versus 45.54 with the full pass.
  Fixed tally went from 43.39 to 43.04, versus 37.38 full. No edits hit
  the moving caption, changing digits, fence or cable.
* **Scalar worker.** With bicubic inputs the control matched the original
  renderer. The candidate matched the independent adapter across all eight
  images and cache flags 0, 2, 18 and 32. Compass ink improved from 51.29
  to 45.87. Fixed tally was unchanged. There were 355 severe fixes and
  one new severe pixel. Failure, slot restart and close/reopen checks passed.
* **Repeated motion.** Dots moving ±8 px per pair at an 8 px period
  coincide at each real endpoint. Across seven pairs per direction the
  full selector introduced 96,918 and 97,680 severe errors. The sparse
  selector made zero edits in both directions and at 6 and 7 px. In a
  separate selector stress test we supplied a perfect midpoint. All
  24 wide and 12 vertical cases were unchanged. **Two of 12 short
  patterns still failed**, with 21 and 15 incorrect edits at period 32.
  This is a remaining reason to avoid a default.

| Game material | Pairs | Full edits | Full fixed / new | Sparse edits | Sparse fixed / new |
|---|---:|---:|---:|---:|---:|
| Eight OpenMW routes | 88 | 68 | 60 / 1 | 0 | 0 / 0 |
| Twelve filtered gameplay excerpts | 96 | 689 | 451 / 10 | 36 | 30 / 0 |
| Two F1 windows | 24 | 516 | 401 / 8 | 2 | 0 / 0 |

These are scalar mode 70 midpoints with every other source withheld.
A severe error is at least 64 levels in any RGB channel. Of the 38
sparse edits, 23 occurred in 8×8 neighborhoods with mean absolute
endpoint change ≥12. None worsened RGB error or repeated on the next
midpoint at the same position. Neighborhood change is a motion proxy.
Neither per-pixel UI labels nor exact game update times are known.
The F1 clips were seen in earlier experiments. Low activity limits what
this test can establish about both benefit and false locks.

## Four-worker simulation

| Simulator | Empty | Six tiles, warm | 72 tiles, warm |
|---|---:|---:|---:|
| v73 | 50,175 | 74,314 | 243,251 |
| v81 | 44,429 | 52,084 | 231,056 |

Simulated core cycles for the extra pool dispatch only. Warm values
are the median of passes 2–4 and 6–8 in [pool.cpp](pool.cpp). Both
targets use 128-byte HVX. The grid and pixel stress input is constructed
to force those occupancies. It is not a representative capture. The
earlier full pass measured 2,892,013 warm v73 cycles on its own stress
pattern. The workloads differ. Do not convert this ratio into device
milliseconds or assume a particular phone exposes four HVX workers.

Scalar and simulated output and state signatures agreed on both targets.
The 32-word signatures can collide. QuRT still reported the pool teardown
warnings seen in the [integer-only control](../README.md#offline-results).
Both worker builds kept the prior resident header, imports and entry
names. Neither simulator exercises FastRPC, physical cache behavior,
thermal throttling or overlap with HTP. The v81 build needs a separate
matching runtime, permissions and hardware check. Only the v73 pair
is in the staged suite roots.

## Reproduction

Use the same host and Hexagon toolchains and set `p`, `sdk`, `z` as
in the [parent build](../README.md#rebuild-locally). Use a fresh directory
`o` in ignored staging for this experiment. In WSL run

```bash
for arch in v73 v81; do
    bash "$p/build.sh" "$sdk" "$o/build02-$arch" --sparse "$arch"
    bash "$p/pool.sh" "$sdk" "$o/sim02-$arch" --sparse "$arch"
done
bash "$p/host_test.sh" "$o/build02-v73"
```

In PowerShell, `$z` is the private worker-ab fixture root, `$p` the
worker source directory, `$o` the new output directory and `$python`
the workspace interpreter. To regenerate the on-device kit and host
evidence use

```powershell
$sp = "$p/sparse"
$fast = 'staging/zero-next/hud-fast'
& $python -B "$p/stage.py" "$o/build02-v73" "$fast/A" "$o/ready" --symmetric
New-Item -ItemType Directory -Path "$o/final"
clang++ -std=c++17 -O3 -DRESIDENT_HEIGHT=1080 -Wall -Wextra -Werror -shared "$sp/host.cpp" -o "$o/final/sparse.dll"
$libs = @("$o/final/sparse.dll", "$z/../protect/adapter.dll")
$renderer = "$z/../render.exe"
& $python -B "$sp/ambiguity.py" @libs $renderer > "$o/final/ambiguity.json"
& $python -B "$sp/test_clips.py" @libs --fast $fast --reference "$z/fixture/reference.rgba" --glyphs staging/zerosr-resolve/monoD > "$o/final/local.json"
```

For each clip use `test_clips.py` with `@libs --renderer $renderer --clip <file>`
and save its JSON under `$o/final`. Use `native.rgba` in
`staging/zerosr-resolve/mw<route>-720-0` for fort, market, hud, snow,
ravine, shore, bridge and guild. Name the reports `mw<route>.json`.
Use `truth.rgba` in `game-720-0` through `game-720-11` under the same
root for `game-0.json` through `game-11.json`. Use the private F1 4K120
HEVC recording with `--seek 165,34` and `--seek 512,31` for `f165.json`
and `f512.json`. [summary.py](summary.py) takes `$o/final`. The SHA-256
of the concatenated 22 binary input digests in that script's order was
`e64b8722110816818331b332baed9e2ba7d34b8bb487165c79f0a9caf8bd237e`.

For the host worker checks use the parent replay commands with the
new binaries and `--fixture "$z/fixture" --sparse` on `check_host.py`.
Use the sparse library in place of the full adapter for this check.
All device runs, recordings, reports and binaries remain private.
