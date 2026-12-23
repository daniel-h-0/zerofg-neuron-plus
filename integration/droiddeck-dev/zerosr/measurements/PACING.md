# Matching delayed frames and measuring pacing

> Measured with the older four-phase resolve. Since 21 December 2026 the default is the [accumulator](../TEMPORAL.md). What this page says about lost or rebuilt history does not describe it. The pacing itself is unchanged.

For setup see [Frame pacing](../app/README.md#frame-pacing).
For route selection see [Skyrim gameplay](SKYRIM.md).

## Delayed frames

For Adaptive at 40 fps with 720p → 1080p Grid Lite and the Standard
filter, the layer can tag the last eight publications. One swapchain
with image indices 0–6 fits the reserved word in the v1 ledger. It
contains indices, a generation and the previous receipt status. No
buffer handle crosses processes. Untagged frames use the existing path.

The compositor checks the drawn Wayland surface, attachment serial,
buffer and monotonic commit time. Consecutive repeats keep their serial.
A null or shared-memory attachment ends the DMA stream. Even a returning
buffer must start a new match.
If timing admits multiple images, a unique buffer match needs two
earlier, unambiguous observations with a matched preceding receipt.
Ambiguity discards temporal history. At startup, the first plausible
publication can bound the next search if it is still in the ring.
A full ring without a reliable starting point stays spatial until a
fresh chain or acknowledgment. Changing producer, swapchain or surface
resets the match. Only the latest publication can get a receipt.

### Evidence and limits

In nine paired 30 s Skyrim windows (t90), matching selected the original
frame on all 100 delayed reads. Premature receipts fell from 73 to zero
and unlocked groups from 84 to zero. Median first submission to Android
handoff stayed near 45.5 ms. Handoffs over 60 ms rose from 81 to 101,
including one extended backlog.

In 13 more pairs (t91), both variants identified all 229 late reads.
An experimental progress signal reduced handoffs over 60 ms from
220 to 32, with 197 control events in a single window. Handoff gaps
over 37.5 ms increased from 43 to 50. The progress signal is excluded.
These tests predate the repeat, surface and cold-start checks.

The guarded matcher in [t98](SKYRIM.md#frame-pacing-on-lite) exposed
a startup problem. The ledger filled before any frame was matched.
Every draw waited for an anchor, while a receipt required a match.
The result was persistent spatial reconstruction. It also occurred
after switching modes in play. Fixed does not require this match.
None of these tests measured scanout.

## Earlier Skyrim timing comparisons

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
[trace patch and scorer](#reproducing-the-original-timing-study).

## Reproducing the original timing study

The scorer was checked against all 37 recorded windows (43,625 groups).

Use a disposable copy of the 8283f43 compositor with this integration
and the lab headers applied. Keep its matching game layer unchanged.
The original run used workspace revision 4f54c13b. From `app/src/main/cpp/waylandcomp/src` apply
`patch --fuzz=0 -p1 < /path/to/order_integrated.patch` alone, then rebuild.
This is a separate diagnostic build. It records the output fence from the
sync file, with no GPU timestamp commands. It requires temporal Lite at
1280×720 to 1920×1080 and Neuron+ ×3. Confirm the source geometry, real
worker startup, zero manual lag and active phase detection in the session
logs. Keep the 40 fps cap and exclude setup, menu and warmup from timing.

With bench82 absent, capture Off, Fixed and Adaptive using the normal
lite_pacing options. V82 records the O78 serial, bench82 number, whether
the matching submission was armed, and the period in microseconds on a
successful receipt write (zero if absent). Fixed should write 16667 while
the layer maintains its explicit cap. Off should have no receipts. When
Adaptive is armed the compositor can offer 25000 through 26250. Receipt
writes cannot show which offers the layer accepted or how long it slept.

For experiments only, bench82=1 through 8 overrides the excess delay for
Adaptive on fresh, eligible observations above the original threshold.
In ms, let w be the input fence wait and d the positive change from the
last observation within 40 ms. Clamp each result to [0, 1.25].

| bench82 | Added period in ms |
|---|---|
| 0 | (w − 9) / 4 |
| 1 | (w − 11) / 2 |
| 2 | w − 12 |
| 3 | w − 10.5 |
| 4 | w − 13 |
| 5 | (w − 12 + d) / 2 |
| 6 | 1.25 when w ≥ 11.5, otherwise zero |
| 7 | (w − 10) / 4 |
| 8 | (w − 10.5 + d / 2) / 2 |

Run `python3 order_integrated.py trace.txt adaptive --variant 7`, or
substitute off, fixed or adaptive and omit --variant for production
settings. Use one steady window per file. The scorer accepts plain logs
or one MEASURED/FINISHED block. It checks the serial join, mode, lock,
period bounds and generated slots. It counts arrival and submission gaps
over 33⅓ ms separately from entry-to-fence times over 60 ms. A late
source can miss a delivery deadline even if its own group finishes fast.
Neither measurement covers an entire input-to-display cycle. Keep all
windows including those with cuts or intermittent loss of lock. Collect
new, interleaved samples for confirmation after screening variants.
Run `python3 -B -m unittest test_order_integrated` for the parser checks.
