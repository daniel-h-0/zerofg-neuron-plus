# Lark · 31 December 2026 UTC

**Next trial.** [Kestrel](KESTREL.md) adds a signed motion network, checks
reverse 702p, and tests real three-picture losses against matching
changes in speed. The measurements below refer to Lark.

**Keep the released defaults.** Lark is a native-only trial for the
four-phase path. It gets a little closer to Balanced’s sharp contrast
in both directions at 1.5× while improving all four motion errors against
[Wren](WREN.md). Two 42 and Three 42 now both pass. The remaining
contrast gap, recovery exceptions and device cost still matter.

## What to compare

All measurements here are host replays using software Vulkan, four jitter
phases and 20% sharpening. GPU names the shader path. Integer uses the
reference worker with on-time replies. The quality changes are in the
compositor shared by both paths. No single-frame weights, accelerator
graphs, history layout, installed software or default selection changed.

* **Wren → Smooth** isolates the low-range display correction. The earlier
  56 motion results now have a full set of matched controls. All 216
  ratio, 36 order, 48 reverse, 16 spacing and 2,676 disruption results
  match Wren exactly. The disruption replays use small patches and the
  integer route. They do not measure full-screen temporal stability.
* **Smooth → Lark** keeps Wren’s rank-two projection, direction check and
  clamp of six luma codes. It scales the learned residual by up to 18%
  using the existing local contrast signal. The four aligned luma taps, weighted
  by validity, contribute up to 40% in low-range areas, up from
  18% in Smooth. This contribution fades between three and ten codes.
  The phase search also changes. Neither display adjustment feeds history.

## Detail and grain

The two sharp pans move the same 192 validation patches by (+1.25, −0.5)
output pixels per arrival and the exact reverse, from 1280 × 720 to
1920 × 1080. Contrast measures fine detail aligned with the target.
Error changes compare Lark with Wren. Lower error is better.

| Pan | Route | Balanced | Wren | Lark | Image | Adjacent | Cycle | Fine | Residual |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward | GPU | .39026 | .36315 | .36381 | −.027% | −.080% | −.037% | −.062% | +.052% |
| Forward | Integer | .40130 | .37204 | .37272 | −.023% | −.076% | −.019% | −.064% | +.050% |
| Reverse | GPU | .39906 | .39084 | .39164 | −.083% | −.093% | −.070% | −.077% | +.078% |
| Reverse | Integer | .41022 | .40110 | .40187 | −.080% | −.091% | −.070% | −.074% | +.074% |

Lark closes **2.3–2.4% forward and 8.5–9.8% in reverse** of Wren’s
remaining contrast gap. It still trails Balanced by 6.8–7.1% forward
and 1.9–2.0% in reverse. On these four rows it beats Balanced and
Lab 13 Full on image, adjacent, cycle and fine error. This comparison
reuses known development examples. The small gains need visual review.

Check individual pictures as well as the mean. In each sharp forward
run, contrast rises on 11 of 12 pictures, holds on one and never falls.
Image error falls on nine, holds on one and rises on two by up to .14%.
In reverse, six gain contrast and six tie. No picture loses image
accuracy in reverse. Four of eight forward cycle comparisons get worse
and three of eight reverse comparisons get worse, by up to .26%.

* On the original six sharp pans, contrast increases about .044%
  and all four pooled errors decrease on both routes. The same four
  errors improve on both nearby input sizes, 1248 × 702 and 1312 × 738,
  in both directions. These are fixed sizes. Lark beats Balanced on
  the four errors for three of these four paths per route. **Reverse
  1248 × 702 remains a blocker.** Image error is 5.66–5.79% higher,
  adjacent 3.31–3.69%, cycle 3.62–3.91% and fine 2.44–2.65%. Balanced,
  Wren and Lark all recover the same phase sequence here.
* On the averaged versions of the two 720p pans, cycle error falls
  .24–.42%. Image, adjacent, fine and residual errors also decrease.
  Contrast decreases .011–.049%.
* The sharp residual column measures unaligned texture over the whole
  sheet. Its slight increase would be easy to miss using only the
  flat-area test below. Stronger high-contrast gain and larger refits
  did not reliably preserve motion quality on both input filters.

Smooth-area RMS uses 6,086,355 target pixels per row and route, chosen
where the center and its four direct neighbors span at most three codes.
It measures local high-frequency error in 8-bit luma. See the
[grain calculation](../temporal_bench/wren_grain.py).

