# Integrated pacing (O78 and V82)

See the [Skyrim measurements and tradeoffs](droiddeck/README.md). The scorer
was checked against all 37 recorded windows (43,625 groups). The 9 ms setting
is the Adaptive policy. Pacing defaults to Off.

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
