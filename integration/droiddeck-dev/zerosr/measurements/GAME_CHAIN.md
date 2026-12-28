# ZeroSR and Neuron+ in the same game

## 28 December 2026 · AYN Thor, private build 66

**A real pan kept all 228 source IDs and still delivered only 146
complete, corrected motion triples.** All three frames in each of those
triples had signals on consecutive refreshes. The longest uninterrupted
chain was seven. Matching the right attachment matters, and so does the
time available to reconstruct and interpolate that picture.

[48 windows and build hashes](evidence/game-pair-66.json) ·
[Table generator](../suite/panel/delivery_table.py)

Build `0691b62db2d1` used continuous GPU ZeroSR and Neuron+ 70 for
generation. Both output paths keep generation on the NPU. This repeats
the Skyrim road at 1280×720 to 1920×1080. There were 43,685 new draws
in 1,250.05 s. Peak GPU temperature was 86.0 °C. Only `base40` and
`again30` met the dock power conditions, at 8.52 and 7.79 W. Neither
delivered any complete motion groups. Each temporary game limit
returned to 40. The saved setting stayed at 40 throughout.

Selected windows below retain their observation order. Runs require
consecutive refreshes within 100 µs. Useful adds the correction and,
where enabled, a recorded motion pass. A corrected real draw can
survive even when the compositor refuses a temporal label. Label age
starts at publication and ends at the first matched signal. It cannot
measure end-to-end input latency. Free means zero queue allowance.
The other windows allow 25 ms.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Label ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| base40 | 40 ×3 | normal + tags + ring | 39.98 | 909/909 | 0 | 0 | 39.98 | — |
| ring | 40 ×3 | normal + motion + tags + ring | 39.99 | 1,151/1,151 | 0 | 0 | 39.99 | — |
| baseback | 40 ×3 | normal + tags + ring | 39.62 | 903/905 | 877 | 877 | 117.45 | 118.5 |
| backl | 40 ×3 | normal + motion + tags + linear | 33.92 | 975/976 | 778 | 551 | 93.77 | 181.4 |
| backr | 40 ×3 | normal + motion + tags + ring | 33.26 | 958/959 | 722 | 499 | 92.02 | 185.7 |
| backr2 | 40 ×3 | normal + motion + tags + ring | 33.00 | 947/950 | 753 | 543 | 91.45 | 186.6 |
| backl2 | 40 ×3 | normal + motion + tags + linear | 33.90 | 976/977 | 810 | 566 | 93.59 | 180.9 |
| linear30 | 30 ×4 | normal + motion + tags + linear | 29.99 | 957/957 | 0 | 0 | 29.99 | — |
| ring30 | 30 ×4 | normal + motion + tags + ring | 30.00 | 952/952 | 952 | 952 | 120.00 | 103.0 |
| again30 | 30 ×4 | normal + motion + tags + ring | 29.99 | 951/951 | 0 | 0 | 29.99 | — |
| repeat30 | 30 ×4 | normal + motion + tags + linear | 30.00 | 952/952 | 0 | 0 | 30.00 | — |
| ring60 | 60 ×2 | normal + motion + tags + ring | 34.35 | 988/988 | 101 | 56 | 64.50 | 176.8 |
| linear60 | 60 ×2 | normal + motion + tags + linear | 34.43 | 991/992 | 291 | 187 | 64.70 | 170.3 |
| repeat60 | 60 ×2 | normal + motion + tags + linear | 34.24 | 985/985 | 147 | 98 | 64.53 | 177.2 |
| again60 | 60 ×2 | normal + motion + tags + ring | 33.78 | 969/971 | 64 | 51 | 63.49 | 182.3 |
| free | 40 ×3 | normal + motion + tags + ring + free | 33.65 | 902/902 | 730 | 491 | 92.58 | 185.3 |
| free2 | 40 ×3 | normal + motion + tags + ring + free | 39.99 | 1,070/1,070 | 0 | 0 | 39.99 | — |
| bare | 40 ×3 | normal + motion + ring + free | 35.97 | 1,033/1,035 | 1,027 | 778 | 109.88 | 159.5 |
| bareb | 40 ×3 | normal + motion + linear + free | 36.50 | 1,050/1,051 | 1,044 | 824 | 110.78 | 158.6 |
| looseb30 | 30 ×4 | normal + motion + linear + free | 30.00 | 837/837 | 837 | 837 | 119.98 | 101.7 |
| loose30 | 30 ×4 | normal + motion + ring + free | 29.99 | 833/833 | 832 | 832 | 119.93 | 106.3 |
| loose302 | 30 ×4 | normal + motion + ring + free | 29.99 | 832/832 | 831 | 831 | 119.92 | 109.9 |
| looseb302 | 30 ×4 | normal + motion + linear + free | 29.85 | 829/829 | 828 | 809 | 119.89 | 103.9 |
| loose60 | 60 ×2 | normal + motion + ring + free | 34.71 | 863/866 | 142 | 78 | 70.90 | 158.7 |
| looseb60 | 60 ×2 | normal + motion + linear + free | 34.93 | 866/868 | 19 | 10 | 70.71 | 160.8 |
| looseb602 | 60 ×2 | normal + motion + linear + free | 35.22 | 872/873 | 60 | 37 | 71.45 | 157.6 |
| loose602 | 60 ×2 | normal + motion + ring + free | 34.79 | 860/862 | 84 | 42 | 70.63 | 159.4 |
| center | 40 ×3 | normal + center + ring + free | 39.99 | 831/832 | 830 | 830 | 119.91 | — |
| bbase | 40 ×3 | normal + tags + linear | 39.98 | 1,070/1,070 | 17 | 17 | 41.25 | 77.2 |
| base | 40 ×3 | normal + tags + ring | 39.38 | 1,055/1,056 | 1,023 | 1,023 | 116.48 | 119.1 |
| warm | 40 ×3 | normal + motion + tags + ring | 33.36 | 960/961 | 775 | 548 | 92.15 | 183.3 |
| end40 | 40 ×3 | normal + motion + tags + linear | 33.38 | 962/962 | 749 | 528 | 92.59 | 184.3 |
| pan40 | 40 ×3 | normal + motion + tags + linear | 33.27 | 226/228 | 190 | 146 | 92.81 | 183.7 |

* **30 ×4.** In the four guarded motion windows after the centered
  reset, only `ring30` worked. All 952 inputs formed one verified chain.
  The other three held the input rate but lost the labels. With the
  receipt wait and tags both off, all four later runs produced at least
  119.89 signals/s, with 3,309 useful groups in 3,331 opportunities.
  Those labels lack attachment proof. Two settings changed together.
* **40 ×3.** Initially all 4,605 guarded motion draws across four
  windows lacked a verified identity. In the warm four-window repeat
  from `backl`, 3,718 of 3,862 draws locked, 2,477 recorded motion and
  2,159 formed useful triples. The later unguarded group from `bare`
  had 3,109 useful triples in 4,143 opportunities at 36.0 new frames/s.
  The last real pan ran with tags and a 25 ms queue. Of 228 matched
  inputs, 159 recorded motion and 190 formed consecutive triples,
  leaving 146 satisfying both checks. Their 92.81 signals/s include
  other groups too. The 183.7 ms median label age is a further cost.
* **60 ×2.** From `ring60` through `again60` there were 3,717 locks
  but just 392 useful pairs over 3,936 opportunities at 34.2 new
  frames/s. The four unguarded windows from `loose60` reached
  70.63–71.45 signals/s, with only 167 useful pairs over 3,469
  opportunities. Removing the wait did not recover a 60 fps source.
