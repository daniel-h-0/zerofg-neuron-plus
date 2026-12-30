# Prism · Moving detail and isolated skips · 30 December 2026

[Arc](ARC.md) follows up on the original six pans, averaged-input
stability and acceleration during apparent skips.

**Prism improves all five pooled sharp measures over [Lift](LIFT.md)
on both routes.** It also fixes Lift’s isolated phase miss. Balanced still
preserves more contrast. The first six pans lose some contrast and the
gain in skip recovery is one frame. For recovery alone, use the revised
phase rule with Focal reconstruction.

These are opt-in replays of jittered input at 20% sharpening on Mesa
llvmpipe. GPU means the continuous shader. Integer means the portable
quantized worker with on-time replies. The spatial networks, single-frame
paths, Android defaults and releases are unchanged. Device cost, precision,
power and late worker replies remain open.

## Sharp pans at 1.5×

Each pan tracks 192 Sintel patches for twelve frames at 720p → 1080p.
The first four columns are RMS errors in 8-bit luma codes. Lower is
better. Adjacent uses interpolated registration. Cycle compares the same
subpixel position four frames apart. Fine measures high-pass error.
Contrast projects displayed detail onto target detail, with one meaning
full amplitude. This avoids rewarding unrelated grain. See
[Glide](GLIDE.md) for the method. Sintel © Blender Foundation,
www.sintel.org, CC BY 3.0.

| All nine sharp pans | Image | Adjacent | Cycle | Fine | Contrast |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 5.290 | 4.350 | 4.521 | 4.998 | .3925 |
| Balanced GPU | 5.179 | 4.451 | 5.135 | 4.800 | .4789 |
| Lift GPU | 4.931 | 3.850 | 3.783 | 4.783 | .4253 |
| Prism GPU | 4.905 | 3.845 | 3.731 | 4.757 | .4311 |
| Balanced integer | 5.142 | 4.414 | 5.080 | 4.777 | .4845 |
| Lift integer | 4.896 | 3.820 | 3.735 | 4.753 | .4309 |
| Prism integer | 4.869 | 3.815 | 3.683 | 4.725 | .4366 |

Prism closes 10.8% of Lift’s remaining contrast gap to Balanced on GPU
and 10.5% on integer. Four-frame error falls 1.37% and 1.40%. The
adjacent differences are small, 0.13% and 0.11%. Each trajectory uses
different content. The nine pans informed selection and do not establish
a universal preference.

| Sharp subset | GPU cycle | GPU contrast | Integer cycle | Integer contrast |
|---|---:|---:|---:|---:|
| Original six, Lift | 1.766 | .3470 | 1.759 | .3644 |
| Original six, Prism | 1.750 | .3400 | 1.739 | .3563 |
| Vertical half-pixel, Focal | 4.006 | .4065 | 3.951 | .4073 |
| Vertical half-pixel, Lift | 4.023 | .4214 | 3.973 | .4225 |
| Vertical half-pixel, Prism | 3.979 | .4409 | 3.935 | .4420 |

All four errors improve across the first six despite the contrast loss.
The slower diagonal on sheet 6 gains both contrast and stability. On the
faster diagonal, sheet 4, the integer image error increases 1.40% and
contrast falls .3166 → .3013. On sheet 7 integer cycle increases 0.65%.

On the nine averaged pans, Prism gains contrast (.3288 → .3409 GPU
and .3419 → .3526 integer). Image, adjacent and fine errors decrease.
Cycle worsens by 0.70% and 0.77% to 1.585 and 1.592. Lift remains
useful when that periodic motion is most visible.

## Small patches

The 384 × 288 sweep uses twelve pairs of observations per width per
route, covering both footprints. These are percentage changes in RMS
error from Lift. Negative is better. The last column instead compares
cycle error to [Focal](FOCAL.md), before Lift’s regression.

| Input width | Route | Image | Adjacent | Cycle | Cycle vs Focal |
|---|---|---:|---:|---:|---:|
| 252 | GPU | −2.80 | −.78 | −5.67 | −1.09 |
| 256 | GPU | −2.45 | −.50 | −4.34 | −.61 |
| 260 | GPU | −4.16 | −.63 | −4.39 | +.11 |
| 252 | Integer | −3.00 | −.73 | −5.68 | −1.15 |
| 256 | Integer | −2.68 | −.56 | −4.29 | −.40 |
| 260 | Integer | −4.35 | −.69 | −4.36 | +.24 |

At widths 128, 192, 240, 272, 288 and 320, all 144 displays and stored
histories match Lift byte for byte. All 108 clips per route retain its
phases. The older 36 cadence controls retain its error locations.

**Check after fitting.** A separate 24 clips use 288 other training-split
tiles at width 256. Each footprint covers six velocities in both directions,
with different patches for each direction. Only the central 16 × 16 pixels
per patch are scored. All four errors decrease relative to Lift for
each route and footprint when pooled. The sharp contrast gain from the
nine large pans does not repeat.

