# Selective counter protection for the paired 1080p worker

**Replay candidate only.** The fixed tally recovered most of the full pass's
error reduction on the saved SR sequence. Compass coverage is less reliable
when the text moves relative to the tile grid. The clip controls found no
benefit in unmodified gameplay. Keep the existing modes, app and ABI as they
are. The new code lives behind the lab's `--detail` build option. It runs
only in arm B for the midpoint of a mode 70 pair.

The [v73 hardware comparison](HARDWARE.md) is complete. The plain
Turnip replay retained 96/96 corrections in both orders at about
0.16 ms additional owner service per call. The one saved jittered
midpoint stayed unchanged.

## Hardware handoff

Use the two private v73 roots under
`staging/zerofg-npu-20261212/paired-phase/stroke-detail/balanced-ready/{A,B}`.
Only `neuron_fg/1080/libresident_skel.so` changes from the
[earlier sparse kit](README.md). The two new workers share one link and
differ only at the hidden enable byte. The old kit remains separate.
Other directories in stroke-detail contain exploratory variants.

| File | SHA-256 |
|---|---|
| v73 A | `0f5de568adcdd619c71b040a03c1722c1c810c8b7fc2a63c8ccf68c62fb70748` |
| v73 B | `17d57513ac6a3e0afa43f7fd3b75c72e95e9aafeb292d4bcb3c146a591e3d472` |
| `balanced-ready/SHA256SUMS` (20 files) | `4f3d635afec5e6efcc82f500ed161ad08ab240165a9160eb06c8e8c816a5f7a0` |
| v81 A, lab build | `3668719ab294bfa7c3faeb36077ecfdefe642523b47f5c7588b0e4c77151774a` |
| v81 B, lab build | `cb5aab87ec4d4d558f3920ebeb4ffdedb774db2d51dfb9d59c4f1e3f1709457b` |

