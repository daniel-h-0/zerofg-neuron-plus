# Host-scheduled interpolation

Use [inline.h](inline.h) for application-defined frame times. Use the
[presenter adapter](APP.md) for scheduling by the portable presenter.
Select one scheduler per stream.

If the inputs are five display intervals apart and ticks 1, 3 and 4
are still available, submit phases 0.2, 0.6 and 0.8 in that order.
Equal quarters would place moving objects at the wrong positions
even with an accurate motion estimate.

## Build and connection

In this directory, with `ANDROID_NDK_HOME` set for Linux, run

```sh
bash build_inline.sh "$out"
```

The result contains the public C header, `libzfn.a` and an import list.
Link the archive with the Android C++ runtime, `android` and `log`.
The script also compiles a C11 caller and checks that the library has
no dependency on a specific loader, presenter or FastRPC client. Build
the worker separately for the required height.

* Give `zfn_open` a trusted, connected Unix `SOCK_SEQPACKET` endpoint.
  It consumes the descriptor on every path. [launch.hpp](launch.hpp)
  illustrates one way for a test program to pass the other end to the
  matching [owner](owner.cpp). The owner
  [loads FastRPC itself](../../../../BUILD.md#how-the-owner-finds-fastrpc),
  so an app can start it from its own library folder. Process launch, authentication, sandbox
  setup, lifecycle and recovery belong to the host.
* Open one serialized session per stream. Select 1280×720 or 1920×1080,
  mode 52 through the worker's [latest mode](../../adaptive/modes.h),
  one to four workers and a supported corner (1–3).
  Setup verifies the geometry and timed-call capability before handing
  any buffers to the caller. A legacy client can still use the original
  request format with a new worker. A timed client declines an old peer.
* Import each borrowed, linear, tightly packed RGBA8 `AHardwareBuffer`
  once. Slots 0–2 hold inputs and 3–8 hold generated images.
  The host owns all Vulkan synchronization. See
  [check_inline_vk.cpp](check_inline_vk.cpp) and
  [linear.hpp](../../linear.hpp) for a tested import path using
  DMA-BUF, explicit modifiers and foreign queue ownership. Turnip offers
  these. Qualcomm's own driver does not. There,
  [neuron_ahb.h](neuron_ahb.h) imports the buffers as Android images and
  checks how the driver stores them. Ask the device which import it
  supports instead of keeping a list of drivers.

## Pair submission

1. Capture the new real frame B. Keep the preceding real frame A
   available. Assign each a nonzero content ID, distinct from the other
   ID. Reuse an ID and input slot together only while the bytes are
   unchanged. Rewriting a slot with a new frame always needs a fresh ID.
2. Obtain the presentation plan. For ZeroFG 1.4's
   [InlinePacer](https://github.com/ZeroFGLabs/ZeroFG/blob/v1.4.0/include/zerofg/inline_pacer.h),
   the last item is real. Pass only the earlier items, with their original
   phases. If there are none, retain B for the next pair and skip the call.
3. Choose a different free output slot for each phase. Finish input writes,
   retire earlier uses of the requested buffers, release GPU ownership to
   the external reader or writer and wait for completion. Call
   `zfn_generate` from a thread where blocking is acceptable. Never access
   these slots concurrently.
4. On success, acquire the images for the consumer and present them in
   plan order followed by B. Keep the slots busy until the final readers
   have retired. The two banks of three output slots allow readers of the
   previous batch to finish while the next batch runs.
5. On `ZFN_INVALID`, discard the request. It was rejected before dispatch.
   On `ZFN_FAILED`, stop using the session and retire the owner before
   reusing any potentially in-flight resources. **Never publish the
   contents of a rejected batch.** A host can still show its real image.

```c
zfn_pair request = {
    .a_id = 100, .b_id = 101, .a = 0, .b = 1, .count = 3,
    .output = {3, 4, 5}, .phase = {0.2f, 0.6f, 0.8f}
};
int rc = zfn_generate(session, &request);
```

Call `zfn_reset` on a seek, discontinuity or invalidated history. It does
not wait for readers or clear the application's own pacing state.
Before `zfn_close`, drain consumers and release all imports. The call
consumes the session, including on failure. Always reap a child you own.

## Cache sharing and per-pair timing

For a producer sharing Hexagon VTCM with spatial upscaling, open with
`zfn_open_cached(&session, fd, &options, ZFN_CACHE_PAIR)` (or `ZFN_CACHE_DIRECT` /
`ZFN_CACHE_LEVELS`). Serialize the upscaler and generation across the **whole**
blocking call; the worker borrows the geometry-specific VTCM window per call and
releases it even on error. Optional per-pair timing (`timing.h`, built via
`bash build_inline.sh "$out" timing`) reports `owner_ns`, `round_trip_ns`, and
the six DSP stage tick counts without extra socket traffic.

## Optional source timestamps

A phase tells us where to draw between A and B. It says nothing about
how long the camera moved before A. For example, a camera moving at
constant speed travels twice as far in a 32 ms frame as in a 16 ms
frame. Treating those displacements as two equal time steps looks like
acceleration. Mode 69 and later can use the actual source intervals to
avoid this mistake.

Use this experiment only when the application has **both real sampling
times** on the same monotonic timeline in nanoseconds. Use ordinary
`zfn_open` if you have only packet arrivals, completion times, display
deadlines or an estimate of FPS. A game that updates its camera in
discrete steps may look better with the ordinary path even with perfect
times. Both paths take the original presentation phases.

```c
// Open once. Set options.mode to 69 for this example.
int rc = zfn_open_clocked(&session, owned_fd, &options, 0);
// Later, in the same serialized submission loop as above
if (rc == ZFN_OK)
    rc = zfn_generate_clocked(session, &request, a_ns, b_ns, NULL, NULL);
```

* The last argument to `zfn_open_clocked` is 0 for one completion
  or 1 for the progressive option below. Pass a callback only on a
  progressive session. A null callback waits for all images.
* A clocked session accepts only `zfn_generate_clocked`. The first time
  can be zero. Require `0 < b_ns - a_ns <= UINT32_MAX`. The client
  sends only that difference to the worker in an extended packet.
  Original packet sizes and RPC entry points are unchanged. Rebuild
  both peers and the DSP module to use the extension.
* The previous B and the new A must agree in slot, ID **and timestamp**
  to reuse history. Otherwise the sequence starts over. Still call
  `zfn_reset` on a source reset or seek. The worker updates history
  once per submitted pair, including when the later images are released
  separately.
* It takes at least three qualifying pairs to bend a trajectory.
  Only a continuous whole-frame camera fit can use the correction.
  Local block motion, side scrolling, scene cuts and motion records
  for real frames keep their regular timing. This switch leaves the
  presentation scheduler and buffer ownership with the host.

## Optional early completion

When the first synthetic image has a tighter deadline than the others,
use `zfn_open_progressive` instead of `zfn_open`. Both the owner and DSP
module must advertise support. An old peer refuses this option before
sending any images. Ordinary sessions still use one request per pair
and one worker call. The two-stage path does more work. Measure frame
age and spacing in your host before choosing it.

Call `zfn_generate_progressive(session, &request, ready, context)` with a
non-null callback. For **two or three** outputs the client calls
`ready(context)` once, on the calling thread, after the first image has
been written and flushed. It may be read immediately. Hand the lease for
that slot to the presenter and return promptly. The callback must not
throw, block or reenter the API. Never use it as permission to recycle a
slot that still has a reader. A **single** output completes at return,
without any callback. `zfn_generate` on a negotiated session waits for
both replies without publishing an early slot.

* Hold both inputs and every unreleased slot until the call succeeds.
  On failure retire the owner as usual. An image already released by the
  callback stays valid. Discard all unreleased slots.
* Use the **original** plan, including all phases. The worker computes
  scene decisions and motion once and renders the first phase. It keeps
  the plans, reads fresh copies of the sources and draws the remainder.
  No local pixel memory is assumed to survive across RPC calls.
* Record completion against every output deadline. For a two-stage plan
  with timestamps `t0 < t1`, the effective completion relative to the
  first deadline is `max(first, finish - (t1 - t0))`. This charges a
  long second stage to the estimator. Include the host's copy and latch
  costs when planning actual scanout.

To check this path without a presenter, add `first` as the last argument
to the CPU probe below. It reads the complete first output inside the
callback and checks it again after the other outputs finish. The probe
intentionally stalls the caller and must stay out of performance tests.

## Precision and tests

The client accepts one to three increasing, finite phases inside (0, 1).
It looks for a common denominator of at most 255. The maximum phase
rounding error is 0.5/255 of the A–B interval. The client declines phases
closer than that to an endpoint or to one another, and any batch with no
suitable grid. The worker preserves the existing thirds and quarters.
Other phases use the rational position for spatial sampling and round
color weights to 1/256. Input identities remain local to the client.

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror test_interval.cpp -o "$out/interval"
"$out/interval"
bash build_inline_checks.sh "$out"
# Also build the optional Vulkan and InlinePacer probe
bash build_inline_checks.sh "$out" "$zerofg" "$adrenotools" "$loader"
```

On an appropriately configured target, run `probe720 OWNER FILE` or
`vkprobe720 OWNER FILE`, with corresponding 1080p binaries for the other
size. Supply at least 17 consecutive, tightly packed RGBA8 images of the
selected size in one file. The Vulkan probe takes the same driver setup
as the resident harness. Both compare rendered pixels with an independent
execution of the scalar path and check for stale inputs. They print
difference counts for inspection. The Vulkan probe varies scheduling
and readiness with synthetic timestamps and waits for fences. Its
execution time is unsuitable for estimating gameplay FPS.
