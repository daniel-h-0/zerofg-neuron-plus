# Interpolate at the times chosen by a host

Use [inline.h](inline.h) when the application already schedules the real
and generated frames. The separate [presenter adapter](APP.md) lets the
portable presenter own that job. Choose one scheduler per stream.

For example, suppose the real images are five display intervals apart,
and only ticks 1, 3 and 4 can still be shown. Send phases 0.2, 0.6 and
0.8 in that order. Splitting the same gap into equal quarters puts moving
objects at the wrong positions even if the motion estimate is perfect.

## Build and connect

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
  matching [owner](owner.cpp). Process launch, authentication, sandbox
  setup, lifecycle and recovery belong to the host.
* Open one serialized session per stream. Select 1280×720 or 1920×1080,
  mode 52–55, one to four workers and a supported corner (1–3).
  Setup verifies the geometry and timed-call capability before handing
  any buffers to the caller. A legacy client can still use the original
  request format with a new worker. A timed client declines an old peer.
* Import each borrowed, linear, tightly packed RGBA8 `AHardwareBuffer`
  once. Slots 0–2 hold inputs and 3–8 hold generated images.
  The host owns all Vulkan synchronization. See
  [check_inline_vk.cpp](check_inline_vk.cpp) and
  [linear.hpp](../../linear.hpp) for one tested import path using
  DMA-BUF, explicit modifiers and foreign queue ownership.

## Submit a pair

1. Capture the new real frame B. Keep the preceding real frame A
   available. Assign each a nonzero content ID, distinct from the other
   ID. Reuse an ID and input slot together only while the bytes are
   unchanged. Rewriting a slot with a new frame always needs a fresh ID.
2. Obtain the presentation plan. For ZeroFG's
   [InlinePacer](https://github.com/hy300leosquizz-ctrl/ZeroFG/blob/2d15f6e935aae056fabb57a8fde196475fb92a77/include/zerofg/inline_pacer.h),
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