* **Guard behavior.** In `base40`, after a matched publication at
  5110 and attachment 5124, three heads were already newer than their
  respective commits. At head 5113 the serial advanced again to 5128.
  The new count exceeded the number of available publications.
  Clearing the guard on a timer would risk reusing the wrong phase.
  Keep this failure separate from late rendering and cold compilation.
  The private per-present ticket route can test that distinction.

## 28 December 2026 · AYN Thor, private build 64

**At 40 → 120 the two warm linear windows delivered more corrected
triples than the surrounding ring windows.** Linear delivered 602
of 2,163 and ring 421 of 2,155. More than 99% of draws retained
identity in each of the four windows. Neither sustained the requested
rate with motion and continuous correction together. A later warm
pair gave only 15 useful triples on ring and five on linear.
Keep both paths available for testing.

[23 windows and build hashes](evidence/game-pair-64.json) ·
[Correction decisions](evidence/game-bound-64.json) ·
[Table generator](../suite/panel/delivery_table.py)

Build `0691b62db2d1` pairs NPU ZeroSR and Neuron+ 70 with the native
blit trial. Both settings use Neuron+ for generation. Linear blits
the completed output plane. The same Skyrim road at 1280×720 to
1920×1080 produced 23,283 new frames over 632.61 s. The GPU peaked
at 85.6 °C. The four eligible USB readings (7.45 to 9.56 W) all
came from windows with no useful motion groups. Temporary rate
changes returned to 40 and the saved limit remained 40.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Real ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| guard40 | 40 ×3 | normal + tags + ring | 39.99 | 871/871 | 871 | 871 | 119.97 | 94.0 |
| ring | 40 ×3 | normal + knots + motion + tags + ring | 39.92 | 0/1,146 | 0 | 0 | 39.92 | 45.5 |
| linear | 40 ×3 | normal + knots + motion + tags + linear | 39.94 | 0/1,156 | 0 | 0 | 39.94 | 45.4 |
| linear2 | 40 ×3 | normal + knots + motion + tags + linear | 39.99 | 0/1,149 | 0 | 0 | 39.96 | 53.8 |
| ring2 | 40 ×3 | normal + knots + motion + tags + ring | 39.99 | 0/1,149 | 0 | 0 | 39.99 | 37.3 |
| prime | 40 ×3 | normal + knots + motion + ring | 36.67 | 137/618 | 552 | 134 | 102.59 | 139.4 |
| wring | 40 ×3 | normal + knots + motion + tags + ring | 38.65 | 220/1,076 | 1,014 | 212 | 112.05 | 155.6 |
| wlinear | 40 ×3 | normal + knots + motion + tags + linear | 38.86 | 305/1,078 | 1,021 | 293 | 113.15 | 148.3 |
| wlinear2 | 40 ×3 | normal + knots + motion + tags + linear | 38.99 | 321/1,085 | 1,031 | 309 | 113.67 | 145.6 |
| wring2 | 40 ×3 | normal + knots + motion + tags + ring | 38.80 | 213/1,079 | 1,018 | 209 | 112.47 | 153.7 |
| linear30 | 30 ×4 | normal + knots + motion + tags + linear | 30.00 | 900/954 | 881 | 851 | 113.10 | 136.9 |
| ring30 | 30 ×4 | normal + knots + motion + tags + ring | 30.00 | 0/952 | 0 | 0 | 30.00 | 45.5 |
| again30 | 30 ×4 | normal + knots + motion + tags + ring | 30.00 | 1/952 | 0 | 0 | 30.00 | 45.5 |
| repeat30 | 30 ×4 | normal + knots + motion + tags + linear | 30.00 | 0/951 | 0 | 0 | 30.00 | 45.5 |
| guard60 | 60 ×2 | normal + tags + ring | 45.48 | 5/994 | 992 | 5 | 90.87 | 119.7 |
| ring60 | 60 ×2 | normal + knots + motion + tags + ring | 35.71 | 9/891 | 94 | 6 | 65.17 | 170.4 |
| linear60 | 60 ×2 | normal + knots + motion + tags + linear | 36.60 | 3/907 | 104 | 1 | 66.37 | 168.3 |
| repeat60 | 60 ×2 | normal + knots + motion + tags + linear | 36.04 | 0/895 | 124 | 0 | 65.43 | 170.2 |
| again60 | 60 ×2 | normal + knots + motion + tags + ring | 36.21 | 0/897 | 106 | 0 | 65.36 | 169.8 |
| bknots | 40 ×3 | normal + knots + tags + linear | 39.98 | 1,156/1,156 | 1,154 | 1,154 | 119.88 | 95.6 |
| knots | 40 ×3 | normal + knots + tags + ring | 39.97 | 1,022/1,153 | 1,145 | 1,014 | 119.64 | 112.2 |
| warm | 40 ×3 | normal + knots + motion + tags + ring | 35.09 | 35/1,085 | 880 | 15 | 92.67 | 166.4 |
| end40 | 40 ×3 | normal + knots + motion + tags + linear | 35.35 | 11/1,089 | 888 | 5 | 93.80 | 164.5 |

* The warmed 40 fps ring windows recorded median queue-to-work waits
  of 23.33 and 22.17 ms. Linear gave 20.35 and 18.57 ms. Median time
  from work start to fence return stayed between 12.38 and 12.64 ms.
  At the correction decision 1,428 ring and 1,302 linear calls were
  still waiting for the fence. This is a shared-path observation.
  It cannot isolate how much latency the output copy adds.
* The cold switch after `guard40` spent about 2.57 s recording a
  matched source. The next fresh evidence had one more publication
  than attachment. The guard then missed all 4,600 corrections across
  the first four motion windows. The unguarded priming run lacks
  identity proof. Read the warm comparisons separately.
* At 30 → 120 the first window delivered 851 useful groups, at most
  376 in sequence. In the next three only 6, 4 and 1 draws locked.
  All eleven matches came from the commit time. At the transition
  the trace alternates between a unique publication before the
  commit and two possible publications. There were no buffer matches
  in those three windows. These failures motivated the
  [attachment recovery tests](../suite/sequence_test.cpp). This
  build predates both fixes.
* The base 60 → 120 control only reached 45.48 new frames/s and
  corrected five. The four motion windows together delivered seven
  corrected post pairs. In contrast, `bknots` at 40 with motion off
  corrected every source and delivered 1,154 complete triples. The
  longest chain was 580. These are per-source signals matched to
  consecutive refreshes within 100 µs. They measure timing and
  eligibility, without a visual judgment of rendered detail.

## 27 December 2026 · AYN Thor, private build 62

**At 30 → 120, one whole window stayed locked, corrected and in order.**
In `post30` the first refresh through the last cover 1,073 consecutive
sources and 4,292 matched DRM ticks over 35.77 seconds. Consecutive
runs here require the same order across source boundaries as within
each source, with the 100 µs matching tolerance. That is timing and
source evidence. It does not establish that every pixel was visible
or that reconstructed detail was accurate.

[24 windows and build hashes](evidence/game-pair-62.json) ·
[Correction decisions](evidence/game-bound-62.json) ·
[Table generator](../suite/panel/delivery_table.py)

