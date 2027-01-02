# ZeroFG presenter integration

[Overview](../../../../README.md) · [Build](../../../../BUILD.md) · [Public header](consumer.hpp) · [Working integration](../surface/session.hpp) · [Diagnostics](../../../../docs/validation.md)

The app provides access to Vulkan Device B and one connected file descriptor. A separate Android process, `owner`, talks to the compute DSP through FastRPC. It allocates and maps the shared buffers. The app receives their handles once. Frame requests then carry slot numbers and control data, so no frame payload travels through the socket.

**The central rule is to poll before Post.** An accepted request reserves an image. The worker may still be writing it. There is no GPU completion semaphore for this generator. **[ZeroFG 1.4](https://github.com/ZeroFGLabs/ZeroFG/releases/tag/v1.4.0) (`e642f8d`) polls and gates Post by itself, so it needs no patch.** On an older checkout such as 1.3.0 (`2d15f6e9`), apply [`host-poll.patch`](../host-poll.patch) before compiling the presenter. Either way, observation stays active during drain. The patch also brings the first check forward and gates both targeted and ordinary Post submissions. The startup and depth patches are independent 1.3.0 experiments.

## Session requirements

| Check | Requirement in this build |
| --- | --- |
| Host | Same portable kit headers and C++ runtime on both sides of the callback boundary. Set `VK_USE_PLATFORM_ANDROID_KHR` and match a maximum multiplier of four. |
| Device | Use the app’s Vulkan loader, graphics/compute queue 0 with transfer capability, timeline semaphores and synchronization2. Keep Device B alive through teardown. |
| External memory | Enable `VK_EXT_queue_family_foreign` in addition to the kit’s requirements, plus every [import set](#importing-the-planes) the driver lists. |
| Source | Fixed full-frame 1280×720 or 1920×1080. Choose `VK_FORMAT_R8G8B8A8_UNORM` or `VK_FORMAT_A2B10G10R10_UNORM_PACK32` to match the actual images. The first uses a copy. The second needs a blit to convert the packed channels. |
| Output | Tightly packed RGBA8. The device must support importing and sampling these images. |
| Worker | Select the matching `owner` and `libresident_skel.so` for the height. The client selects memory flags 3 for 720p and 18 for 1080p. The owner needs a working cDSP and [access to FastRPC](../../../../BUILD.md#how-the-owner-finds-fastrpc), which it loads when it starts. |
| Channel | Pass one connected, trusted Unix `SOCK_SEQPACKET` endpoint. [`launch.hpp`](launch.hpp) shows a diagnostic socket pair, inherited across process launch. It grants no additional privileges. |

[Build the client](../../../../BUILD.md#android-client) with the NDK. The archive needs the portable kit’s device implementation, its `xenia/ui/vulkan` include layout, the matching C++ runtime and Android libraries `android` and `log`. The client contains no worker, Vulkan loader or background service.

## Importing the planes

The worker's nine planes are Android hardware buffers. [transport.hpp](transport.hpp) can import them in two ways. It asks the device which ones work and keeps no list of GPUs or driver versions. By default it takes DMA-BUF if the driver offers it and Android hardware buffers otherwise.

| Import | Extensions to enable | Drivers |
| --- | --- | --- |
| DMA-BUF with a linear modifier, used first | `VK_KHR_external_memory_fd`, `VK_EXT_external_memory_dma_buf`, `VK_EXT_image_drm_format_modifier` | Turnip |
| Android hardware buffer | `VK_ANDROID_external_memory_android_hardware_buffer` | Qualcomm's own Adreno driver, and Turnip |

Set `options.transport` to `Transport::dmabuf` or `Transport::ahb` to allow only one. If no import is left, `open` throws with the reason for each.

Vulkan does not report how an Android image is stored, and the worker reads the allocation as tight rows. On this path `open` therefore has the GPU move small test windows between the planes, and compares them with a CPU mapping of the same allocation. Padded, tiled, compressed or offset storage fails `open` before the first frame. [The device check](../../../../docs/validation.md#plane-import-on-a-device) compares whole generated frames.

Both imports have run in a live game on the Thor, inside DroidDeck, where the same choice is the setting `neuron_import=auto|dmabuf|ahb`. On Qualcomm's own driver `auto` chose Android buffers. On Turnip the two imports [cost the GPU the same](../../../../integration/droiddeck-dev/zerosr/measurements/NEURON_PLANES.md#in-a-live-game).

## Callback setup

The following excerpt assumes the caller already owns `device_b` and `owned_fd`. It chooses mode 38 for a first quality comparison. The defaults are mode 37, four workers and power corner 1. [`supports`](consumer.cpp) checks shape, format, mode, worker count (1–4) and corner (1–3). Only `open` attempts the handshake and imports.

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

`open` consumes the descriptor even if construction throws. Pass these four callbacks in order to the presenter's generation arguments. They capture the generator by pointer. Keep it alive, serialize callbacks on the presenter owner and retire every callback before calling `finish()`.

## ×4 batch sequence

For input frames A and B at ×4, the presenter requests images at ¼, ½ and ¾ of the interval. The first accepted request reserves all three outputs, even if the first phase requested is the midpoint. The remaining calls for this same pair claim the corresponding slots. A [batch](../lease.hpp) has a single worker operation.

```mermaid
sequenceDiagram
    participant P as Presenter
    participant V as Vulkan queue B
    participant W as Adapter thread
    participant H as Owner and Hexagon
    P->>V: Wait on input timelines, capture A and B
    P->>W: Start one batch for three phases
    V-->>W: Capture fence signals
    W->>H: Submit source and output slot IDs
    P->>P: Poll remains pending
    H-->>W: Three images written and cache work complete
    W-->>P: Batch finished
    P->>V: Poll submits ownership acquire
    V-->>P: Publication fence signals
    P->>V: Ready slot can be sampled in Post
    P->>P: Release after the final reader retires
```

This diagram shows **default publication**. The adapter thread waits for the capture fence without holding the graphics queue. The presenter's polls advance publication. A finished DSP call alone does not make the image readable on Vulkan.

### Matching and reuse

* Requests use distinct, nonzero source IDs, distinct images and views, shader-read-only layouts, the session extent for both physical and logical size, and one or two distinct timeline waits with nonzero values.
* `frame_count` is the multiplier. `frame_index` ranges from 1 to `frame_count − 1`. The phase must equal `float(frame_index) / frame_count`. Compute it that way for thirds too.
* Calls for the same pair must keep the image and view identities, factor, wait order, semaphores and values unchanged. A phase already held cannot be claimed a second time.
* On the next pair B → C, the adapter compares the ID, image and view for B. A match lets it capture just C. A discontinuity starts a cold sequence and captures both sources. An older held output remains pinned until released.
* The owner shares nine buffers, three for sources and six for generated images. The current adapter can lease at most six outputs. A new pair must fit all its phases at once. Do not derive a buffer index from a timestamp. Use the returned `synthetic_index`.

See [lease planning](../lease.hpp), [capture commands](../commands.hpp), [the state machine](../adapter.hpp) and [buffer import](../../linear.hpp).

## Polling and image readiness

| Return | `ready` | Presenter action |
| --- | --- | --- |
| `true` | `false` | Keep the slot and schedule another poll. No image may be sampled yet. |
| `true` | `true` | The slot was observed. Follow the selected ownership path below. Release only after the last consumer retires. |
| `false` | `false` | The request or session failed. Do not sample the image. Inspect `failure_stage` and follow the [failure guide](../../../../docs/validation.md#session-failures). |

![Default publication acquires ownership before the ready poll. With integrated Post, readiness comes first and the acquire must precede sampling in Post.](../../../../docs/figures/ownership.svg)

**Default publication** submits a separate acquire on B:0 and waits for its fence through subsequent polls. The ready image is in shader-read-only layout. This is the simplest integration.

**Integrated Post** moves the acquire into the first sampling submission. Choose it only if the application controls every downstream reader.

1. Call `integrate_post()` before the first request. A ready poll now confirms DSP completion. The acquire is still due.
2. Call `acquire_for_post(command_buffer, synthetic_image)` before sampling. Keep the returned token with that recording.
3. Immediately after successful submission on B:0, call `acquired_by_post(token)`. Do so even if later fence export fails. If recording is abandoned, discard the token and record the acquire again.

See [the Post implementation](../surface/draw.hpp). A separate publication submission disappears on this path. The synchronization work remains.

## Shutdown and restart

Stop new inputs. Continue polling outstanding work while draining Post and later readers. Release observed leases after those readers retire. Stop the adapter and retire callbacks. Call `finish()` and check its result, then destroy the generator before Device B.

`finish()` destroys Vulkan imports before the owner unmaps the slots. It keeps the Android buffer handles until the owner's closing reply. A failed release, a held slot at shutdown or a failed close invalidates the session. After a fatal error, disconnect or resolution change, establish a fresh connection. There is no automatic switch to GPU motion.

Opening and finishing can block. The diagnostic launcher assumes trusted, version-matched peers. A shipping host still needs process supervision, lifecycle coordination and a way to retire pending readers if a driver stalls. The C++ interface and [wire records](wire.hpp) are experimental.
