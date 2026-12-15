# Three small experiments for ZeroFG

**Start with the clock.** It helped the GPU presenter in the five-minute runs.
The second patch fixes one ordering problem in replay. The motion example is a
way to test a future GPU producer. Each experiment stands alone. None changes
the inline pacer, requires a Hexagon service or selects a different algorithm.

## Independent presenter

The [1.3 presenter](https://github.com/ZeroFGLabs/ZeroFG/tree/f96473f90a7ba2e74ec79ab7419fe55b6d248c68/host/presenter)
at `f96473f` has the same presenter tree as `2d15f6e`. Both patches compiled
together in the Android arm64 API 33 portable host. The older development
presenter lacks the tick-retirement controls. Test only `order` there.
The script checks the required controls before testing the clock.

With a Linux host, C++20 compiler, Python 3 and Git, run from this directory.
The checks use temporary source copies. Use a clean ZeroFG checkout with LF
endings to apply a selected patch. Rebuild the portable host after patching,
including the staged presenter headers.

```sh
bash verify_patches.sh "$ZEROFG" both
# Select either patch independently in a working copy.
git -C "$ZEROFG" apply --check "$PWD/trim.patch"
git -C "$ZEROFG" apply "$PWD/trim.patch"
```

### 1. Slow drift at one output per refresh

[trim.patch](trim.patch) asks the existing clock recovery path to reanchor
after 16 precise, consecutive estimates in the same direction. It requires a
full single-epoch window, spread ≤15 ppm and error above both 25 ppm and
four times the spread. Normal large-error and lag recovery stay in charge.

The table shows **change in real-frame age** between the first and last steady
minutes, in ms. Each control column is a separate earlier run. The corrected
run came later with a different initial clock error. All ran ×4 from 30
inputs/s on Thor with DD-Turnip 1.2.0 and a competing GPU job. A private
Android image reader received the replay. No panel scanout was measured.

| Producer | Size | Control A | Control B | With trim |
| --- | --- | ---: | ---: | ---: |
| ReallyZero GPU, direct RGBA8 | 720p | 1.69 | 4.74 | 0.14 |
| ReallyZero GPU, direct RGBA8 | 1080p | 2.42 | 1.34 | 0.12 |
| Hexagon, turbo | 720p | 13.60 | 6.46 | 0.48 |
| Hexagon, turbo | 1080p | 10.49 | 9.62 | 0.32 |
| Hexagon, doze | 720p | 13.29 | 3.92 | 1.23 |
| Hexagon, doze | 1080p | 11.26 | 10.72 | 0.46 |

Each corrected run logged one trim. GPU p99 arrival gaps were still 20.66
and 24.40 ms. Test variable source rates and long stalls before changing a
default. [The estimator checks](check_clock.cpp) exercise both drift signs,
noisy sources, changes of epoch, ordinary recovery and the disabled path.

### 2. A late first synthetic can overtake the next requested time

[sibling.patch](sibling.patch) applies to Android egress after slot selection.
Logical timestamps already have an order check. A completion floor can move
an individual physical request later. On consecutive generated requests
without assigned slots, the patch moves a non-increasing request to 1 ns
after the last successful one, only for the same nonzero quantum and a
reversal smaller than half a quantum. The guard clears on a real, a failed
submission, an ineligible request or swapchain teardown. It does not wait,
change semantic ticks, reserve a refresh or move an already applied request.

In 34 archived ×4 streams, all 22 reversals were between the first two
synthetics for one real pair during startup. Replaying 1,222,377 recorded
requests through the patched code at a nominal 8,333,333 ns quantum changed
only those 22. Largest correction was 2,200,417 ns. The count of intervals
shorter than 1/240 s stayed at 1,068. The traces had timing enabled, zero
quantized slots and no shaper. They lack the per-request quantum and do not
identify which internal floor moved. Test actual queue timing and arrivals
on hardware before claiming a pacing gain. [The source test](check_siblings.cpp)
includes sequence gaps, already increasing times, assigned slots, large
discontinuities, failure and teardown.

## 3. Share one real-pair estimate with a recurrent upscaler

The [existing ZeroSR header](https://github.com/daniel-h-0/ZeroSR/blob/76642c35ac02e80a0890a8c15b6cd63078f3c181/motion_pair.h)
defines a 7,392-byte little-endian **ZSM1** lab record at 1280×720.
The producer can release it once the real-pair cut decision is final and
before interpolation voting or drawing. The upscaler still applies its
own history checks. Only real inputs enter history.

* The 32-byte header has eight uint32 words. Magic `0x314d535a`, width,
  height, index of the newer input (first pair 1), flags, older and newer
  RGBA8 checksums, then zero. FNV-1a catches stale lab inputs. Use actual
  ownership and synchronization in a live path.
* Samples are row-major, 40×23, centered at (16 + 32i, 16 + 32j) even in
  the partial final row. Each has four signed 16-bit entries, local dx/dy
  followed by camera dx/dy. Both point **from current to previous**, in
  sixteenths of an input pixel. They are alternative guides. Do not add them.
* Flag values 1 and 2 select camera and local fields respectively. Flag 0 carries
  neither. Flag 4 alone resets history. Clear all unused components.
  A rightward 12-pixel scroll therefore has local (−192, 0) everywhere.
* Export the same field for ×2, ×3, ×4 and every phase. Mode 61 solved the
  integer scroll and sheet ties before phase rounding. Six 720p controls
  matched across 36 serial and worker submissions. A producer that computes
  only phase-specific output warps needs a real-pair field first.

[fixture.cpp](fixture.cpp) creates deterministic input bytes and checks a
producer response without shipping images. Use the header from the linked
revision in a Linux or WSL checkout.

```sh
c++ -std=c++17 -O2 -I"$ZEROSR" fixture.cpp -o fixture
for case in still scroll split uneven cut; do
  ./fixture "$case" record | ./fixture "$case" check || exit 1
done
./fixture scroll a > older.rgba
./fixture scroll b > newer.rgba
# After running the producer on the pair
./fixture scroll check < candidate.bin
```

Use [the ZeroSR experiment guide](https://github.com/daniel-h-0/ZeroSR/blob/76642c35ac02e80a0890a8c15b6cd63078f3c181/docs/experiments.md)
for the consumer setup. For temporally reconstructed scenes, check lighting
agreement between reference and input renders first. Score static geometry
along independent camera rays, separate smooth from strong-edge regions, and
exclude moving actors and stationary HUD from camera-truth scores. Keep
framewise quality, temporal stability, reset counts and timing separate.

No GPU exporter or live GPU-to-SR synchronization is included here.
