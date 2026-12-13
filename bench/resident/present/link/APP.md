# ZeroFG Neuron+ client for Android

This is a local evaluation build of a generator for the [ZeroFG portable kit](https://github.com/hy300leosquizz-ctrl/ZeroFG/tree/2d15f6e935aae056fabb57a8fde196475fb92a77/host/portable). It takes a borrowed Device B and a trusted, connected worker endpoint. There is no app, driver, worker or background service inside the client library.

## Build against the same kit

Use the Android NDK for Linux, arm64-v8a, API 33, C++20 and matching libc++ options on both sides of the callback boundary. The local test used NDK 30.0.16248370. From this source directory, run the following with a separate output directory.

```sh
bash build_consumer.sh "$out" "$zerofg"
```

The script checks the undefined symbols, tests a separate consumer with only the public interface and the upstream kit, and emits `consumer.hpp` and `libzerofg_hexagon.a`. Include the portable kit's headers plus its usual `xenia/ui/vulkan` header layout. Define `VK_USE_PLATFORM_ANDROID_KHR`. Link the archive into the same program as the kit's portable device implementation, Android system libraries (`android`, `log`) and C++ runtime. Match the kit's maximum MFG count of four.

**Apply `host-poll.patch` to the matching presenter source before compiling the host.** The presenter must gate Post on readiness for outputs without a GPU timeline signal. With the unpatched presenter a callback can be asked to sample a buffer the worker is still writing. The [source patch](../host-poll.patch) is one directory up. The startup and depth patches are optional timing experiments.

## Connecting

1. Use the application's Vulkan loader and its own Device B. Enable timeline semaphores, synchronization2, `VK_KHR_external_memory_fd`, `VK_EXT_external_memory_dma_buf`, `VK_EXT_queue_family_foreign` and `VK_EXT_image_drm_format_modifier` in addition to the portable host kit's normal requirements. Use graphics/compute queue 0 with transfer capability. The worker supplies tightly packed linear RGBA8 buffers with an explicit modifier. Imports and blit support are verified on connection.
2. Arrange a preconnected, trusted Unix `SOCK_SEQPACKET` endpoint with a matching worker. The worker needs a working cDSP and the matching skeleton. It owns buffer allocation, registration, mapping and cache management. Use a fresh session after a resolution change, fatal error or disconnect. The endpoint is consumed even on failure. `supports` checks options only. `open` can throw and must run during setup.
3. The following objects are the four generation arguments to the portable kit's presenter creation function, in order. Keep the generator alive until the presenter and every reader have retired. Set the source format to match the real images. Use `VK_FORMAT_R8G8B8A8_UNORM` for RGBA8.

```cpp
#include "consumer.hpp"

using zerofg_hexagon::Generator;
zerofg_hexagon::Options options;
options.extent = {1280, 720};
options.input = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
options.mode = 38;
auto generator = Generator::open(device_b, owned_fd, options);
auto generate = generator->generation();
auto poll = generator->polling();
auto release = generator->releasing();
auto stop = generator->stopping();
```

4. Serialize these callbacks on the presenter owner. The default path publishes finished RGBA8 images on B:0. Poll the slot until ready, sample it in shader-read layout and release it only after the last consumer retires. Treat a failed poll or fatal error as an unsuccessful batch. Never feed such an image to Post. Motion stays on Hexagon. No GPU motion fallback is provided.
5. Optionally move the acquire into Post. Call `integrate_post()` before the first request. After a successful ready poll, call `acquire_for_post(command_buffer, synthetic_image)` before the first sampling operation. Pass its token to `acquired_by_post(token)` immediately after a successful submission on B:0. If recording was abandoned, discard that token and record the acquire again. Use this contract only when all downstream readers follow it.
6. Stop new inputs, drain queued consumers, release all slots, retire the callbacks and call `finish()` before destroying the generator and then Device B. Treat false as an unsuccessful session. Opening and finishing can block. A stalled driver needs separate process supervision in a shipping host.

## Evaluation limits

The worker tested on Thor used four Hexagon workers with corner 1. The validated choices include the fast two-layer path (29), retained layers (37) and filtered motion (38). The two supported extents are 1280×720 and 1920×1080. The worker must be compiled for the chosen extent. On Thor the smaller worker uses local-memory flags 3, the larger one uses 18. Only fixed-size, consistently formatted, full-frame inputs have been tested. This is an experimental C++ interface with no stable binary compatibility promise. Do not expose the private control protocol to untrusted callers.