Build `b165bfeef59e` pairs continuous NPU ZeroSR, the fast motion
resolve and Neuron+ 70. The same Skyrim save at 1280×720 to 1920×1080
gave 24,766 new frames over 677.95 seconds. The GPU reached 85.2 °C.
Only `layer40` qualified for USB power at 10.43 W and the producer
could not maintain identity there. The saved game limit stayed at
40 and temporary runtime limits were restored.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Real ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| guard | 40 ×3 | normal + tags | 39.97 | 910/910 | 909 | 909 | 119.91 | 87.0 |
| cold | 40 ×3 | normal + knots + motion + tags | 39.63 | 241/1,220 | 1,213 | 239 | 118.67 | 128.7 |
| early | 40 ×3 | early + knots + motion + tags | 34.80 | 17/1,144 | 856 | 5 | 91.35 | 172.9 |
| again | 40 ×3 | normal + knots + motion + tags | 34.98 | 12/1,111 | 894 | 7 | 91.93 | 166.6 |
| knots | 40 ×3 | normal + knots + tags | 39.94 | 910/992 | 983 | 903 | 119.46 | 112.1 |
| lead | 40 ×3 | early + knots + tags | 39.97 | 866/992 | 984 | 858 | 119.60 | 112.2 |
| base30 | 30 ×4 | normal + tags | 29.99 | 652/653 | 652 | 652 | 119.89 | 128.6 |
| post30 | 30 ×4 | normal + knots + motion + tags | 30.00 | 1,073/1,073 | 1,073 | 1,073 | 119.98 | 137.0 |
| early30 | 30 ×4 | early + knots + motion + tags | 29.99 | 1,031/1,073 | 1,012 | 894 | 114.86 | 137.1 |
| again30 | 30 ×4 | normal + knots + motion + tags | 29.98 | 1,017/1,131 | 1,025 | 946 | 111.62 | 128.9 |
| open30 | 30 ×4 | normal + knots + motion | 29.96 | 826/832 | 827 | 815 | 119.33 | 137.1 |
| base60 | 60 ×2 | normal + tags | 45.01 | 15/947 | 945 | 15 | 89.92 | 120.3 |
| early60 | 60 ×2 | early + knots + motion + tags | 35.97 | 1/1,072 | 127 | 0 | 65.06 | 170.5 |
| post60 | 60 ×2 | normal + knots + motion + tags | 35.91 | 1/1,106 | 126 | 0 | 65.07 | 170.3 |
| lead60 | 60 ×2 | early + knots + tags | 43.44 | 3/1,035 | 1,026 | 3 | 86.70 | 127.6 |
| center60 | 60 ×2 | normal + center + free | 45.92 | 25/868 | 868 | 25 | 91.84 | 128.9 |
| layerbase | 40 ×3 | early + knots + tags + game cap off | 39.82 | 706/988 | 564 | 564 | 85.28 | 95.3 |
| layerlead | 40 ×3 | early + knots + motion + tags + game cap off | 39.63 | 900/1,270 | 725 | 0 | 84.94 | 95.3 |
| layer40 | 40 ×3 | normal + knots + motion + tags + game cap off | 39.81 | 904/1,265 | 723 | 0 | 85.31 | 95.4 |
| layer30 | 30 ×4 | normal + knots + motion + tags + game cap off | 29.98 | 680/952 | 544 | 0 | 81.37 | 120.4 |
| layer60 | 60 ×2 | normal + knots + motion + tags + game cap off | 46.97 | 1/1,166 | 589 | 0 | 70.66 | 111.7 |
| end40 | 40 ×3 | normal + knots + motion + tags | 35.22 | 21/1,085 | 869 | 12 | 93.23 | 162.4 |
| last40 | 40 ×3 | early + knots + motion + tags | 35.16 | 56/1,085 | 841 | 33 | 92.69 | 163.9 |
| center40 | 40 ×3 | normal + center + free | 39.70 | 777/796 | 787 | 768 | 118.66 | 112.3 |

* Repeats at 30 → 120 put that perfect window in perspective.
  `early30` had 894 useful sources in 11 runs, longest 433.
  `again30` had 946 in 24 runs, longest 397. `open30` reached 589
  in a row without the identity guard, so lacks its proof.
* At 40 → 120, `guard` corrected 910/910. With continuous correction
  and motion, `cold` reached only 239 useful sources, at most 17
  together. Taking motion out in `knots` gave 903, at most 233 in
  a row. At 60 → 120 even the base control produced only 45.01 new
  images/s and corrected 15/947. Both motion schedules corrected
  one each, with zero complete, corrected post pairs.
* “Game cap off” removes the runtime game limit and leaves the layer
  pacing request active. The five windows lost identity eligibility
  on 141, 182, 180, 136 and 193 draws respectively. Even when the
  rate reached 30 or 40, no corrected motion run survived. Restoring
  the game cap brought the lock back, but only 12 and 33 useful
  triples in the last two motion windows.
* A separate ledger sample with the game limit at 40 saw 195 of
  195 acknowledged requests, four image codes and one epoch. With
  the limit removed, 194 of 195 were acknowledged, 35 active requests
  had no image code, all seven available codes appeared and there
  were 34 epochs. The old writer clears the code on the eighth
  image or a missing swapchain. These fields alone cannot distinguish
  the two causes. Test a wider code on the same cap transition.

## 27 December 2026 · AYN Thor, private build 60

**The producer stayed identified through the first cold window.**
All 1,143 draws in that window retained a locked producer. Only 171
received the continuous NPU correction, despite 657 completed calls.
In build 54 the first tagged window lost the producer instead.

[15 windows and build hashes](evidence/game-pair-60.json) ·
[Clock and sensor checks](../suite/panel/README.md) ·
[Table generator](../suite/panel/delivery_table.py)

Build `018a8218d871` pairs NPU ZeroSR with Neuron+ 70 at the same
Skyrim save, 1280×720 to 1920×1080. The 13,704 source images cover
389.45 seconds. The GPU reached 86.0 °C. Only `again30` qualified
for USB power at 8.58 W over 26.24 seconds. Its delivery collapsed,
so this is a poor estimate of the cost of a complete quartet.

Build 42 defines Runs, Useful and Real ms. Motion windows require
the post pass in the useful count. The other rows require only
the requested correction on the real image and the complete run.
Read each row against its own request.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Real ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| guard | 40 ×3 | normal + tags | 39.99 | 911/911 | 911 | 911 | 119.96 | 78.9 |
| cold | 40 ×3 | normal + knots + motion + tags | 39.40 | 171/1,143 | 1,142 | 171 | 118.20 | 128.8 |
| again | 40 ×3 | normal + knots + motion + tags | 36.49 | 7/1,051 | 900 | 3 | 99.50 | 162.8 |
| warm | 40 ×3 | normal + knots + motion | 36.25 | 89/907 | 767 | 58 | 100.29 | 142.5 |
| renew | 40 ×3 | normal + knots + motion + tags | 36.86 | 6/1,026 | 883 | 2 | 100.49 | 159.8 |
| back | 40 ×3 | normal + tags | 39.95 | 633/633 | 632 | 632 | 119.80 | 111.9 |
| base30 | 30 ×4 | normal + tags | 30.00 | 623/623 | 623 | 623 | 120.01 | 120.3 |
| post30 | 30 ×4 | normal + knots + motion + tags | 30.00 | 1,074/1,074 | 1,073 | 1,073 | 119.97 | 103.8 |
| early30 | 30 ×4 | early + knots + motion + tags | 30.00 | 893/893 | 892 | 892 | 119.97 | 137.1 |
| free30 | 30 ×4 | early + knots + motion + tags + free | 30.00 | 753/803 | 738 | 659 | 112.70 | 128.9 |
| again30 | 30 ×4 | normal + knots + motion + tags | 29.99 | 218/802 | 200 | 138 | 52.43 | 70.5 |
| end40 | 40 ×3 | normal + knots + motion + tags | 37.05 | 0/1,104 | 960 | 0 | 101.96 | 157.7 |
| early40 | 40 ×3 | early + knots + motion + tags | 37.12 | 42/1,107 | 970 | 33 | 102.22 | 159.7 |
| knots40 | 40 ×3 | early + knots + tags | 39.95 | 925/953 | 951 | 923 | 119.78 | 112.1 |
| center40 | 40 ×3 | normal + center + free | 40.00 | 670/674 | 673 | 669 | 119.93 | 120.6 |

