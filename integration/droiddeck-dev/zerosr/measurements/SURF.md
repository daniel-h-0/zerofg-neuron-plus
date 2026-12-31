# Surf · motion detail and rapid recovery · 31 December 2026 UTC

**[Wake](WAKE.md) uses Surf as its native control. Keep the
shipping profiles unchanged.** Surf improves all five primary measures in both directions on
the sharp 1.5× pan. Balanced still retains more aligned texture. Rapid
skips and camera acceleration still produce wrong phase decisions.

These are opt-in four-phase history changes. The GPU column runs the
GPU reconstruction shader under software Vulkan. The integer column
uses on-time worker replies. This experiment changes no network weights,
full-resolution fragment shaders, worker protocols or app defaults.

## Detail moving in either direction

The same 192 patches move at (+1.25, −0.5) output pixels per arrival
and then in the opposite direction in separate runs. Each run scores
12 moving arrivals at 1280 × 720 → 1920 × 1080 with 20% sharpening.
Image, adjacent, four-arrival cycle and fine errors are RMS in 8-bit
luma units. Contrast is the projection of the reconstructed texture
onto the target, with one ideal. The residual is the RMS left after
fitting that single gain. A smoother picture can have a smaller
residual, so use this as a diagnostic alongside the five measures.

| Direction | Route | Method | Image ↓ | Adjacent ↓ | Cycle ↓ | Fine ↓ | Contrast ↑ | Residual ↓ |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward | Both | Lab 13 Full | 4.83527 | 4.75549 | 4.79503 | 4.49949 | 0.27108 | 2.51413 |
| Forward | GPU | Balanced | 4.01170 | 3.49398 | 4.46531 | 4.11837 | 0.39026 | 2.68653 |
| Forward | GPU | Swell | 3.73799 | 2.90321 | 2.79344 | 3.90015 | 0.33759 | 1.92662 |
| Forward | GPU | Surf | 3.72896 | 2.88407 | 2.78812 | 3.88105 | 0.34434 | 1.94839 |
| Forward | Integer | Balanced | 3.98495 | 3.47993 | 4.44304 | 4.10418 | 0.40130 | 2.72956 |
| Forward | Integer | Swell | 3.70819 | 2.88188 | 2.76622 | 3.86449 | 0.34756 | 1.94387 |
| Forward | Integer | Surf | 3.70068 | 2.86319 | 2.75994 | 3.84655 | 0.35424 | 1.96658 |
| Reverse | Both | Lab 13 Full | 3.67292 | 3.49971 | 3.08377 | 4.04008 | 0.32735 | 2.11293 |
| Reverse | GPU | Balanced | 3.63807 | 3.59691 | 3.64218 | 3.93640 | 0.39906 | 2.45582 |
| Reverse | GPU | Swell | 3.48505 | 2.86771 | 2.31539 | 3.77659 | 0.35469 | 1.83006 |
| Reverse | GPU | Surf | 3.35661 | 2.81564 | 2.20025 | 3.71332 | 0.36871 | 1.82882 |
| Reverse | Integer | Balanced | 3.61656 | 3.57859 | 3.64217 | 3.92014 | 0.41022 | 2.50032 |
| Reverse | Integer | Swell | 3.46059 | 2.84826 | 2.31284 | 3.74093 | 0.36500 | 1.85128 |
| Reverse | Integer | Surf | 3.32882 | 2.79444 | 2.19352 | 3.67620 | 0.37950 | 1.85047 |

Relative to Swell, aligned contrast increases 1.92–2.00% forward
and 3.95–3.98% in reverse. Surf closes 12–13% and 32% respectively
of the remaining contrast gap, computed as (Surf − Swell) / (Balanced
− Swell). It still trails Balanced by about 11.7% forward and 7.5–7.6%
in reverse. Cycle error falls 0.19–0.23% forward and 4.97–5.16% in
reverse. Both directions beat Lab 13 Full on all five measures.

The forward residual rises 1.13–1.17%. The reverse residual falls
0.04–0.07%. Both stay below Balanced and Full. Check gradients and
regular patterns by eye. The residual alone cannot identify grain,
grid artifacts or ringing.

### Why the direction matters

The phase shader keeps a longer average of coherent velocity where
the flow tiles are sufficiently far apart and one component is fast.
The vertex shader adjusts confidence in the corrected history sample
gradually with the larger absolute component. The existing scale,
texture and motion checks still apply. Extending the filter regardless of the larger component
raised cycle error on the steeper forward diagonal. The component
test preserves Swell’s output there. Neither sign nor sheet index
selects a method.

On the steeper sheet 5 reverse (−1, +0.75), cycle error drops another
0.10–0.11% and aligned contrast rises 0.59–0.63% over Swell. On sheet 2
reverse (−1.25, +0.5), cycle error drops 1.14–1.21% but the contrast
increase is at most 0.013%. This leaves most of Swell’s small deficit
to Tide on that sheet. Both additional forward controls match Swell.
Keep these separate from the original six and expanded nine pans.