| Small check | GPU cycle | Integer cycle | GPU contrast | Integer contrast |
|---|---:|---:|---:|---:|
| Sharp, Lift | 1.632 | 1.667 | .5383 | .5751 |
| Sharp, Prism | 1.627 | 1.661 | .5356 | .5705 |
| Averaged, Lift | .789 | .787 | .4321 | .4593 |
| Averaged, Prism | .761 | .759 | .4339 | .4591 |

## Recovery

The revised phase-only build uses [Focal](FOCAL.md) image reconstruction.
The full build also changes how the display and history are reconstructed.
Both use the same phase rule. Each of the 224 previously measured clips
has equal weight in recovery RMS. Counts start at the first disruption.

| Integer replay | Wrong frames | Affected clips | First RMS | Recovery RMS | End wrong |
|---|---:|---:|---:|---:|---:|
| Lab 13 Full | 1125 | 205 | 4.522 | 4.230 | 58 |
| Focal | 272 | 76 | 3.021 | 2.883 | 16 |
| Lift | 256 | 74 | 3.030 | 2.901 | 15 |
| Lift phase only | 256 | 74 | 2.999 | 2.862 | 15 |
| Prism | 255 | 73 | 3.016 | 2.881 | 15 |
| Revised phase only | 255 | 73 | 2.992 | 2.861 | 15 |

Only `skip 4` changes between the phase-only replays. Frame 22 now
recovers immediately and the clip matches Focal again. Split bursts
stay at 32 misses and stalls at six. Fifteen clips still end in the
wrong phase. Full Prism also raises RMS on the 16 extra missing-picture
clips from 2.772 to 2.775 relative to full Lift.

Forty additional clips compare one skipped picture with a sudden
two-step camera displacement while jitter advances normally. Each
motion uses distinct patches. The two phase-only builds agree byte for
byte across these controls. There are still 11 wrong frames in three
skip clips and 20 in five acceleration clips. This is evidence against
new errors on those inputs, with no demonstrated recovery gain there.
Keep these clips separate from the 224.

## What changed

- The phase rule can accept one extra projection when the raw motion
  substantially exceeds the expected step. It requires low spread, a
  reliable prior and a residual small relative to both speed and the
  steady-motion alternative. Omitting the speed bound gave up three
  frames on a split burst. The two-skip rule stays intact.
- History retention concentrates on slower diagonal motion. Faster
  vertical motion fades back toward Focal. The display retains extra
  gain for aligned samples and strong edges. The area window rises from
  .40 to .432 and falls from .456 to .50, retaining smooth scale changes.
- A second rank-five projection pairs 24 signed features with 16 context
  values. Four additional reads of neighboring history provide luma and
  curvature. The displayed correction is bounded by seven additional
  luma codes and fades in over local ranges of three to fifteen codes.
  This correction never feeds the next frame. The separate change to
  history retention does. The extra reads and arithmetic need profiling.

The fit used Lift traces on 18 large and 72 small training replays.
The large mosaics reuse the 768 strongest of 2,520 training tiles in
four shuffled groups of 192. The smaller views use twelve other tiles
per clip. A regularized least-squares solution initialized the factors
by SVD. L-BFGS optimized image, adjacent, cycle and high-pass errors
with a reward for correlated detail. Final motion gates were evaluated
on compiled output. The repository contains frozen factors and replay
observations. It does not include the training intermediates.

## Reproduce

The [observations](evidence/temporal/recurrent-30/prism.json) join Lift
by input hashes. The auditor checks program and shader source pins,
phase sequences, matched targets, clip membership and paired scores. Use Python
3.11+ with NumPy in the integration’s ZeroSR directory. For rebuilds
follow [Focal’s setup](FOCAL.md#replay) with the pinned NDK and software
Vulkan driver. Review archives omit build tools and trial factors.

```sh
python3 temporal_bench/prism_results.py
python3 temporal_bench/recurrent_prism.py "$out" --tools "$ndk/shader-tools/linux-x86_64"
python3 temporal_bench/recurrent_prism.py "$ctrl" --phase-only --tools "$ndk/shader-tools/linux-x86_64"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$out/temporal_bench/build_chain.sh" "$cpp" "$prism"
LIVE_REPLAY=0 ZERO_POST_MOTION=0 ZERO_REPLAY_CACHED=0 sh "$ctrl/temporal_bench/build_chain.sh" "$cpp" "$revised"
python3 temporal_bench/recurrent_subpixel.py "$bank" "$worker" "$prism" "$row" --route gpu --sheet 8
python3 temporal_bench/recurrent_reverse.py "$bank" "$worker" "$focal" "$lift" "$prism" "$check" --index 2
python3 temporal_bench/recurrent_pulse.py "$bank" "$worker" "$focal" "$phase" "$revised" "$clip" --index 3
```

Use fresh output paths. Build `$lift` and `$phase` as in
[Lift](LIFT.md#reproduce). Reverse indices 0–11 use sharp samples and
12–23 use averaged samples. Pulse indices 0–19 skip one picture and
20–39 preserve the jitter order during acceleration.