At 30 ×4 the two first motion windows delivered 1,965 complete
quartets with the correction and motion pass. Disabling producer
waits cost 23 unidentifiable frames. The return to ordinary waits
had 536 unmatched draws. For 504 of them the prior binding was
already uncertain. Two producer records were in play for one new
commit. Keep the refusal to guess between them. The following
40 ×3 window regained 1,103 of 1,104 links but applied no correction.

At 40 ×3, submitting the fold early still left only 33 useful
motion runs. Keeping early submission and switching off motion
produced 923 useful triples in the following window. This is a
cost control. It changes the image and the time in the scene.
None of these counts measures input latency or panel scanout.

## 27 December 2026 · AYN Thor, private build 58

**The GPU pair held the 30 fps source rate and lost most of its motion
detail at 40 ×3.** At 30 ×4 one warm window retained all requested
processing on 829 of 841 consecutive quartets. The earlier tagged
window lost the producer completely, despite 1,041 corrected images.

[24 windows and build hashes](evidence/game-pair-58.json) ·
[Clock and sensor checks](../suite/panel/README.md) ·
[Table generator](../suite/panel/delivery_table.py)

Build `db94adae2fbd` uses continuous GPU ZeroSR and ReallyZero Auto.
This is the GPU control for build 56 with the same save and 1280×720
input to 1920×1080 output. Skyrim produced 18,392 new samples over
641.45 seconds. The same cap changes and restore checks apply. These
successive scenes share the location, with changes in camera and
lighting. All windows had nonzero battery readings. GPU temperature
reached 84.4 °C. No dock power estimate is available.

Build 42 defines Runs and Useful, and build 56 defines Label ms. A
spatial correction can qualify as useful when motion is off, even with
no jitter lock. GPU generation can keep pairing its own captured
images during a loss of tag identity. In that case its runs give no
evidence for the temporal pass.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Label ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| base40 | 40 ×3 | normal + free | 34.54 | 819/825 | 495 | 495 | 97.97 | — |
| guard40 | 40 ×3 | normal + tags + free | 37.49 | 852/852 | 741 | 741 | 109.96 | — |
| cold40 | 40 ×3 | normal + motion + tags + free | 32.18 | 931/937 | 323 | 0 | 82.52 | — |
| again40 | 40 ×3 | normal + motion + tags + free | 32.69 | 910/910 | 361 | 0 | 83.38 | — |
| warm40 | 40 ×3 | normal + motion + free | 25.45 | 702/708 | 40 | 3 | 68.12 | 110.6 |
| steady40 | 40 ×3 | normal + motion + tags + free | 32.61 | 1,001/1,003 | 424 | 0 | 85.53 | — |
| startq40 | 40 ×3 | normal | 27.63 | 492/492 | 76 | 76 | 75.49 | 99.3 |
| bind40 | 40 ×3 | normal + tags | 28.20 | 728/728 | 102 | 102 | 75.73 | 105.5 |
| qpost40 | 40 ×3 | normal + motion + tags | 26.56 | 950/950 | 91 | 5 | 73.24 | 108.3 |
| endq40 | 40 ×3 | normal + tags + free | 32.62 | 680/680 | 269 | 269 | 83.91 | — |
| seed30 | 30 ×4 | normal | 29.73 | 558/558 | 412 | 412 | 111.28 | 69.3 |
| guard30 | 30 ×4 | normal + tags | 29.91 | 831/831 | 619 | 619 | 111.25 | 99.1 |
| bind30 | 30 ×4 | normal + motion + tags | 29.96 | 1,041/1,041 | 805 | 0 | 112.67 | — |
| free30 | 30 ×4 | normal + motion + free | 29.60 | 1,054/1,055 | 788 | 775 | 110.70 | 72.5 |
| strict30 | 30 ×4 | normal + motion + tags + free | 29.82 | 1,037/1,037 | 841 | 829 | 112.50 | 75.4 |
| center30 | 30 ×4 | normal + center + free | 29.99 | 625/625 | 458 | 458 | 111.99 | — |
| start60 | 60 ×2 | normal | 23.71 | 469/469 | 59 | 59 | 47.37 | 95.4 |
| guard60 | 60 ×2 | normal + tags | 21.69 | 556/560 | 5 | 5 | 43.03 | — |
| bind60 | 60 ×2 | normal + motion + tags | 24.01 | 791/791 | 96 | 51 | 47.98 | 96.6 |
| noid60 | 60 ×2 | normal + motion + free | 20.20 | 622/622 | 2 | 0 | 40.39 | 107.1 |
| strict60 | 60 ×2 | normal + motion + tags + free | 21.32 | 508/508 | 5 | 0 | 42.65 | — |
| wait40 | 40 ×3 | normal + motion + tags | 33.03 | 884/884 | 352 | 0 | 85.64 | — |
| center40 | 40 ×3 | normal + center + free | 31.78 | 597/597 | 247 | 247 | 83.19 | — |
| ret40 | 40 ×3 | normal + free | 26.24 | 729/729 | 88 | 88 | 70.09 | 103.2 |

* `qpost40` linked 947 inputs and locked 926 of 950. The measured
  wait from GPU submission through completion was 27.88 ms median
  and 46.66 ms p95. There were 450 jumps of two producer IDs.
  Only 90 inputs had four consecutive, increasing, locked phase
  labels entirely inside the window. All 90 used the motion pass.
  One additional motion pass fell at the left boundary. Just five
  triples retained the requested processing and consecutive signals.
* `warm40` recorded 67 motion passes on 708 inputs, exactly the
  number with four consecutive locked labels. Removing the strict
  guard alone did little to restore the four-sample path.
* `strict30` linked 1,031 inputs and used motion on 985. The earlier
  `guard30` linked only 254 of 831, followed by zero in `bind30`.
  Queue allowance and starting state varied together. A match in one
  warm window cannot justify weakening the ambiguity checks.
* At 60 ×2 even `bind60`, with all 791 inputs locked, received only
  24.01 new samples/s. Median submission through wait was 38.81 ms.
  The signal counts are Android display evidence and exclude optical
  response.

## 27 December 2026 · AYN Thor, private build 56

**The 25 ms queue allowance helped strict matching at 40 ×3.
It did not reliably recover a full ring at 30 ×4.** With no allowance
the first four strict 40 ×3 windows delivered no generated runs.
In `bind40` the compositor found 983 unique labels for 984 new
sources. It locked to 976 and delivered 966 consecutive triples.

[24 windows and build hashes](evidence/game-pair-56.json) ·
[Clock and dock checks](../suite/panel/README.md) ·
[Table generator](../suite/panel/delivery_table.py)