Only the fast sharp pan changes among those nine. Averaged inputs
including the reverse, 48 small-pan observations, 16 intermediate-size
replays, 36 delivery orders and 216 ratio checks at nine widths match
Swell exactly. Small targets exercise less of the spacing correction.
A full-resolution dynamic sweep around 1.5× remains necessary.

## Separating acceleration from a skip

At a two- or three-step displacement the camera could have sped up or
one or two projections could be missing. Surf keeps the established
pace through a short speed change when the current phase is retained
and the observed displacement is much closer to acceleration than
to either loss. During recovery it also tests a triple step at the
ordinary projection offset without revising a prior arrival. No skip
labels or expected phases reach the shader.

Each matched pair has the **same camera positions**. One changes the
projection clock to simulate missing pictures. The other advances the
clock normally. The five earlier sets have 32 mosaics each with three
pairs per mosaic. Three new sets use 24 mosaics each, with two pairs per
mosaic. Drift and Repeat change only the patches. Cross rotates the
velocities, changes the initial phase and tightens the bursts. The 864
new patch IDs do not overlap earlier disruption sets. They come from
the same Sintel collection. These are repeated measurements on mosaics,
not independent games.

### Did the method get both versions right?

Keep only pairs on which both methods had the correct phase before
the event on both clips. Count an arrival only when its two expected
phases differ. A method earns one success if **both** decisions are
correct. This rules out an apparent win from always assuming the
camera accelerated. First arrival uses the kept pair count as its
denominator. Both correct includes that first arrival. All arrows
show Swell → Surf.

| Patches | Pairs kept | First arrival | Arrivals with distinct phases | Both correct |
| --- | ---: | ---: | ---: | ---: |
| Paired | 78 / 96 | 55 → 55 | 533 | 306 → 343 |
| Held | 78 / 96 | 40 → 40 | 533 | 270 → 306 |
| Confirm | 87 / 96 | 48 → 48 | 593 | 335 → 362 |
| Final | 78 / 96 | 51 → 51 | 527 | 312 → 323 |
| Challenge | 78 / 96 | 56 → 56 | 533 | 331 → 345 |
| Drift | 42 / 48 | 27 → 27 | 299 | 167 → 187 |
| Repeat | 42 / 48 | 28 → 28 | 299 | 159 → 173 |
| Cross | 46 / 48 | 24 → 24 | 342 | 180 → 202 |

Across the three fresh sets, 130 of 144 pairs started cleanly.
Correct decisions on both versions rise from 506 to 562 of 940
eligible arrivals (53.8% to 59.8%). At the first affected arrival
both score 79 of 130. The gain comes from later recovery. On the five
older sets the corresponding counts are 1,554 → 1,679 of 2,719 and
250 → 250 of 399 at onset. Adjacent arrivals share history. Treat
these as counts, not independent statistical trials.

### All clips, including bad starts

The table includes every clip. Wrong after counts phase mistakes from
the event onward. A clean clip has none. Wrong at end counts clips
still wrong at the last arrival. RMS gives each clip equal weight
from the event onward. The integer worker answers on time throughout.

| Test | Clips | Wrong after | Clean clips | Wrong at end | Image RMS ↓ |
| --- | ---: | ---: | ---: | ---: | ---: |
| Established disruptions | 552 | 362 → 358 | 429 → 429 | 12 → 12 | 2.60747 → 2.59653 |
| Tide rapid patterns | 32 | 50 → 50 | 16 → 16 | 2 → 2 | 2.86150 → 2.86229 |
| Swell rapid patterns | 32 | 49 → 47 | 16 → 16 | 5 → 4 | 3.13960 → 3.09179 |
| Paired · skips | 96 | 165 → 157 | 48 → 48 | 11 → 10 | 3.23849 → 3.21313 |
| Paired · acceleration | 96 | 261 → 225 | 29 → 30 | 28 → 19 | 3.67075 → 3.47641 |
| Held · skips | 96 | 225 → 214 | 38 → 38 | 13 → 11 | 3.84169 → 3.83426 |
| Held · acceleration | 96 | 294 → 255 | 20 → 24 | 34 → 23 | 4.00509 → 3.78573 |
| Confirm · skips | 96 | 167 → 167 | 50 → 50 | 9 → 9 | 3.03869 → 3.03869 |
| Confirm · acceleration | 96 | 235 → 213 | 26 → 34 | 27 → 21 | 3.48152 → 3.53169 |
| Final · skips | 96 | 180 → 180 | 44 → 44 | 12 → 12 | 3.40292 → 3.40290 |
| Final · acceleration | 96 | 240 → 239 | 27 → 25 | 30 → 24 | 3.45151 → 3.45814 |
| Challenge · skips | 96 | 125 → 124 | 56 → 56 | 3 → 3 | 3.13622 → 3.13019 |
| Challenge · acceleration | 96 | 248 → 252 | 31 → 25 | 33 → 22 | 3.70694 → 3.74338 |
| Drift · skips | 48 | 77 → 79 | 25 → 25 | 5 → 6 | 3.03999 → 3.05902 |
| Drift · acceleration | 48 | 131 → 108 | 11 → 11 | 19 → 12 | 3.37982 → 3.18076 |
| Repeat · skips | 48 | 89 → 89 | 27 → 27 | 8 → 8 | 3.01795 → 3.01795 |
| Repeat · acceleration | 48 | 134 → 117 | 11 → 11 | 20 → 10 | 3.51503 → 3.36897 |
| Cross · skips | 48 | 82 → 83 | 26 → 25 | 5 → 5 | 3.12279 → 3.13371 |
| Cross · acceleration | 48 | 125 → 102 | 14 → 14 | 7 → 1 | 3.58421 → 3.37129 |

