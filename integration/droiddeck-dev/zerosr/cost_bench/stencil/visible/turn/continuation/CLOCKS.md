# Shortening a hold during acceleration

The [previous scheduler](PACED.md) can reserve an extra refresh for
inserts the adapter cannot submit. This occurs where the current
interval has already dropped to two ticks but the historical estimate
still describes 30 Hz. The new trial retains the submitted count,
advances both targets by one tick and recomputes phases against the
actual planned endpoints. Future capacity still uses the original
clock. A saved tick is not a free image.

The trial requires an aligned three-tick span with the first insert on
its second tick, a two-tick source interval within a quarter refresh,
one insert plus B, a normal request of two or more inserts, an explicit
hold and no previous late feedback. The first target after advancing
must leave at least 1.5 refreshes beyond predicted readiness.
The guarded version also requires 4.5 refreshes from issue to that
first target. At 120 Hz this reserves about 10.42 ms for generation,
16.67 ms for unexpected work and 10.42 ms for the compositor.
A longer GPU stall can exceed that reserve.

## Paired Android observations

The [first Android trial](clock-shorter.json) ran the initial version
without the 4.5-tick floor. Both arms used the same continued-turn
shaders. The binary called current is the earlier clock. The arc binary
changes the clock alone. Both ran twice per driver, in reversed order
on Turnip. Shader identities and deterministic forced camera pictures
were checked before and after the 25-picture source train. Each process
included four implicit and four paced runs of 24 groups.

For the 60 Hz section of a 30→60→30 transition, all medians below
are milliseconds from issue. The middle column replays the exact trial
source times, completion delays and adapter capacities through the
old clock. This separates clock effects from differences in alignment
and execution between processes.

| Driver | Actual control first / B | Old clock on trial times | Actual trial first / B | Earlier pairs |
| --- | --- | --- | --- | ---: |
| System | 43.34 / 51.68 | 45.78 / 54.11 | 40.86 / 49.19 | 10 of 16 |
| Turnip | 45.98 / 54.32 | 46.12 / 54.45 | 37.79 / 46.12 | 16 of 16 |

Only the 60 Hz section moved earlier. A moved first target retained
at least 23.51 ms after whole-group GPU completion on system and
27.68 ms on Turnip. The middle of a shortened pair now represents
phase 1/2 instead of 2/3 at the start of acceleration. Entering and
leaving the shorter schedule can change phases.

| 192 paced groups each | Ready | First eligible with lead | Planned first | Planned B | Below modeled lead | Empty ticks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| System control | 13.11 | 31.56 | 29.18 | 48.39 | 41 | 45 |
| System trial | 13.18 | 32.51 | 30.47 | 49.18 | 43 | 45 |
| Turnip control | 9.83 | 28.99 | 28.40 | 46.74 | 16 | 40 |
| Turnip trial | 9.80 | 26.32 | 26.32 | 46.62 | 10 | 40 |

Ready and targets are medians. The eligibility calculation uses one
refresh plus 2 ms from the fence and requires a tick after the
previous real picture. No group completed after its first target or
overran its own period. One system trial group completed after the
next source was due. On every return to 30 Hz, groups 14–16 supplied
one insert where three were needed. The system control also supplied
one of three on period 8 of the first jittered 30 Hz run. A replay at
identical times changed neither counts nor modeled shortfalls.
Advancing during acceleration can move a gap to the end of the run.
It does not fill the display. There is no swapchain or scanout
observation in this bench.

## Held timing challenges

The [earlier Android traces](clock-continued.json) and the new ones
give 1,536 paced groups. The reconstruction checks every recorded
first and last target, phase, count, hold and span before comparing
policies. Each replay uses source times relative to the observed
refresh grid. It estimates only the priming time, within 0.5 ms of
its nominal origin and on the same tick. The guarded version advanced
74 of the 128 accelerating groups by 8.33 ms. It never reduced a
submission count or increased a modeled shortfall in those traces.

The [clock controls](clock-controls.json) vary cadence, refresh offset,
feedback, image availability and discontinuities. Across 3,696 runs
of 192 periods, the initial and guarded versions moved 920 and 472
groups earlier, respectively. The guarded changes were confined to
jumps and hitches. The first randomized screen missed a failure.
Five further seeds brought **11 losses of modeled lead** under
injected 15 ms spikes in the initial version. The guarded version lost
none on these seeds or on five fresh seeds, covering 2,048,000 groups
and 244,785 advances. These are fixed-duration simulations.