Build `db94adae2fbd` ran continuous GPU ZeroSR and Neuron+ 70
at 1280×720 to 1920×1080. The same Skyrim save produced 23,689
new samples in 654.78 seconds. The idle camera and lighting changed
during the test. Compare delivery within each window. The temporary
game caps returned to 40 and the saved cap stayed at 40.

Build 42 defines Runs and Useful. The GPU grid can draw the spatial
correction on a real image even after it loses the identity needed for
temporal reuse or generation. **Label ms** is the median from the first
unique producer label to the real signal. A dash means no such pair.
The GPU grid lacks the NPU sample clock used below. Both clocks
exclude time before their origin and stop short of optical response.
Free removes the optional producer wait. The other windows allow 25 ms.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Label ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| base40 | 40 ×3 | normal + free | 39.86 | 916/916 | 915 | 915 | 119.87 | — |
| guard40 | 40 ×3 | normal + tags + free | 39.99 | 869/869 | 0 | 0 | 39.99 | — |
| cold40 | 40 ×3 | normal + motion + tags + free | 39.99 | 1,269/1,269 | 0 | 0 | 39.99 | — |
| again40 | 40 ×3 | normal + motion + tags + free | 39.99 | 1,069/1,069 | 0 | 0 | 39.99 | — |
| warm40 | 40 ×3 | normal + motion + free | 36.38 | 976/979 | 973 | 742 | 110.57 | 158.8 |
| steady40 | 40 ×3 | normal + motion + tags + free | 39.98 | 1,548/1,548 | 0 | 0 | 39.98 | — |
| startq40 | 40 ×3 | normal | 38.29 | 642/642 | 628 | 628 | 117.91 | 118.4 |
| bind40 | 40 ×3 | normal + tags | 39.68 | 983/984 | 966 | 966 | 118.08 | 135.6 |
| qpost40 | 40 ×3 | normal + motion + tags | 35.92 | 1,497/1,501 | 1,342 | 1,011 | 100.72 | 174.3 |
| endq40 | 40 ×3 | normal + tags + free | 39.98 | 790/790 | 0 | 0 | 39.98 | 85.0 |
| seed30 | 30 ×4 | normal | 29.99 | 501/501 | 500 | 500 | 119.89 | 115.2 |
| guard30 | 30 ×4 | normal + tags | 29.99 | 831/831 | 0 | 0 | 29.99 | — |
| bind30 | 30 ×4 | normal + motion + tags | 29.99 | 1,137/1,137 | 0 | 0 | 29.99 | — |
| free30 | 30 ×4 | normal + motion + free | 29.83 | 1,124/1,124 | 1,123 | 1,090 | 119.91 | 107.1 |
| strict30 | 30 ×4 | normal + motion + tags + free | 29.99 | 1,163/1,163 | 0 | 0 | 29.99 | — |
| center30 | 30 ×4 | normal + center + free | 29.99 | 592/592 | 591 | 591 | 119.89 | — |
| start60 | 60 ×2 | normal | 41.95 | 787/788 | 644 | 644 | 83.74 | 136.0 |
| guard60 | 60 ×2 | normal + tags | 41.90 | 1,038/1,040 | 876 | 876 | 83.68 | 135.7 |
| bind60 | 60 ×2 | normal + motion + tags | 36.71 | 1,238/1,239 | 279 | 159 | 69.15 | 163.6 |
| noid60 | 60 ×2 | normal + motion + free | 35.51 | 1,124/1,128 | 73 | 17 | 73.10 | 156.4 |
| strict60 | 60 ×2 | normal + motion + tags + free | 35.79 | 779/780 | 81 | 56 | 67.45 | 172.7 |
| wait40 | 40 ×3 | normal + motion + tags | 35.73 | 992/993 | 878 | 658 | 99.63 | 176.1 |
| center40 | 40 ×3 | normal + center + free | 39.98 | 711/711 | 710 | 710 | 119.90 | — |
| ret40 | 40 ×3 | normal + free | 39.35 | 1,095/1,095 | 1,076 | 1,076 | 118.07 | 119.5 |

* `guard30` and `bind30` recovered zero labels in 1,968 samples.
  The earlier `seed30` had 501. The unguarded `free30` retained
  1,090 consecutive runs with motion, with no strict proof of attachment.
* `qpost40` retained 1,011 such runs under the strict guard. Its
  174.3 ms label age and 100.72 signals/s leave a substantial cost.
* `guard60` linked all 1,040 inputs, of which 1,038 had unique real
  signals. It received under 42 new samples/s. Adding motion in
  `bind60` left just 159 consecutive pairs
  with the requested processing. A requested 60 ×2 is well outside
  sustained operation here.

## 27 December 2026 · AYN Thor, private build 54

**The warm 30 ×4 route held all 5,694 labels. The cold switch at
40 ×3 exposed an identity bug on the paired NPU route.** The build 42
fix for a slow recording was looking up the displayed picture. That
picture can be one source older than the accepted input.

[11 windows and build hashes](evidence/game-pair-54.json) ·
[Clock and dock checks](../suite/panel/README.md) ·
[Table generator](../suite/panel/delivery_table.py)

Build `db94adae2fbd` used the same stationary Skyrim view, 1280×720
input, 1920×1080 output, NPU grid and Neuron+ substep 70. There were
11,253 new samples in 330.86 seconds. See build 42 for column definitions.
The game accepted the temporary cap change and returned to 40. Its
saved cap stayed at 40.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Real ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| guard | 40 ×3 | normal + tags | 39.98 | 910/910 | 908 | 908 | 119.85 | 87.2 |
| pguard | 40 ×3 | normal + knots + motion + tags | 39.97 | 20/1,112 | 19 | 10 | 41.34 | 45.5 |
| guard2 | 40 ×3 | normal + knots + motion + tags | 39.99 | 0/828 | 0 | 0 | 39.99 | 45.6 |
| warm40 | 40 ×3 | normal + knots + motion | 37.83 | 340/900 | 829 | 332 | 108.75 | 133.1 |
| tagrecover | 40 ×3 | normal + knots + motion + tags | 38.84 | 311/898 | 839 | 304 | 112.17 | 139.0 |
| back40 | 40 ×3 | normal + tags | 39.93 | 910/911 | 907 | 907 | 119.62 | 111.5 |
| normal30 | 30 ×4 | normal + tags | 29.99 | 682/682 | 681 | 681 | 119.93 | 128.7 |
| tag30 | 30 ×4 | normal + knots + motion + tags | 29.99 | 1,644/1,644 | 1,642 | 1,642 | 119.93 | 128.7 |
| early30 | 30 ×4 | early + knots + motion + tags | 29.99 | 1,162/1,162 | 1,161 | 1,161 | 119.93 | 120.5 |
| free30 | 30 ×4 | early + knots + motion + tags + free | 29.99 | 1,133/1,133 | 1,132 | 1,132 | 119.93 | 128.7 |
| again30 | 30 ×4 | normal + knots + motion + tags | 29.99 | 1,071/1,073 | 1,071 | 1,069 | 119.90 | 153.7 |

The first motion switch (`pguard`) lost 1,090 of 1,112 attachment
matches. The next guarded window started with an ambiguous full ring.
The first-use stall separated source 6095 from its successor by over
1.8 seconds while the previous picture, 6094, was the one being drawn.
The old guard could not associate that wait with source 6095. The
regression test in `suite/host_chain.c` reproduces that distinction with
a two-second clock advance. The subsequent change uses only the accepted
head of the ledger and retains the same limits on identity and age.
This build predates that change.