Across 144 fresh accelerations, mistakes fall from 390 to 327 and
wrong endings halve from 46 to 23. There are still only 36 completely
clean accelerations. Across 144 real skip sequences, mistakes rise
from 248 to 251. Drift 74 adds errors at 30 and 31 and Cross 42
adds one at 29. No fresh skip clip improves its count. Earlier paired
clips gave a more favorable impression, with skips down from 862 to
842 and acceleration from 1,278 to 1,184. Even there, Challenge
acceleration regresses from 248 to 252.

The four fewer mistakes on the 552 established clips all come from
Surge 13. The 32 Tide rapid clips keep their phase counts with a
slight RMS increase. On Swell’s 32 additional rapid clips, number 6
adds one mistake at 27 and clears the last three. None of these
averages makes rapid recovery ready for a default change.

### Isolating the two recovery changes

Both controls keep Surf’s sampling changes. **Pace** removes the
triple-speed check during recovery. **Triple** removes the rule that
preserves the previous speed through a brief acceleration. These
controls use the same 288 fresh clips and the same worker replies.

| Variant | Skip mistakes | Wrong at end | Acceleration mistakes | Wrong at end |
| --- | ---: | ---: | ---: | ---: |
| Swell | 248 | 18 | 390 | 46 |
| Pace | 251 | 18 | 379 | 27 |
| Triple | 251 | 19 | 375 | 46 |
| Surf | 251 | 19 | 327 | 23 |

Triple reproduces both fresh skip regressions. Pace avoids those
but adds three errors to Drift 26, which Surf avoids. On Repeat 51
Pace and Surf introduce five mistakes during acceleration. Disabling
either change does not improve the total skip count. The next test
should focus on an independent indication of a lost projection at
the first affected arrival and include stale or missing indications.
Keep this evidence separate from tests of late worker replies.

## Reproduce

Use Python 3.11+ with NumPy. From the ZeroSR integration directory
the first command verifies the [observations](evidence/temporal/recurrent-30/surf.json)
and their controls. For a redraw use the bank and binaries described
in [Swell](SWELL.md#reproduce), the same shader tools and fresh paths.

```sh
python3 temporal_bench/surf_results.py
python3 temporal_bench/recurrent_surf.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$surf"
python3 temporal_bench/surf_results.py --replay "$bank" "$worker" "$swell" "$surf"
```

The redraw covers Surf on the full-size pans and all disruptions,
plus Swell on the new pairs. The smaller pan, spacing, order and ratio
records are checked against stored controls. The public data contains
scores, phases, schedules and digests. Sintel © Blender Foundation,
www.sintel.org, CC BY 3.0.

### Rebuild the two diagnostic controls

Use a fresh directory for each source tree and binary. These are
host replays only. The native Surf build always includes both rules.

```sh
for rule in pace triple
do
  python3 temporal_bench/surf_results.py --stage-control "$rule" \
    --output "$root/$rule" --tools "$ndk/shader-tools/linux-x86_64"
  LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0 \
    sh "$root/$rule/temporal_bench/build_chain.sh" "$cpp" "$root/$rule-bin"
done
python3 temporal_bench/surf_results.py --replay-controls "$bank" "$worker" "$root/pace-bin" "$root/triple-bin"
```

## Native qualification

Offline Turnip compilation targeting Adreno 740 reports 24 registers,
four waves and no private loads or stores for all three fragment stages.
Phase instructions rise from 4,567 to 4,653. Full-resolution stages
stay at 4,551 and 4,679. These counts do not establish frame time.

The native trial uses DroidDeck `cc7a51d`, ZeroFG `1e4b887` and NDK
28.2.13676358. The Android sources reproduced the scored executable.
All four shader digests matched the linked modules. All 116 native
route tests passed. Independent DSP builds differed in bytes. Each
matched pair uses the same 16 shared files, including both DSP
architectures, from the reference. The phase and quad headers change.
Only the trial compositor and its probe differ between paired builds.

Before promotion, check the phase decisions on real rapid drops,
true acceleration and delivery stalls. Compare both routes with late
and missing replies, with generation on and off. Verify overlays,
cuts, full-size resolution changes, thermal behavior, presentation,
power and rollback. No package was signed or installed.