| Input | Pan | GPU Wren → Smooth → Lark | Integer Wren → Smooth → Lark |
| --- | --- | --- | --- |
| Sharp | Forward | .43924 → .43677 → .43453 | .43883 → .43629 → .43407 |
| Sharp | Reverse | .43107 → .42950 → .42789 | .43084 → .42930 → .42769 |
| Averaged | Forward | .44517 → .44293 → .44103 | .44490 → .44264 → .44068 |
| Averaged | Reverse | .44444 → .44196 → .43966 | .44418 → .44164 → .43932 |

All eight scores drop by .73–1.09% against Wren. A separate check
looks for a grid that repeats every three output pixels at 3:2 scaling.
It takes non-overlapping 3×3 blocks spanning at most three target codes.
For each tile and frame with at least 32 such blocks, it averages error by
position within the block, subtracts the mean across the nine positions
and scores their RMS. This preserves a repeated pattern even if its
alignment changes between tiles.

Across 1,929 eligible tile-frames per row, pattern RMS falls .21–.43%.
The 95th percentile increases on three reverse comparisons, by at most
.07%. For example, the sharp reverse GPU tail goes from .21379 to .21391
luma codes. This is a diagnostic on controlled motion. It cannot rule
out a visible grid on a real sky or a different repetition period.

## Recovery

Two 42 and Three 42 share a mosaic and camera step. The first loses
two pictures, the second loses three. Their partners, Two 43 and
Three 43, cover the same motion on the normal clock. On a four-phase
sequence, three losses bring the next arrival back to the last grid.
A two-loss jump lands on a different grid.

Lark keeps a plausible same-grid match when its cost is within 4%
of the alternative three-tick displacement and the other evidence
agrees. To overturn a two-loss vote in favor of acceleration, the
faster fit must beat both the same-grid and two-loss candidates.
For an aligned estimate, acceleration must beat the two-loss
cost by more than 6%. Off axis it needs a 10% advantage, reduced
to 8% if acceleration also beats the same-grid cost by over 25%.
A strict 10% off-axis margin lost Sound 31. Restoring the older
6% margin for every strong match lost Two 42 and Drift 18. With
one history sample, geometric agreement alone can no longer defer a
slip. A rejected version lost Rotate 75, Passage 59, Channel 93 and
Sound 35. All four stay clear in the retained build.

On the 2,676 earlier clips, Wren and Smooth miss 3,929 phases from
the event onward. Lark misses 3,911. Clean recoveries rise from
1,440 to 1,445. All 238 wrong final votes remain. These are the
only differences in wrong phases. No new miss appears in this run.

| Clip | Event | Misses removed | Misses left |
| --- | --- | --- | --- |
| Two 42 | Two skipped pictures | 25 | None |
| Three 43 | Speed change without a skip | 25–29 | None |
| Passage 101 | Speed change without a skip | 23–25 | None |
| Drift 18 | Two skips and further losses | 22–24 | None |
| Fresh 11 | Repeated skips | 24–28 | 20–21 before event |
| Fresh 23 | Split burst | 24 | 25 |

Two 43 and Three 42 stay clean. On the original 242 genuine three-loss
clips, the 329 misses remain. The improvement is on their matching
accelerations, from 242 to 234 misses. Fresh 11 has three separate
losses and does not count toward genuine triples. Fresh 7 keeps misses
23, 25 and 28. Held 30 still misses the first affected arrival, frame 23.
Advance 59 misses 20 and 21 before the event and Channel 55 stays clean.

All 316 ratio, order, reverse and spacing results match Wren on their
respective controls. They sample fixed input sizes and cadences.

### Do the gains carry over?

[Doublet and Triplet](../temporal_bench/lark_control.py) add 32 mosaics,
each replayed at both loss lengths and their two matching speed changes.
All four versions start with the same pictures. The 384 distinct patch
IDs are outside the detail fit and the Two and Three sets. All 384
appeared in other earlier disruption tests. These are new arrangements
and trajectories of familiar content.

All three methods return identical scores, images and phase decisions
on these 128 clips. Excluding the one pair per length with errors before
the event leaves 31. To get credit both clocks must be right on the
same arrival while the expected phases differ.

| Loss count | Correct on both at onset | Correct on both from onset |
| --- | ---: | ---: |
| Two | 15 / 31 | 226 / 276 |
| Three | 8 / 31 | 205 / 276 |