At 30 ×4 the five guarded windows retained 5,692 corrected real frames
and counted 5,685 useful four-tick runs. All five had some battery
current, including two samples in the last repeat. None qualify for
dock power. No sampled refresh counters were missing. Median compositor
age varied by over 33 ms. The median age from the first label was
211.3 ms in `tag30` and 160.7 ms in `again30`. Neither measures button
latency or the light from the screen. The extra cost of post motion at
40 ×3 remains visible after matching recovered.

## 27 December 2026 · AYN Thor, private build 42

**The continuous NPU grid and post motion can run together at 30 ×4.**
In the best guarded window 4,751 generated phases and 1,584 real frames
each had a unique Android presentation timestamp on the game layer
within 100 µs of an observed hardware refresh. One source lost a
generated phase. All 1,583 other groups ran on four consecutive ticks
with the source locked, the correction present and the motion pass
recorded. A cold pipeline change at 40 ×3 stalled strict matching.
Keep the combination experimental.

[31 windows and build hashes](evidence/game-pair-42.json) ·
[Refresh method](../suite/panel/README.md#checking-the-hardware-refresh-clock) ·
[Table generator](../suite/panel/delivery_table.py)

Build `e51b42e4bf67` used the same Skyrim save, fixed viewpoint,
1280×720 input, 1920×1080 output, Neuron+ substep 70 and NPU grid as
the tests below. These 758.7 seconds contain 27,393 new samples. The
runtime game cap matched each request. Each temporary change was
verified back at 40. The saved cap stayed at 40.

Here and in later tables **Corrected real** requires both a correction
and a unique matching real endpoint in the game layer. The denominator
includes every new sample. **Runs** requires the requested number of
outputs on consecutive hardware ticks in phase order. **Useful** also
requires a correction on that draw and, when requested, the motion pass.
A dash means no clock observation. Signal rates include repeated draws.
Real ms is median compositor sample to real signal. Tags enable strict
attachment matching. Free removes the optional layer wait. Knots selects
continuous NPU correction. Center disables jitter.

| Window | Request | Options | New/s | Corrected real | Runs | Useful | Signals/s | Real ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| base40 | 40 ×3 | normal | 39.93 | 907/917 | 916 | 906 | 119.73 | 103.5 |
| guard | 40 ×3 | normal + tags | 39.98 | 949/951 | 949 | 948 | 119.90 | 95.3 |
| pguard | 40 ×3 | normal + knots + motion + tags | 39.98 | 0/1,031 | 0 | 0 | 39.98 | 45.6 |
| guard2 | 40 ×3 | normal + knots + motion + tags | 39.99 | 0/751 | 0 | 0 | 39.99 | 53.8 |
| warm40 | 40 ×3 | normal + knots + motion | 36.91 | 19/916 | 807 | 2 | 104.13 | 150.1 |
| tagrecover | 40 ×3 | normal + knots + motion + tags | 37.16 | 28/997 | 873 | 16 | 102.62 | 159.7 |
| normalpanel | 40 ×3 | normal | 39.95 | 833/833 | 832 | 832 | 119.81 | 87.3 |
| posttag30 | 30 ×4 | normal + knots + motion + tags | 29.99 | 713/713 | — | — | 119.92 | 112.1 |
| psteady30 | 30 ×4 | normal + knots + motion | 29.82 | 1,384/1,424 | 1,362 | 1,294 | 115.65 | 128.9 |
| tsteady30 | 30 ×4 | normal + knots + motion + tags | 30.00 | 1,584/1,584 | 1,583 | 1,583 | 119.98 | 136.8 |
| gsteady40 | 40 ×3 | normal + knots + motion | 37.50 | 67/933 | 832 | 44 | 106.27 | 153.6 |
| sch40 | 40 ×3 | early + knots + motion | 37.85 | 139/1,054 | 959 | 117 | 108.02 | 155.2 |
| tag40 | 40 ×3 | early + knots + motion + tags | 36.80 | 30/988 | 846 | 24 | 100.42 | 162.0 |
| noqueue40 | 40 ×3 | early + knots + motion + free | 38.23 | 212/872 | 805 | 204 | 110.35 | 154.5 |
| end40 | 40 ×3 | normal + knots + motion | 37.04 | 109/919 | 795 | 71 | 103.46 | 145.4 |
| norm60 | 60 ×2 | early | 44.96 | 36/985 | 970 | 35 | 89.60 | 120.5 |
| posttag60 | 60 ×2 | normal + knots + motion + tags | 38.03 | 0/829 | — | — | 69.68 | 158.6 |

The long guarded run (`tsteady30`) covered 52.8 seconds. Its clock
measured 119.9976 Hz with no missing counter. Median producer label to
real signal was 160.1 ms, including 136.8 ms from compositor sampling.
The first generated signal was 111.8 ms from sampling. Even a complete
run carries substantial delay. The timestamps can share a kernel event.
They do not measure optical emission, input response or generated image
content.

The same camera at 40 exposed two different failures.

* After a 2.035 s first-use recording stall, strict matching had no
  label for 1,031 consecutive sources and then 751 more. Both windows
  delivered only reals. A later warm return to the same guarded path
  made progress. This motivated the recording-time recovery in
  `a955afb8` and the paired private export `db94ada`.
* With post motion warm, median worker queue time reached 23.34 ms
  against 0.03 ms on the original grid in `normalpanel`. Starting
  early without the receipt wait recovered 212 of 872 corrections.
  A 221-source miss streak remained. Both bracketing Normal windows
  were also poor. At 60 the original grid was already short of target.

Only windows with zero battery current throughout carry dock power.
In `tsteady30` 26 of 181 readings had battery current. The NSP and GPU
temperature sensors peaked at 79.3 and 78.5 °C. Keeping the thermal
observations does not qualify that window for a power comparison.
The game stopped before Lab removal. Original save hashes, former
Lab slots and the guest file inventory were verified on return.

## 27 December 2026 · AYN Thor, private build 38

**Use Normal for the original NPU grid with Neuron+ at 40 ×3.**
A matched game cap made 30 ×4 Current competitive on this device.
Keep that schedule experimental. Leave the extra continuous motion
pass off at 40 for this pair. The 60 ×2 request still missed its target.

[All 60 windows](evidence/game-pair-38.json) · [Probe](../suite/panel/README.md) · [Native controls](../SETTINGS.md)

This signed pair used `e2bfc7184fd0` on the same game, save,
device, driver, geometry and substep as build 36 below. These windows span
1,690.6 seconds of play across one session. The camera was still except
for `pan38`. The limiter column is the requested Gamescope runtime cap.
The saved Steam limit stayed enabled at 40. The temporary cap was restored
after each block. An uncapped compositor can still be limited elsewhere.

Source/s counts new correction opportunities. Applied counts dispatches
with a correction. Matched requires a distinctly signalled real endpoint
with that correction and the layer timestamp for that transaction.
Gap is the longest consecutive run without a correction. Hz counts
distinct presentation signals across real and intermediate slots. Age is
the median time from the compositor sample to real signal. A delayed
fold can display a different source from the one just sampled. Only the
explicitly guarded windows check the producer against the attachment.
None measure optical scanout or controller-to-display latency.

### Can Current meet the fold deadline at 40 ×3?

The default deadline is 6.2 ms. `a1` lets generation yield to a submitted
fold, `a2` can also reserve time just before a forecast arrival, and
`b3` extends the deadline to 12.5 ms. Suffixes `c` and `p` mean Current
and Parallel. `repeat` repeats `a2b3c` after the 30 ×4 trials.

| Window | Cap | Source/s | Applied | Matched | Gap | Hz | Age ms | Dock W |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| normal | 40 | 39.99 | 1,273/1,273 | 1,273 | 0 | 119.97 | 111.9 | 11.09 |
| early | 40 | 39.33 | 1,252/1,262 | 1,252 | 2 | 117.78 | 111.9 | 12.75 |
| current | 40 | 39.98 | 489/1,280 | 481 | 103 | 119.02 | 87.1 | 12.01 |
| parallel | 40 | 39.67 | 444/1,272 | 444 | 84 | 117.23 | 86.9 | 12.67 |
| a1c | 40 | 39.93 | 226/1,271 | 224 | 159 | 117.62 | 87.1 | 11.55 |
| a2c | 40 | 39.98 | 1,027/1,272 | 1,026 | 20 | 119.14 | 95.4 | 11.50 |
| b3c | 40 | 39.92 | 231/1,272 | 231 | 245 | 119.65 | 95.5 | 11.01 |
| a1b3c | 40 | 39.93 | 733/1,274 | 733 | 79 | 119.72 | 95.4 | 11.11 |
| a2b3c | 40 | 39.95 | 1,253/1,273 | 1,253 | 2 | 119.83 | 95.4 | 11.42 |
| a2b3p | 40 | 39.94 | 1,253/1,270 | 1,208 | 3 | 116.14 | 86.9 | 11.42 |
| repeat | 40 | 39.84 | 1,509/1,589 | 1,509 | 5 | 119.28 | 95.4 | 11.07 |

The longer deadline alone lost coverage. Of 1,029 late HTP requests
in `b3c`, 1,028 overlapped a recorded generation interval. With forecast
and the same deadline, 18 were late and 17 overlapped generation.
Overlap identifies potential contention. Other causes remain possible.
The repeat had 62 late requests and 12 prefix timeouts. Parallel paid a
presentation cost despite an almost identical applied count. The full
record separates late prefixes, DSP wait and device execution.

### Match the source clock before choosing a 30 ×4 schedule

`four` is Normal. Both `c4` and `p4` use the default deadline.
`a2b4c4`, `free40`, `fixed30`, `free30` and `fixedguard` use Current
with forecast and a 14.6 ms budget. Both `free` cases disable the producer
queue. The last two guarded rows check Current and Normal respectively.

| Window | Cap | Source/s | Applied | Matched | Gap | Hz | Age ms | Dock W |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| four | 40 | 29.99 | 953/953 | 953 | 0 | 119.94 | 128.3 | 9.12 |
| c4 | 40 | 29.99 | 0/953 | 0 | 953 | 119.61 | 95.4 | 8.80 |
| p4 | 40 | 29.97 | 0/951 | 0 | 951 | 119.87 | 87.1 | 8.97 |
| a2b4c4 | 40 | 29.98 | 92/923 | 91 | 164 | 119.09 | 95.3 | 9.46 |
| free40 | 40 | 30.00 | 58/741 | 53 | 194 | 118.81 | 120.4 | 9.30 |
| fixed30 | 30 | 30.00 | 771/771 | 771 | 0 | 119.63 | 95.3 | 9.67 |
| free30 | 30 | 29.98 | 728/774 | 728 | 2 | 119.54 | 87.2 | 9.17 |
| fixedguard | 30 | 30.00 | 773/773 | 764 | 0 | 119.64 | 112.0 | 9.09 |
| fixednormal | 30 | 29.99 | 766/772 | 766 | 4 | 119.00 | 128.3 | 9.07 |

At a 40 cap the default Current run lost 950 prefixes before the fold.
With the cap matched to 30, all 771 responses in `fixed30` applied.
In `fixedguard` only 764 of 773 corrections matched a real endpoint.
Check both columns before judging this a success. These are short,
ordered observations with changing thermals. Dock W is whole-device
USB input over the sensor window, which can be shorter than the trial.

### Testing the 60 ×2 request

`two` used the original 40 cap. `open60` disabled that limiter. At the
60 cap, `fixed60` is Normal, `free60` has no producer queue, `center60`
also disables jitter, `current60` is Current with forecast at 12.5 ms and
`guard60` is guarded Normal. None sustained 60 new sources per second.

| Window | Cap | Source/s | Applied | Matched | Gap | Hz | Age ms | Dock W |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| two | 40 | 39.97 | 1,309/1,309 | 1,309 | 0 | 79.91 | 78.9 | 10.21 |
| open60 | off | 44.70 | 11/1,469 | 11 | 702 | 89.16 | 121.6 | 12.00 |
| fixed60 | 60 | 45.12 | 7/895 | 7 | 643 | 90.10 | 119.1 | 11.53 |
| free60 | 60 | 34.82 | 10/658 | 10 | 136 | 63.99 | 112.3 | 10.89 |
| center60 | 60 | 44.09 | 6/833 | 6 | 500 | 88.18 | 132.9 | 11.85 |
| current60 | 60 | 43.71 | 449/826 | 446 | 67 | 86.26 | 80.2 | 12.26 |
| guard60 | 60 | 45.00 | 3/858 | 3 | 454 | 82.39 | 119.7 | 12.22 |

### Transitions with strict attachment matching

These rows use both `image_tags=1` and `commit_phase=1`. `guard`, `gc`
and `gp` are Normal, Current and Parallel at 40 ×3. The last two use
forecast at 12.5 ms. `tpm4` and `clean4` use the same continuous NPU
motion settings at 30 ×4. `swapmotion` restores motion at 40 ×3.
The last three rows return to the original NPU grid and Normal at 40 ×3.

| Window | Cap | Source/s | Applied | Matched | Gap | Hz | Age ms | Dock W |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| guard | 40 | 39.97 | 1,233/1,233 | 1,233 | 0 | 119.82 | 112.0 | 11.51 |
| gc | 40 | 39.97 | 1,168/1,234 | 1,167 | 10 | 119.49 | 103.8 | 11.64 |
| gp | 40 | 39.97 | 1,167/1,234 | 1,148 | 11 | 118.20 | 87.0 | 11.26 |
| tpm4 | 40 | 30.00 | 0/922 | 0 | 922 | 30.00 | 37.1 | 7.93 |
| clean4 | 40 | 29.99 | 593/593 | 593 | 0 | 119.98 | 128.6 | 9.94 |
| swap4 | 40 | 29.98 | 594/594 | 594 | 0 | 119.94 | 128.5 | 9.05 |
| swap3 | 40 | 39.98 | 793/793 | 793 | 0 | 119.94 | 111.9 | 10.97 |
| swapmotion | 40 | 37.30 | 13/740 | 13 | 325 | 103.28 | 156.6 | 11.98 |
| final40 | 40 | 40.00 | 0/991 | 0 | 991 | 40.00 | 37.2 | 9.41 |
| guard40 | 40 | 40.00 | 715/715 | 715 | 0 | 119.89 | 112.1 | 11.92 |
| pan38 | 40 | 39.82 | 233/234 | 233 | 1 | 119.29 | 112.0 | 12.27 |

Switching directly from `gp` to `tpm4` lost all 922 producer links.
After disarming and rearming the guard, `clean4` matched all 593.
Switching clocks while armed also lost all 991 links in `final40`
without the continuous network. After the 60 block, restoring 40
and rearming matched all 715 in `guard40` and 233 of 234 during a short
camera pan. No missing link authorized a guessed history correction.
The old probe cannot distinguish the causes of a refused tag. Recheck
transitions with the per-source identity event before enabling the guard
for general use.


The game and guest were closed. Stock code, the prior Lab slots, all
11 original save hashes and both launch surfaces checked out. The
guest inventory check covered 233 staged files including owner, mode
and SELinux labels. Steam metadata, session records and shader cache
files changed during play. No private build was left active.

### Presentation intervals

Count the time between adjacent distinct signals inside each window.
The threshold for a long interval is 1½ display periods, about 12.5 ms
on this 120 Hz panel. The correction Gap column above counts missed
opportunities at the source rate. Even a perfect correction run can
show uneven delivery. At 40 ×2 in `two`, 80 outputs per second cannot
fill all 120 refreshes.

| Window | Long / intervals | p99 ms | Worst ms |
|---|---:|---:|---:|
| normal | 1/3,818 | 8.34 | 33.33 |
| early | 41/3,778 | 16.67 | 50.02 |
| current | 31/3,810 | 8.34 | 16.68 |
| parallel | 40/3,758 | 16.67 | 75.06 |
| a2b3c | 4/3,817 | 8.34 | 25.00 |
| a2b3p | 57/3,692 | 25.00 | 33.35 |
| two | 1,310/2,616 | 16.68 | 25.00 |
| fixed60 | 465/1,786 | 33.34 | 41.68 |
| fixed30 | 9/3,074 | 8.34 | 16.67 |
| fixedguard | 9/3,082 | 8.34 | 16.67 |

The first reduction let a generation lease replace the display period
with the source period. Replaying the original traces corrected 57 of
60 long-interval counts for build 38, from 3,644 to 11,747 in 184,324
intervals. All 26 counts in build 36 stayed unchanged at 6,379 in
78,225 intervals. These totals mix deliberate rate changes and failed
transitions. Compare individual windows when choosing a schedule.
All 86 frame-list hashes, latency distributions and correction counts
survived the replay. The receipts now break down compositions, groups
and matched signals by the engine recorded at composition. A missing
composition stays unattributed.

## 27 December 2026 · AYN Thor, private build 36

**For the two NPU paths together, start with Normal.** With the continuous
network and extra motion detail in this build, 30 real frames/s gave
the best combination of correction coverage and display cadence here.
At 40, disable the extra resolve first if corrections disappear. The
same-source modes shortened one part of the pipeline at a substantial
cost in delivered corrections. This is one game on one device.

[Numeric record](evidence/game-pair-36.json) · [How the counters work](../suite/panel/README.md) · [Earlier four-phase run](SCHEDULING.md)

Skyrim Special Edition, lakeside save, 1280×720 to 1920×1080, docked,
Turnip on Adreno 740, Hexagon v73, Neuron+ substep 70 with four workers,
sharpness 0.20, grid strength 1, RGSS4 present-paced assistance and a
25 ms queue setting unless marked otherwise. The app and its carrier
were signed private builds. The record identifies the source revision,
instrumentation, APK, overlay, compositor, config pairs and join inputs.
The rows below come from one session, with transitions outside the windows.
The game, camera, clocks and temperature can change between windows.
Use the first `normal` for startup and `back` for the warm return.

### Original NPU grid with the accumulator

Applied counts new eligible draws receiving correction. Matched counts the
subset with a unique presentation signal for the real endpoint and an
identical timestamp in the game's SurfaceFlinger ring. Hz counts all
unique signals including intermediate frames. Gap counts consecutive
missed corrections. The last column is median time in ms from sampling
at the SR stage to the real endpoint signal.

| Request | Window | Applied | Matched | Gap | Hz | Sample ms |
|---|---|---:|---:|---:|---:|---:|
| 40 ×3 | Normal, first | 1,462/1,463 | 1,461 | 1 | 119.42 | 95.1 |
| 40 ×3 | Early | 1,272/1,272 | 1,272 | 0 | 119.92 | 104.0 |
| 40 ×3 | Current | 219/1,277 | 217 | 407 | 117.61 | 87.2 |
| 40 ×3 | Parallel | 5/1,270 | 5 | 403 | 117.82 | 87.0 |
| 40 ×3 | Normal, return | 1,272/1,272 | 1,272 | 0 | 119.93 | 103.9 |
| 30 ×4 | Normal | 952/952 | 951 | 0 | 119.93 | 128.7 |
| 30 ×4 | Early | 952/952 | 952 | 0 | 119.94 | 128.7 |
| 30 ×4 | Current | 0/951 | 0 | 951 | 118.40 | 95.4 |
| 30 ×4 | Parallel | 0/954 | 0 | 954 | 119.93 | 87.1 |
| 60 ×2 | Normal | 1,270/1,270 | 1,270 | 0 | 80.01 | 78.9 |

At 40 the median time waiting for the DSP on completed Current and
Parallel requests was 9.14 and 12.15 ms. Device execution took about
1.4 ms. The entire budget was 6.2 ms. At 30 every Current and Parallel
request missed the GPU prefix fence deadline. Prioritising DSP access
alone cannot fix that case. With assistance and the queue disabled
together, Normal at 40 matched 1,269/1,271 with zero locks. The 60 request
reached only 40 real frames/s even with both disabled. Keep 60→120
unqualified for this run.

### Continuous NPU network

Motion counts matched new real endpoints where the extra motion path
actually ran. Both requires correction and motion on that same endpoint.
Motion recording does not establish an improvement in any individual pixel.

| Request | Window | Applied | Matched | Motion | Both | Gap | Hz |
|---|---|---:|---:|---:|---:|---:|---:|
| 40 ×3 | Normal | 1,273/1,313 | 1,273 | — | — | 40 | 119.88 |
| 40 ×3 | Early | 1,228/1,312 | 1,228 | — | — | 46 | 119.72 |
| 40 ×3 | Normal + detail | 192/1,223 | 192 | 931 | 117 | 103 | 104.84 |
| 40 ×3 | Early + detail | 203/1,257 | 203 | 1,007 | 140 | 160 | 108.71 |
| 30 ×4 | Normal + detail | 983/983 | 983 | 983 | 983 | 0 | 119.94 |
| 60 ×2 | Normal + detail | 654/1,297 | 654 | 1,223 | 641 | 158 | 78.43 |
| 30 ×4 | Warm return | 383/383 | 383 | 383 | 383 | 0 | 119.92 |
| 30 ×4 | Stick pan | 234/234 | 234 | 233 | 233 | 0 | 119.89 |

All 936 pan signals also appeared in the layer, 234 each at the three
intermediate phases and the real endpoint. These were unique per draw.
At 40, the 192 matched corrections with detail enabled included just
169 distinct labelled endpoints with correction. Duplicate labels matter.
This build used unguarded matching. The 137.8 ms median from first label
to real signal at 30 ×4 is diagnostic. Only a verified producer-to-buffer
association can establish image age. The layer and transaction data
cannot establish optical scanout or input latency.

The 32.8 s detail windows at 30 ×4 and 40 ×3 Normal averaged 10.35 and
11.33 W at the dock USB input, with peak GPU sensors of 80.8 and
83.2 °C and NSP sensors of 82.1 and 82.9 °C. These are whole-device
observations under a changing load. Use long, controlled reversals for
thermal or energy claims. The private game session was closed and the
prior installation, slots, guest controls, saved games and both launch
surfaces checked after restoration.