## Guarded repeat and adoption

The [first guarded run](clock-guarded.json) kept the original start
convention. Across 16 accelerating pairs per driver on the guarded
arm, system had no eligible pair and Turnip had eight. The previous
clock on the Turnip arm's exact timestamps would have scheduled the
first insert at 46.70 ms and B at 55.03 ms, versus 42.56 and 50.89 ms.
The minimum margin after whole-group generation on the moved pairs
was 32.30 ms. A replay of the *control* clocks gives eight eligible
on system and none on Turnip. Refresh alignment matters.

The [aligned repeat](clock-aligned.json) changed only the origin of
the accelerating train in both processes. It aimed 1.25 ms into a
refresh. All eight observed origins were between 1.31 and 1.35 ms.
The same guarded source advanced all 16 accelerating pairs on each
driver. Replaying those same GPU timings with the previous clock
confirms a reduction of one refresh per qualifying pair. Replaying
the original control arms with the correction confirms the same
effect on those additional 32 pairs.

| Aligned trial, milliseconds | Previous plan first / B | New plan first / B | Minimum lead over actual completion |
| --- | --- | --- | ---: |
| System | 48.58 / 56.91 | 40.25 / 48.58 | 28.63 |
| Turnip | 48.58 / 56.92 | 40.25 / 48.58 | 31.88 |

Here are the all-group medians and residual supply limits across 192
groups per trial arm, including transitions, jittered 30 Hz ×4 and
jittered 40 Hz ×3 and ×4. The lead model is the same as above.

| Trial | Ready | First eligible with lead | Planned first | Planned B | Below modeled lead | Empty ticks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Original origin, system | 13.15 | 32.04 | 31.75 | 49.52 | 39 | 43 |
| Original origin, Turnip | 9.76 | 26.89 | 26.76 | 46.21 | 15 | 38 |
| Aligned, system | 13.14 | 31.42 | 30.63 | 48.58 | 42 | 42 |
| Aligned, Turnip | 9.80 | 26.24 | 26.23 | 44.07 | 14 | 37 |

On the measured trial arms, **436 of 448 requested inserts** were
scheduled each time. Periods 14–16 still supplied one insert out of
three on both returns to 30 Hz. The original-origin system control
also dropped two in jittered 30 Hz. A group on the original-origin
system trial and two on the aligned system control finished after
the next source was due during the transition. No group finished
after its own first target. Matched replays changed no submission,
gap or lead-failure counts. The experiment forced neither a visible
frame nor a presentation timestamp from the display.

The measured guard is now part of the existing optional GPU paced
groups build. The unpaced, fast-drop-only and Neuron+ routes keep
their previous source. The engine checksums distinguish new builds
from archived paired receipts. The [Android relinks](clock-links.json)
replaced the clock object on two verified source archives and linked
each with both dispatch and continued turns. Every name and type
matched the earlier full dynamic export tables, 1,472 and 1,453
respectively. The stock library, dependency and runtime checks passed
for all four. These binary checks cover host builds, separately from
the offscreen measurements above.

## Reproduction

Use the inputs from [the previous timing trial](PACED.md). The
[stager](shorter.py) accepts the exact earlier continued-turn binary
as the control. Add `--guard` to build the stricter candidate or `--aligned` for both aligned arms. For a
software check run `./arc-1080` inside its output directory, where
the worker opens `clip-1080.gz`. Android capture is separate. The
[review script](clock_audit.py) verifies both module sets, manifests
and timing traces without any connection.

```bash
python3 -B shorter.py "$ADAPTER" "$WORK/continued-arm" "$WORK/fold-arm" "$WORK/short-arm" --ndk "$ANDROID_NDK_HOME"
python3 -B clock_audit.py clocks "$ADAPTER" "$WORK/fold-host" | cmp - clock-controls.json
python3 -B clock_audit.py capture "$PACED_RUN" "$INCLUDE" continued | cmp - clock-continued.json
python3 -B clock_audit.py capture "$SHORT_RUN" "$INCLUDE" shorter | cmp - clock-shorter.json
python3 -B clock_audit.py capture "$GUARDED_RUN" "$INCLUDE" guarded | cmp - clock-guarded.json
python3 -B clock_audit.py capture "$ALIGNED_RUN" "$INCLUDE" aligned | cmp - clock-aligned.json
python3 -B ../test_periods.py
```