No clip in this set ends on the wrong phase. First-arrival recognition,
especially after three losses, remains the larger problem.

## Phase cost

The [phase change](../temporal_bench/recurrent_lark.py) shares the
same-grid, normal-clock and two-skip comparisons across disputed and
ordinary votes. It checks the lateral displacement before requesting
more matches. Each match costs 96 pairs of luma reads. The scattered
change scan stops after a group of four once at least 20 points differ.
The remaining decisions only test zero or thresholds up to 20.
The 40 motion tiles still contribute in their original order.

The [sample counter](../temporal_bench/lark_cost.py) instruments one
extra diagnostic texel. It never feeds the phase state. Across 32
matched clips from Two and Three and all 128 Doublet and Triplet clips,
all 320 instrumented observations
match the ordinary phase strings, image hashes and scores.

| Shader work across 4,000 votes per method | Wren | Lark |
| --- | ---: | ---: |
| Change scan samples | 153,600 | 87,416 |
| Complete luma matches | 175 | 153 |
| Scan plus match samples | 187,200 | 116,792 |
| Largest single vote | 1,192 | 984 |

That is **37.6% fewer samples within these two searches**. Counts are
per logical invocation summed across voted frames. The original
32 clips saved 35.8% and the additional 128 saved 38.1%. They exclude the
unchanged tile scan and other passes. They measure source-level calls,
which a driver may execute differently. Short histories can require
two additional matches to distinguish a slip from a speed change.

Offline Turnip counts for Adreno 740, excluding vertex work. Each
program reports zero private loads and stores. The fragment count is
static. These numbers do not predict frame time or energy.

| Stage | Wren | Smooth | Lark | Lark registers | Lark max waves |
| --- | ---: | ---: | ---: | ---: | ---: |
| Phase | 6,016 | 6,016 | 5,111 | 24 | 4 |
| Display | 4,665 | 4,658 | 4,670 | 24 | 4 |
| Debug display | 4,619 | 4,627 | 4,631 | 37 | 2 |

Phase instructions drop 15.0%. The display adds five over Wren.
Reusing the existing contrast calculation avoided a separate smoothstep
that took the display to 4,742 instructions in a pilot. The display runs
at output resolution and the phase vote runs on eleven texels. Adding
their instruction counts would give a misleading cost estimate.

## Release checks

The unsigned native build uses DroidDeck `cc7a51d`, ZeroFG `1e4b887`
and NDK 28.2.13676358. The Android compositor contains the four pinned
modules. The quad matches Smooth. Only phase and the two arbitrary-ratio
fragments change. All 116 route tests pass. The native preflight compares
matched copies with the same reference worker files and checks both
measurement records. It does not establish bit-identical independent
worker builds.

Before promotion, check real gradients and edges blind against Balanced
and Wren, exercise resolution changes and late replies on each route,
and measure mobile presentation time, power and thermal behavior. Treat
the loss cases above as regression tests. No signed package or release
is part of this experiment.

## Reproduce

Use the [Wren setup](WREN.md#reproduce), including both Wren and Smooth
replays, the patch bank, pinned worker and software Vulkan driver. Use
fresh paths from the ZeroSR integration directory. The compact
[evidence](evidence/temporal/recurrent-30/lark.json) contains scores,
schedules, work counters and identities. It contains no game captures.

```sh
export LIVE_REPLAY=0 ZERO_POST_MOTION=0 REPLAY_DRIVER=0
python3 temporal_bench/lark_results.py --check-training "$bank"
python3 temporal_bench/recurrent_lark.py "$lark_src" --tools "$tools"
sh "$lark_src/temporal_bench/build_chain.sh" "$cpp" "$lark"
python3 temporal_bench/lark_results.py --replay "$bank" "$worker" "$wren" "$smooth" "$lark"
python3 temporal_bench/lark_results.py --grain "$bank" "$worker" "$wren" "$smooth" "$lark"
for method in wren lark; do
    python3 temporal_bench/lark_cost.py stage "$method" "$method-counter" --tools "$tools"
    sh "$method-counter/temporal_bench/build_chain.sh" "$cpp" "$method-trace"
done
python3 temporal_bench/lark_cost.py replay "$bank" "$worker" ./wren-trace ./lark-trace
```

Sintel © Blender Foundation, www.sintel.org, CC BY 3.0.