Follow the [earlier replay commands](README.md#device-request) with
`$kit = "$base/stroke-detail/balanced-ready"`. Keep its same 32-frame
fixture and symmetric E909C55F context, original pinned probes, Turnip
1.7.0 and no early fold. Run A B B A. Start with the unpaced pair
`3-2-70`, then plain `npu60,npu60m69` with sequence readback, then
`npu60j` as the phase control. Require matched endpoints, no loss from
96/96 and unchanged mode 69. Compare FG and loop median and p95,
deadline misses and tail intervals against the matching A. Repeat in
reverse order if near the budget. The app and device have not been
changed for this test.

## The decision

The [old rule](README.md#how-it-limits-work) looked for the best
two-axis peak. A vertical digit can have strong horizontal contrast for
several pixels without any such peak. Losing the tile also loses four
pairs of evidence. [The new rule](select.h) sums horizontal ridge and
valley contrast above 12 on the existing quarter-resolution luma grid.
The center must agree within 16. A zone needs one to four tiles scoring
at least 96. The top two qualify if they reach 48. The same 36 tasks
can select at most 72 tiles, each 128×16. Age fits in existing padding.
Edits can start only on the fourth consecutive observation of a tile. Losing a tile, skipping a pair or breaking the
transaction discards continuity.

The original full-resolution five-frame test still decides each pixel.
A second check can veto a whole tile before any output write. There
must be at least six occupied rows and three distinct nonzero counts,
under 16 marks in every row and under 80 in total. In the current pair
at least four marks and 25–75% of the supported pixels must differ by
at least six green levels. Of these, at least a quarter must get brighter
and at least a quarter darker. This seeks antialiased edges against changing
scenery. Perfectly opaque stationary type can fail the check. These are
empirical thresholds. The approach has no way to prove a mark is UI.

HVX packs total and varying counts into one row sum, separately counts
the sign of change and skips reductions for cold slots. A count of 128
wraps the low seven bits and explicitly vetoes the patch. The seven
additional vectors use 896 bytes of local storage per active task before
compiler optimization. Pair identity, slot ownership, phase selection,
cut/reset, error returns, fences and cache handling are unchanged. No
network, extra RPC, VTCM request or GPU generation path was added.

## What changed in the saved sequence

These are **offline** results on the 12 real 1080p endpoints from
`hud-fast/A/run-51d524da14af4cb29ac53d98bb1f3f9b`. Only the 11 pairs
with both endpoints available are scored. Restart history at the first
available endpoint. The full scalar selector matches the recorded
protected worker once warm. Midpoint mean absolute RGB error is on a
0–255 scale. A severe error has at least one channel off by 64 or more.

| Eleven midpoints | No protection | Sparse B | Detail B | Full pass |
|---|---:|---:|---:|---:|
| Fixed tally ink | 43.39 | 43.04 | 37.88 | 37.38 |
| Compass ink | 53.88 | 48.76 | 48.30 | 45.54 |
| Tally ink pixels changed | 0 | 30 | 449 | 492 |
| Compass ink pixels changed | 0 | 509 | 557 | 823 |
| Severe errors fixed / added | 0 / 0 | 500 / 0 | 886 / 0 | 2,690 / 1 |

Detail B edited 1,112 pixels, all a subset of the full pass. RGB
absolute error increased at 16 pixels. The largest net 32×32 patch
regression was 0.028 levels. Moving caption, changing digits, cable
and fence saw no edits. Selected tiles per pair ranged from 12 to 16,
compared with 3 to 9 previously.

The [alignment test](challenges.py) circularly translates the same
readbacks and labels to 16 positions and replays both time orders from
cold. It isolates tile selection. It does not rerender the motion field
or give 32 independent scenes. Relative to sparse B the tally improved
in all 32 replays. Compass ink improved in 12 and regressed in 20.
Severe fixes on the tally went from 398 to 7,372 across those replays.
Compass fixes went from 10,536 to 9,164. Neither region gained a new
severe error. Moving text, changing digits, cable and fence stayed
untouched.

The scalar worker on eight bicubic pairs recovered less. Tally error
went from 43.13 to 41.25 (previously unchanged). Compass went from 51.29
to 47.89 (previously 45.87). It fixed 305 severe errors and added one,
compared with 355 and one for sparse B. The control matched the original
worker. The independent adapter matched all eight outputs. Cache flags
0, 2, 18 and 32, interrupted transactions, reset and close/reopen are
covered by the [host test](../host_test.cpp).

## False locks and missed opportunities

[Challenges](challenges.py) supplies a perfect midpoint to the selector
alone. Any change is erroneous. It exercises the extreme ambiguity of
motion by an entire pattern period. The algorithms receive no masks or
truth labels. Many of these cases informed the selection rule. The last
row adds fractional drift of 1/16 px per pair after selector development.

| Synthetic family | Probes | Sparse B failures / wrong pixels | Detail B failures / wrong pixels |
|---|---:|---:|---:|
| Dots, bars, angled lines and glyph-like shapes | 168 | 8 / 494 | 0 / 0 |
| Second placement and outlined shapes | 100 | 4 / 185 | 0 / 0 |
| Narrow pattern, alternate spacing | 280 | 67 / 5,929 | 0 / 0 |
| Whole pattern brightens | 280 | 18 / 1,145 | 0 / 0 |
| Alternating stripes brighten | 280 | 17 / 1,557 | 0 / 0 |
| Fractional movement | 280 | 34 / 1,750 | 0 / 0 |

With only a lower bound on brightness variation, the whole-pattern test
produced 4,074 wrong pixels. Adding an upper bound still let through
2,943 on the mixed test. Requiring both directions at one eighth left
53 wrong pixels on a diagonal lattice moving 44 px per pair. With the
actual scalar renderer that last failure caused 22 new severe errors
on pair index 3. Raising the minority share to one quarter cost 21
tally edits on the saved replay and closed this failure. Both sparse
and detail now make zero edits on the 28 rendered lattice pairs at
±42 and ±44. All 48 [earlier probes](ambiguity.py) also passed,
including the two compact patterns that fooled sparse B. Zero edits
means the guard leaves the renderer alone, including any errors it made.

**The strongest caveat is inactivity.** On the original 208 pairs from
22 clips, detail made zero edits. That gives up 30 severe fixes from
sparse B. Twelve more native OpenMW routes added 132 pairs without a
single change. Peak selected tiles were 6 across the 20 OpenMW routes,
21 on filtered gameplay and 19 on the two F1 windows. [Spatial
reconstruction](reconstruction.py) on those same F1 windows also
produced zero edits, with and without the added glyphs. Even the full
pass edited only five compass and 18 tally ink pixels on these two
added-glyph windows combined. Do not infer game-wide benefit, artifact
rates or live jitter behavior. The frame timestamps are not verified
game sample times. The old host shader and saved real replay have
different reconstruction paths.

## Additional four-worker dispatch in simulation

| Target and selector | Empty | Six tiles | 14 tiles | 72 tiles |
|---|---:|---:|---:|---:|
| v73 sparse B | 50,177 | 84,536 | 94,531 | 309,802 |
| v73 detail B | 40,686 | 74,457 | 96,730 | 322,838 |
| v81 detail B | 44,113 | 61,538 | 94,584 | 335,261 |

These are simulated core cycles for the additional pass only. [pool.cpp](pool.cpp) supplies the same
synthetic images and quarter grids to both variants. Columns report
pass 0, pass 4, median of 15–17 and pass 8. Six and 72 have one
observation each at full history. The control includes perfectly stable
columns that only sparse B paints. The 14-tile case uses two targets
per active zone, both eligible after warm-up. It approximates occupancy
on the saved replay. Detail cost 2.3% more at 14 tiles on v73.
In practice the two selectors also picked different numbers of tiles. Even matched work here cannot establish the impact on a
16.7 ms schedule, HTP overlap or image quality on Thor.

Host and QuRT simulation signatures agreed for pixels and state. The
32-word checksums can collide. The simulator still
emits the [known semaphore teardown warnings](../README.md#offline-results).
Both builds preserved the prior resident header, imported symbols and RPC
entry names. Only v73 is in the hardware kit. A v81 device needs a matching
runtime and hardware qualification.

## Reproduction

Use [the sparse setup](README.md#reproduction) with a fresh ignored
directory. This run uses `stroke-detail` as the root, `balanced` for
reports, `build06-v73` and `build06-v81` for skeletons and `sim07-v73`
and `sim08-v81` for pool tests. In WSL run

```bash
for arch in v73 v81; do
    bash "$p/build.sh" "$sdk" "$o/build06-$arch" --detail "$arch"
done
bash "$p/pool.sh" "$sdk" "$o/sim07-v73" --detail v73
bash "$p/pool.sh" "$sdk" "$o/sim08-v81" --detail v81
bash "$p/pool.sh" "$sdk" "$o/matched-v73" --matched v73
bash "$p/host_test.sh" "$o/build06-v73"
```

Run the same original/A/B host replay and cache comparisons as the
[parent experiment](../README.md#rebuild-locally) using these host
binaries, writing the three RGBA outputs to a new `balanced` directory.
On Windows the
following uses the same workspace Python, worker directory `$p` and
private worker-ab path `$z` as the earlier sparse experiment. Supply the
local F1 file as `$video`. Supply the original sparse comparison library from the previous lab or build it without `-DZFG_DETAIL=1`.

```powershell
$sp = "$p/sparse"
$f = "$o/balanced"
$fast = 'staging/zero-next/hud-fast'
$glyphs = 'staging/zerosr-resolve/monoD'
$phase = 'staging/zerosr-resolve/phase-dd'
$renderer = "$z/../render.exe"
$old = "$z/../stroke-cost/final/sparse.dll"
$libs = @("$f/sparse.dll", "$z/../protect/adapter.dll")
clang++ -std=c++17 -O3 -DRESIDENT_HEIGHT=1080 -DZFG_DETAIL=1 -Wall -Wextra -Werror -shared "$sp/host.cpp" -o "$f/sparse.dll"
& $python -B "$p/stage.py" "$o/build06-v73" "$fast/A" "$o/balanced-ready" --symmetric
& $python -B "$p/check_host.py" $f "$f/sparse.dll" --fixture "$z/fixture" --sparse
& $python -B "$p/score.py" host "$z/fixture" $glyphs "$f/A.rgba" "$f/B.rgba" > "$f/worker.json"
& $python -B "$sp/test_clips.py" @libs --fast $fast --reference "$z/fixture/reference.rgba" --glyphs $glyphs > "$f/local.json"
& $python -B "$sp/ambiguity.py" @libs $renderer > "$f/ambiguity.json"
foreach ($test in 'alignment','development','extra','narrow','shaded','mixed','fractional','rendered') {
    & $python -B "$sp/challenges.py" $test $old "$f/sparse.dll" $fast "$z/fixture" $glyphs --renderer $renderer > "$f/$test.json"
}
& $python -B "$sp/reconstruction.py" @libs $renderer $phase $video $glyphs "$f/resolve.json"
```

Use `test_clips.py` for the same 22 sources and naming as the earlier
experiment, plus the native OpenMW routes ash, canal, canton, garden,
hall, isle, mushroom, port, quay, ruin, tower and trade. Keep the
`mw` prefix on report names. The digest of the 34 concatenated endpoint
hashes in [check_detail.py](check_detail.py) order is
`fb12c8ea2d71df0268003524041a5fd0604702a87b71eb49978dd372c3f21fbf`.
Run `& $python -B "$sp/check_detail.py" $f` and the earlier
`summary.py` on those reports. Inputs, binaries, rendered images and
result JSON stay in private staging. Linker layout can vary between
builds. Verify the one-byte difference for each newly linked pair.
