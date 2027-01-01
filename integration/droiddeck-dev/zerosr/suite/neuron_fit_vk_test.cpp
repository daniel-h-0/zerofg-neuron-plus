// Host Vulkan test of the Neuron+ fit stage in compositor/framegen_neuron.cpp.
//
// It includes the production backend the way tests/native/neuron_queue_test.cpp does, and stubs
// only DroidDeck's submission boundary, the DMA-BUF import (the worker's linear planes become
// local linear or optimal images), foreign ownership and the DSP. The "worker" here generates nothing: the
// test copies the input plane into the output plane, so the generated frame that comes back is the
// fitted input mapped back, and the round trip can be checked.
//
// What it checks, per case (game size, neuron_fit, canvas, route):
//   - the session's canvas and the plan agree with neuron_fit.h, and the worker is opened at the
//     canvas size;
//   - the real frame handed back is the game frame, bit-exact, at the game's size;
//   - the input plane: the picture rectangle and the edge-filled border, against a CPU model of
//     vkCmdBlitImage (exact for copies and nearest filtering, within kLinearTol for bilinear);
//   - the generated frame mapped back to the game's size, against the same CPU model applied to the
//     canvas the GPU produced;
//   - at the native sizes the fit records no blit, and the transfer counts are today's;
//   - a fit that is off or refused leaves the session closed and logs today's "unsupported" line;
//   - which import the backend picks for what a driver offers, and what it logs when there is none;
//   - with FIT_IMPORT=ahb, the same cases through the Android import, whose planes are then real memory
//     files, with the backend's own probe, import and layout check in the path, and sessions on drivers
//     that pad these images or hide their writes, which must end in pass-through;
//   - the worker's planes are touched only between a foreign acquire and its release;
//   - zero Vulkan validation messages (with synchronization validation) while the cases run, when
//     FIT_VALIDATION=1 and the Khronos layer is on VK_LAYER_PATH.
//
// What it cannot check: a real driver's DMA-BUF or AHardwareBuffer import, Turnip's blit support on linear images
// (report item M4), foreign queue ownership, and any GPU time on the Thor (M3).
#include <cassert>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <fcntl.h>
#include <iterator>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>
#include <atomic>

#define JSR_CONF_PATH "fit_vk_test_compositor.conf"
static std::atomic_int peer{-1};
static int local_socket(int fd, const sockaddr *, socklen_t) {
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair));
    assert(dup2(pair[0], fd) == fd);
    close(pair[0]);
    assert(peer.exchange(pair[1]) == -1);
    return 0;
}
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
// The mock planes are memory files, which have no DMA-BUF cache calls.
static int local_ioctl(int, unsigned long request, const void *) {
    assert(request == DMA_BUF_IOCTL_SYNC);
    return 0;
}
#define connect local_socket
#define ioctl local_ioctl
#include "../compositor/framegen_neuron.cpp"
#undef ioctl
#undef connect

#define OK(call) do { VkResult rc_ = (call); if (rc_ != VK_SUCCESS) { \
    std::printf("FAIL %s:%d %s = %d\n", __FILE__, __LINE__, #call, int(rc_)); std::exit(1); } } while (0)
static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; std::printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond); \
    std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

#include "../tests/native/mock_plane.h"
#include "../tests/native/mock_ahb.h"

static bool use_ahb() {
    static const bool on = getenv("FIT_IMPORT") && !strcmp(getenv("FIT_IMPORT"), "ahb");
    return on;
}

static VkImageTiling mock_tiling() {
    return getenv("FIT_LINEAR") ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;
}

struct zfn_session { AHardwareBuffer buffer; FILE *file; int pitch; int w, h; };
static zfn_session session{};
static std::atomic<unsigned> opens{0}, closes{0}, generations{0};
static std::atomic<int> gen_b{-1}, gen_out{-1};
static unsigned blits, blit_regions, copies, barrier_calls;
static std::vector<std::string> logs;
static constexpr VkFormat rgba = VK_FORMAT_R8G8B8A8_UNORM;
static VkCommandPool pool;
static VkCommandBuffer input;
static std::vector<VkFence> fences;
static uint64_t display_counter;

extern "C" {
int zfn_open_cached(zfn_session **out, int fd, const zfn_options *opts, int) {
    close(peer.exchange(-1));
    close(fd);
    assert(!session.file);
    session.file = tmpfile();
    session.pitch = opts->width * 4;
    session.w = opts->width;
    session.h = opts->height;
    const auto bytes = mock_plane_bytes(g_dev, opts->width, opts->height, mock_tiling());
    assert(session.file && !ftruncate(fileno(session.file), bytes));
    if (use_ahb()) mock_ahb::open_planes(opts->width, opts->height);
    *out = &session;
    opens++;
    return ZFN_OK;
}
AHardwareBuffer *zfn_image(zfn_session *s, int32_t slot) {
    assert(s == &session && slot >= 0 && slot < ZFN_SLOTS);
    return use_ahb() ? &mock_ahb::plane[slot] : &s->buffer;
}
int zfn_generate(zfn_session *s, const zfn_pair *p) {
    assert(s == &session && p->count == 1);
    gen_b = p->b;
    gen_out = p->output[0];
    generations++;
    return ZFN_OK;
}
void zfn_reset(zfn_session *) {}
int zfn_close(zfn_session *s) {
    assert(s == &session && s->file);
    fclose(s->file);
    s->file = nullptr;
    if (use_ahb()) mock_ahb::close_planes();
    mock_ahb::forget();
    closes++;
    return ZFN_OK;
}
int vkp_completion_unknown() { return 0; }
int vkp_framegen_wait_idle() { return vkDeviceWaitIdle(g_dev) == VK_SUCCESS; }
int vkp_queue_supported() { return 1; }
int vkp_pass_can_queue() { return 1; }
void vkp_effects_forget_image(VkImage) {}
void droiddeck_log(const char *, const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    logs.emplace_back(line);
    std::printf("  log: %s\n", line);
}
int jsr_feedback_arm(VkCommandBuffer) { return 0; }
void jsr_feedback_ready(uint64_t, uint64_t) { assert(false); }
uint64_t jsr_pair_claim(VkCommandBuffer, uint64_t *display) {
    *display = ++display_counter;
    return 0;
}
void jsr_pair_complete(uint64_t, int, uint64_t) {}
void jsr_before_generation(uint64_t) {}
}

int AHardwareBuffer_sendHandleToUnixSocket(AHardwareBuffer *buffer, int sock) {
    assert(use_ahb() ? buffer->fd >= 0 : buffer == &session.buffer);
    char byte = 0;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))]{};
    iovec v{&byte, 1};
    msghdr msg{};
    msg.msg_iov = &v;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    auto *c = CMSG_FIRSTHDR(&msg);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    int fd = use_ahb() ? buffer->fd : fileno(session.file);
    memcpy(CMSG_DATA(c), &fd, sizeof(fd));
    return sendmsg(sock, &msg, 0) == 1 ? 0 : -1;
}

// ── Validation messages ─────────────────────────────────────────────────────────────────────────
static std::atomic<unsigned> vk_messages{0};
static bool counting = false;
static unsigned setup_messages = 0;
static VKAPI_ATTR VkBool32 VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                 VkDebugUtilsMessageTypeFlagsEXT,
                                                 const VkDebugUtilsMessengerCallbackDataEXT *data, void *) {
    if (severity < VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) return VK_FALSE;
    if (counting) vk_messages++;
    else setup_messages++;
    std::printf("  %s validation: %.400s\n", counting ? "CASE" : "setup", data->pMessage);
    return VK_FALSE;
}

// ── Emulation of the import (as in tests/native/neuron_queue_test.cpp) ───────────────────────────
static void install_emulation() {
    std::printf("worker planes: %s\n", use_ahb() ? "Android import" : getenv("FIT_LINEAR") ? "linear" : "optimal");
    assert(g_ready && g_nvk.CmdPipelineBarrier && g_nvk.CmdBlitImage);
    g_nvk.CmdPipelineBarrier = [](VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                                 VkDependencyFlags flags, uint32_t nm, const VkMemoryBarrier *mem, uint32_t nb,
                                 const VkBufferMemoryBarrier *buf, uint32_t ni, const VkImageMemoryBarrier *img) {
        VkImageMemoryBarrier local[ZFN_SLOTS]{};
        barrier_calls++;
        assert(ni <= ZFN_SLOTS);
        mock_ahb::track(ni, img);
        for (unsigned i = 0; i < ni; ++i) {
            local[i] = img[i];
            local[i].srcQueueFamilyIndex = local[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        }
        vkCmdPipelineBarrier(cmd, src, dst, flags, nm, mem, nb, buf, ni, local);
    };
    g_nvk.CmdBlitImage = [](VkCommandBuffer cmd, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl,
                            uint32_t n, const VkImageBlit *r, VkFilter f) {
        mock_ahb::used(s);
        mock_ahb::used(d);
        blits++;
        blit_regions += n;
        vkCmdBlitImage(cmd, s, sl, d, dl, n, r, f);
    };
    g_nvk.CmdCopyImage = [](VkCommandBuffer cmd, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl,
                            uint32_t n, const VkImageCopy *r) {
        mock_ahb::used(s);
        mock_ahb::used(d);
        copies++;
        vkCmdCopyImage(cmd, s, sl, d, dl, n, r);
    };
    if (use_ahb()) {
        // The backend's own probe must have accepted the mock driver.
        assert(g_caps_ok && !g_dmabuf_ok && g_ahb.ok());
        g_nvk.CreateImage = mock_ahb::create_image;
        g_nvk.AllocateMemory = mock_ahb::allocate;
        g_nvk.FreeMemory = mock_ahb::free_memory;
        return;
    }
    g_caps_ok = g_dmabuf_ok = true;
    g_nvk.CreateImage = [](VkDevice dev, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *img) {
        auto local = *ci;
        local.pNext = nullptr;
        if (ci->tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT)
            local.tiling = mock_tiling();
        return vkCreateImage(dev, &local, a, img);
    };
    g_nvk.GetMemoryFdPropertiesKHR = [](VkDevice, VkExternalMemoryHandleTypeFlagBits, int,
                                       VkMemoryFdPropertiesKHR *props) {
        props->memoryTypeBits = UINT32_MAX;
        return VK_SUCCESS;
    };
    g_nvk.AllocateMemory = [](VkDevice dev, const VkMemoryAllocateInfo *ai, const VkAllocationCallbacks *a,
                              VkDeviceMemory *mem) {
        auto local = *ai;
        local.pNext = nullptr;
        if (ai->pNext) {
            // The importer must already have been given enough space.
            VkMemoryRequirements r{};
            vkGetImageMemoryRequirements(dev, static_cast<const VkMemoryDedicatedAllocateInfo *>(
                static_cast<const VkImportMemoryFdInfoKHR *>(ai->pNext)->pNext)->image, &r);
            assert(local.allocationSize >= r.size);
        }
        const auto rc = vkAllocateMemory(dev, &local, a, mem);
        if (ai->pNext && rc == VK_SUCCESS) close(static_cast<const VkImportMemoryFdInfoKHR *>(ai->pNext)->fd);
        return rc;
    };
    g_nvk.GetImageSubresourceLayout = [](VkDevice, VkImage, const VkImageSubresource *, VkSubresourceLayout *l) {
        *l = {};
        l->rowPitch = session.pitch;
    };
    // Turnip's answer for DRM_FORMAT_MOD_LINEAR is what M4 settles; the host claims the direct route's needs.
    g_fit_linear_features = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    g_fit_features_known = true;
}

static VkCommandBuffer begin() {
    VkCommandBuffer cmd{};
    VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    a.commandPool = pool;
    a.commandBufferCount = 1;
    OK(vkAllocateCommandBuffers(g_dev, &a, &cmd));
    VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    OK(vkBeginCommandBuffer(cmd, &b));
    return cmd;
}

static void full_barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    m.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    m.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &m,
                         0, nullptr, 0, nullptr);
}

static void submit_wait(VkCommandBuffer cmd) {
    OK(vkEndCommandBuffer(cmd));
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &cmd;
    OK(vkQueueSubmit(g_queue, 1, &s, VK_NULL_HANDLE));
    OK(vkQueueWaitIdle(g_queue));
    vkFreeCommandBuffers(g_dev, pool, 1, &cmd);
}

extern "C" VkFence vkp_pass_queue_neuron(VkFence *fold) {
    *fold = VK_NULL_HANDLE;
    VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence{};
    OK(vkCreateFence(g_dev, &info, nullptr, &fence));
    fences.push_back(fence);
    OK(vkEndCommandBuffer(input));
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &input;
    OK(vkQueueSubmit(g_queue, 1, &s, fence));
    return fence;
}

// ── Images and buffers ──────────────────────────────────────────────────────────────────────────
struct Image { VkImage img = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; uint32_t w = 0, h = 0; };

static Image make_image(uint32_t w, uint32_t h) {
    Image r{VK_NULL_HANDLE, VK_NULL_HANDLE, w, h};
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = rgba;
    ci.extent = {w, h, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    OK(vkCreateImage(g_dev, &ci, nullptr, &r.img));
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(g_dev, r.img, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem_type(req.memoryTypeBits, 0);
    OK(vkAllocateMemory(g_dev, &ai, nullptr, &r.mem));
    OK(vkBindImageMemory(g_dev, r.img, r.mem, 0));
    auto cmd = begin();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.image = r.img;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                         0, nullptr, 1, &b);
    submit_wait(cmd);
    return r;
}

static void drop_image(Image &i) {
    vkDestroyImage(g_dev, i.img, nullptr);
    vkFreeMemory(g_dev, i.mem, nullptr);
    i = {};
}

struct Buffer { VkBuffer buf; VkDeviceMemory mem; void *map; };
static Buffer make_buffer(VkDeviceSize size) {
    Buffer b{};
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bi.size = size;
    OK(vkCreateBuffer(g_dev, &bi, nullptr, &b.buf));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(g_dev, b.buf, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    OK(vkAllocateMemory(g_dev, &ai, nullptr, &b.mem));
    OK(vkBindBufferMemory(g_dev, b.buf, b.mem, 0));
    OK(vkMapMemory(g_dev, b.mem, 0, VK_WHOLE_SIZE, 0, &b.map));
    return b;
}
static void drop_buffer(Buffer &b) {
    vkUnmapMemory(g_dev, b.mem);
    vkDestroyBuffer(g_dev, b.buf, nullptr);
    vkFreeMemory(g_dev, b.mem, nullptr);
}

using Pixels = std::vector<unsigned char>;

static void upload(VkImage img, uint32_t w, uint32_t h, const Pixels &px) {
    Buffer b = make_buffer(px.size());
    memcpy(b.map, px.data(), px.size());
    auto cmd = begin();
    full_barrier(cmd);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, b.buf, img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    full_barrier(cmd);
    submit_wait(cmd);
    drop_buffer(b);
}

static Pixels readback(VkImage img, uint32_t w, uint32_t h) {
    Buffer b = make_buffer(VkDeviceSize(w) * h * 4);
    auto cmd = begin();
    full_barrier(cmd);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_GENERAL, b.buf, 1, &c);
    full_barrier(cmd);
    submit_wait(cmd);
    Pixels px(size_t(w) * h * 4);
    memcpy(px.data(), b.map, px.size());
    drop_buffer(b);
    return px;
}

// A smooth test picture with distinct edges: red ramps across, green down, blue a low-frequency
// wave, alpha opaque.
static Pixels picture(uint32_t w, uint32_t h) {
    Pixels px(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            unsigned char *p = &px[(size_t(y) * w + x) * 4];
            p[0] = static_cast<unsigned char>(std::lround(255.0 * x / (w - 1)));
            p[1] = static_cast<unsigned char>(std::lround(255.0 * y / (h - 1)));
            p[2] = static_cast<unsigned char>(std::lround(128 + 100 * std::sin(6.2831853 * x / 97.0) *
                                                                  std::cos(6.2831853 * y / 89.0)));
            p[3] = 255;
        }
    return px;
}

// ── CPU model of vkCmdBlitImage (unnormalized coordinates, clamp to the image's edge) ─────────────
struct View { const Pixels *px; uint32_t w, h; };
static double texel(const View &v, int x, int y, int c) {
    x = std::clamp(x, 0, int(v.w) - 1);
    y = std::clamp(y, 0, int(v.h) - 1);
    return (*v.px)[(size_t(y) * v.w + size_t(x)) * 4 + size_t(c)];
}
// Expected value range of destination pixel (i, j) of a region: for nearest filtering both sides of
// an exact tie are allowed; for linear filtering a single value.
static void expect(const View &src, const nfit::Region &r, bool linear, int i, int j, int c, double *lo, double *hi) {
    const double u = r.sx0 + (i + 0.5 - r.dx0) * double(r.sx1 - r.sx0) / double(r.dx1 - r.dx0);
    const double v = r.sy0 + (j + 0.5 - r.dy0) * double(r.sy1 - r.sy0) / double(r.dy1 - r.dy0);
    if (!linear) {
        *lo = 1e9;
        *hi = -1e9;
        for (double du : {-1e-4, 1e-4})
            for (double dv : {-1e-4, 1e-4}) {
                const double t = texel(src, int(std::floor(u + du)), int(std::floor(v + dv)), c);
                *lo = std::min(*lo, t);
                *hi = std::max(*hi, t);
            }
        return;
    }
    const double x = u - 0.5, y = v - 0.5;
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const double fx = x - x0, fy = y - y0;
    const double t = (1 - fx) * (1 - fy) * texel(src, x0, y0, c) + fx * (1 - fy) * texel(src, x0 + 1, y0, c) +
                     (1 - fx) * fy * texel(src, x0, y0 + 1, c) + fx * fy * texel(src, x0 + 1, y0 + 1, c);
    *lo = *hi = t;
}

struct Diff { double max = 0; unsigned bad = 0; size_t n = 0; };
static constexpr double kLinearTol = 2.0;  // Lavapipe's filter arithmetic and 8-bit rounding
static void compare_region(const View &src, const Pixels &dst, uint32_t dw, const nfit::Region &r, bool linear,
                           bool exact, Diff *d) {
    const double tol = exact ? 0.0 : kLinearTol;
    for (int j = r.dy0; j < r.dy1; ++j)
        for (int i = r.dx0; i < r.dx1; ++i)
            for (int c = 0; c < 4; ++c) {
                double lo, hi;
                expect(src, r, linear, i, j, c, &lo, &hi);
                const double got = dst[(size_t(j) * dw + size_t(i)) * 4 + size_t(c)];
                const double e = got < lo ? lo - got : got > hi ? got - hi : 0.0;
                d->max = std::max(d->max, e);
                d->bad += e > tol + 0.5;  // +0.5: the model is real-valued, the image is 8-bit
                d->n++;
            }
}

// ── One case ────────────────────────────────────────────────────────────────────────────────────
static bool wait_ready(uint32_t w, uint32_t h) {
    const double limit = now_ms() + 3000;
    do {
        if (!fge_neuron_prepare(w, h, rgba)) return false;
        const int st = fge_neuron_session_state();
        if (st == FGE_NEURON_READY) return true;
        if (st == FGE_NEURON_UNSUPPORTED) return false;
        usleep(500);
    } while (now_ms() < limit);
    return false;
}

static bool saw_log(const char *needle) {
    for (const auto &l : logs)
        if (l.find(needle) != std::string::npos) return true;
    return false;
}

struct Case { uint32_t w, h; int fit, canvas, route, time; bool expect_open; const char *note; };

static void run_case(const Case &k) {
    char tag[160];
    std::snprintf(tag, sizeof(tag), "%ux%u neuron_fit=%s canvas=%d route=%s%s", k.w, k.h, nfit::mode_name(k.fit),
                  k.canvas, k.route ? "staged" : "direct", k.time ? " time=1" : "");
    std::printf("== case %s (%s)\n", tag, k.note);
    logs.clear();
    g_conf_fit = k.fit;
    g_conf_fit_canvas = k.canvas;
    g_conf_fit_route = k.route;
    g_conf_fit_time = k.time;
    g_last_try_ms = 0;
    const unsigned opens0 = opens;
    assert(fge_neuron_start());
    fge_neuron_configure(2, 120);
    const bool open = wait_ready(k.w, k.h);
    const nfit::Plan want = nfit::plan(k.w, k.h, k.fit, k.canvas);
    CHECK(open == k.expect_open, "%s: open=%d", tag, open);
    if (!open) {
        CHECK(fge_neuron_session_state() == FGE_NEURON_UNSUPPORTED && !g_sess && opens == opens0,
              "%s: refused size left a session", tag);
        CHECK(saw_log("unsupported (Neuron+ supports 1280x720 and 1920x1080); passing through real frames"),
              "%s: today's unsupported line missing", tag);
        if (k.fit != nfit::kOff) CHECK(saw_log("fit refused for"), "%s: no refusal reason", tag);
        fge_neuron_stop();
        return;
    }
    const uint32_t cw = want.canvas_w, ch = want.canvas_h;
    CHECK(g_sess_w == cw && g_sess_h == ch && uint32_t(session.w) == cw && uint32_t(session.h) == ch &&
          g_game_w == k.w && g_game_h == k.h && g_fit.fitted == want.fitted &&
          g_fit.pic.x == want.pic.x && g_fit.pic.y == want.pic.y && g_fit.pic.w == want.pic.w && g_fit.pic.h == want.pic.h,
          "%s: session %ux%u (worker %dx%d) game %ux%u", tag, g_sess_w, g_sess_h, session.w, session.h, g_game_w, g_game_h);
    CHECK(want.fitted == saw_log("fit active:"), "%s: fit active line", tag);
    CHECK(!k.time || g_fit_qp, "%s: timing asked, no query pool", tag);

    Image source = make_image(k.w, k.h);
    Image outputs[ZFN_OUTPUTS];
    for (auto &o : outputs) o = make_image(k.w, k.h);
    const Pixels src_px = picture(k.w, k.h);
    upload(source.img, k.w, k.h, src_px);

    // Two consecutive inputs, so the second asks the worker for one generated frame.
    const unsigned blits0 = blits, copies0 = copies, barriers0 = barrier_calls;
    for (uint32_t serial = 1; serial <= 2; ++serial) {
        input = begin();
        full_barrier(input);
        CHECK(!fge_neuron_frame(input, source.img, 1, nullptr, nullptr, 1, serial), "%s: frame %u", tag, serial);
    }
    const unsigned in_blits = blits - blits0, in_copies = copies - copies0, in_barriers = barrier_calls - barriers0;
    for (int k2 = 0; k2 < 3000 && !fge_neuron_queue_ready(0); ++k2) usleep(1000);
    VkImage real{};
    uint32_t rw = 0, rh = 0;
    auto cmd = begin();
    CHECK(fge_neuron_queue_out(cmd, &outputs[0].img, nullptr, 1, &real, &rw, &rh) == 0, "%s: first output", tag);
    submit_wait(cmd);
    for (int k2 = 0; k2 < 3000 && !fge_neuron_queue_ready(0); ++k2) usleep(1000);
    CHECK(generations > 0 && gen_b >= 0 && gen_out >= ZFN_INPUTS, "%s: no generation request", tag);
    OK(vkQueueWaitIdle(g_queue));

    // The worker's input plane, as the NPU would read it.
    const Pixels canvas = readback(g_linear[gen_b].img, cw, ch);
    // Emulated worker: the generated plane is the input plane.
    cmd = begin();
    full_barrier(cmd);
    VkImageCopy whole{};
    whole.srcSubresource = whole.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    whole.extent = {cw, ch, 1};
    vkCmdCopyImage(cmd, g_linear[gen_b].img, VK_IMAGE_LAYOUT_GENERAL, g_linear[gen_out].img,
                   VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
    full_barrier(cmd);
    submit_wait(cmd);

    const unsigned blits1 = blits, copies1 = copies, barriers1 = barrier_calls;
    cmd = begin();
    const uint32_t gn = fge_neuron_queue_out(cmd, &outputs[0].img, nullptr, 1, &real, &rw, &rh);
    submit_wait(cmd);
    const unsigned out_blits = blits - blits1, out_copies = copies - copies1, out_barriers = barrier_calls - barriers1;
    CHECK(gn == 1, "%s: generated %u", tag, gn);
    CHECK(real && rw == k.w && rh == k.h, "%s: real frame %ux%u", tag, rw, rh);

    const Pixels real_px = readback(real, k.w, k.h);
    CHECK(real_px == src_px, "%s: real frame differs from the game frame", tag);
    const Pixels out_px = readback(outputs[0].img, k.w, k.h);

    std::printf("  transfers: input %u blits %u copies %u barrier calls (two frames); output %u blits %u copies "
                "%u barrier calls\n", in_blits, in_copies, in_barriers, out_blits, out_copies, out_barriers);
    if (!want.fitted) {
        // Native: today's commands exactly. Per input two copies and two barrier calls; per
        // generated frame one copy and two barrier calls; no blit anywhere.
        CHECK(in_blits == 0 && out_blits == 0 && in_copies == 4 && in_barriers == 4 && out_copies == 1 &&
              out_barriers == 2, "%s: native path changed", tag);
        CHECK(canvas == src_px, "%s: native plane differs from the game frame", tag);
        CHECK(out_px == src_px, "%s: native output differs", tag);
    } else {
        // Input plane: picture and border against the blit model of the source.
        const View sv{&src_px, k.w, k.h};
        Diff dp, db;
        compare_region(sv, canvas, cw, want.picture_in(), want.resample(), !want.resample(), &dp);
        nfit::Region bars[8];
        const int nb = want.border(bars);
        for (int i = 0; i < nb; ++i) compare_region(sv, canvas, cw, bars[i], false, true, &db);
        std::printf("  input plane: picture %zu values, max deviation %.2f, %u beyond tolerance; border %d regions, "
                    "%zu values, max deviation %.2f, %u beyond\n", dp.n / 4, dp.max, dp.bad, nb, db.n / 4, db.max, db.bad);
        CHECK(dp.bad == 0 && db.bad == 0, "%s: input plane", tag);
        // The device's neuron_fit_check reading, on the same plane: zero, and one when a border
        // pixel is spoiled.
        if (want.bordered()) {
            std::vector<uint32_t> words(size_t(cw) * ch);
            memcpy(words.data(), canvas.data(), canvas.size());
            uint32_t seen = 0;
            const uint32_t bad = nfit::border_mismatches(want, words.data(), cw, &seen);
            CHECK(bad == 0 && seen == cw * ch - want.pic.w * want.pic.h, "%s: border check %u of %u", tag, bad, seen);
            // A pixel the check can see: any border pixel of a 1:1 plan; for a resampled plan, one
            // that is not the reference pixel of its bar row or column (a bar two or more pixels thick).
            const uint32_t x0 = want.pic.x, y0 = want.pic.y, x1 = x0 + want.pic.w, y1 = y0 + want.pic.h;
            int sx = -1, sy = -1;
            if (!want.resample()) { sx = x0 ? 0 : int(x1); sy = x0 ? int(y0) : (y0 ? 0 : int(y1)); }
            else if (x0 >= 2) { sx = 1; sy = int(y0); }
            else if (y0 >= 2) { sx = int(x0); sy = 1; }
            else if (cw - x1 >= 2) { sx = int(cw) - 1; sy = int(y0); }
            else if (ch - y1 >= 2) { sx = int(x0); sy = int(ch) - 1; }
            if (sx >= 0) {
                words[size_t(sy) * cw + size_t(sx)] ^= 0x00FFFFFFu;
                CHECK(nfit::border_mismatches(want, words.data(), cw, &seen) >= 1,
                      "%s: border check misses a spoiled pixel at %d,%d", tag, sx, sy);
            } else {
                std::printf("  border check: every bar is one pixel thick here, so the check cannot see a bad pixel\n");
            }
            std::printf("  border check (neuron_fit_check's reading): %u px, %u break the edge fill\n", seen, bad);
        }
        // Map-back: against the blit model applied to the canvas the GPU made.
        const View cv{&canvas, cw, ch};
        Diff dm;
        compare_region(cv, out_px, k.w, want.picture_out(), want.resample(), !want.resample(), &dm);
        std::printf("  map-back: %zu values, max deviation %.2f, %u beyond tolerance\n", dm.n / 4, dm.max, dm.bad);
        CHECK(dm.bad == 0, "%s: map-back", tag);
        // Round trip against the game frame (information; a misplaced rectangle shows here).
        double sum = 0, mx = 0, mx_in = 0;
        for (uint32_t y = 0; y < k.h; ++y)
            for (uint32_t x = 0; x < k.w; ++x)
                for (int c = 0; c < 3; ++c) {
                    const size_t o = (size_t(y) * k.w + x) * 4 + size_t(c);
                    const double e = std::fabs(double(out_px[o]) - double(src_px[o]));
                    sum += e;
                    mx = std::max(mx, e);
                    if (x >= 2 && y >= 2 && x + 2 < k.w && y + 2 < k.h) mx_in = std::max(mx_in, e);
                }
        const double mean = sum / (3.0 * k.w * k.h);
        std::printf("  round trip vs game frame: mean %.3f, max %.0f, max 2 px inside the edge %.0f (levels)\n",
                    mean, mx, mx_in);
        if (!want.resample()) CHECK(out_px == src_px, "%s: 1:1 round trip not exact", tag);
        else CHECK(mean <= 1.0 && mx_in <= 8.0, "%s: round trip mean %.3f max inside %.0f", tag, mean, mx_in);
        const unsigned per_input_blits = (want.resample() ? 1u : 0u) + (want.bordered() ? 1u : 0u);
        const unsigned per_input_copies = 1u + (want.resample() ? 0u : 1u) + (k.route ? 1u : 0u);
        CHECK(in_blits == 2 * per_input_blits && in_copies == 2 * per_input_copies,
              "%s: input commands %u blits %u copies, want %u %u", tag, in_blits, in_copies, 2 * per_input_blits,
              2 * per_input_copies);
        CHECK(in_barriers == 2 * (k.route ? 4u : 2u) && out_barriers == (k.route ? 3u : 2u),
              "%s: barrier calls in %u out %u", tag, in_barriers, out_barriers);
        CHECK(out_blits == (want.resample() ? 1u : 0u) &&
              out_copies == (want.resample() ? 0u : 1u) + (k.route ? 1u : 0u),
              "%s: map-back commands %u blits %u copies", tag, out_blits, out_copies);
    }
    if (k.time) {
        const double in_ms = fit_query_ms(4 * 1), out_ms = fit_query_ms(4 * 1 + 2);
        std::printf("  host timestamps (ms): input %.3f, output %.3f\n", in_ms, out_ms);
        CHECK(in_ms >= 0.0 && out_ms >= 0.0, "%s: timestamps unavailable", tag);
        // Two rounds of the slots without a generation read that one output pair once.
        const uint32_t before = g_fit_t_out_n;
        for (uint32_t i = 0; i < 2 * kFlights; ++i) {
            input = begin();
            full_barrier(input);
            fge_neuron_frame(input, source.img, 1, nullptr, nullptr, 1, 10 + 2 * i);
            for (int k2 = 0; k2 < 3000 && !fge_neuron_queue_ready(0); ++k2) usleep(1000);
            cmd = begin();
            CHECK(fge_neuron_queue_out(cmd, &outputs[0].img, nullptr, 1, &real, &rw, &rh) == 0, "%s: broken pair %u", tag, i);
            submit_wait(cmd);
        }
        CHECK(g_fit_t_out_n == before + 1, "%s: one output pair counted %u times", tag, g_fit_t_out_n - before);
    }
    fge_neuron_stop();
    CHECK(!g_sess && closes == opens, "%s: session not closed", tag);
    drop_image(source);
    for (auto &o : outputs) drop_image(o);
}

static void check_parser() {
    FILE *f = fopen(JSR_CONF_PATH, "w");
    assert(f);
    fputs("fg=neuron\nneuron_fit=scale\nneuron_fit_canvas=1080\nneuron_fit_route=staged\nneuron_fit_time=1\n"
          "neuron_import=ahb\n", f);
    fclose(f);
    g_conf_last_poll_ns = 0;
    fge_neuron_poll_conf();
    CHECK(g_conf_fit == nfit::kScale && g_conf_fit_canvas == 1080 && g_conf_fit_route == 1 && g_conf_fit_time == 1,
          "parser: fit %d canvas %d route %d time %d", g_conf_fit.load(), g_conf_fit_canvas.load(),
          g_conf_fit_route.load(), g_conf_fit_time.load());
    CHECK(g_conf_import == neuron_ahb::kAhb, "parser: import %d", g_conf_import.load());
    f = fopen(JSR_CONF_PATH, "w");
    fputs("fg=neuron\nneuron_fit=bogus\nneuron_fit_canvas=540\nneuron_import=bogus\n", f);
    fclose(f);
    g_conf_last_poll_ns = 0;
    usleep(20000);
    fge_neuron_poll_conf();
    CHECK(g_conf_import == neuron_ahb::kAuto && g_conf_fit == nfit::kOff && g_conf_fit_canvas == 0 &&
          g_conf_fit_route == 1 && g_conf_fit_time == 0,
          "parser: unknown values must give the defaults");
    f = fopen(JSR_CONF_PATH, "w");
    assert(f);
    fputs("fg=neuron\nneuron_fit=auto\nneuron_fit_route=direct\nneuron_fit_check=1\n", f);
    fclose(f);
    g_conf_last_poll_ns = 0;
    fge_neuron_poll_conf();
    CHECK(g_conf_fit_route == 0 && g_conf_fit_check == 1, "explicit direct route with diagnostics");
    CHECK(wanted_session(1280, 720).fit_check == 0, "native session must ignore fit checks");
    CHECK(wanted_session(1280, 640).fit_check == 1, "non-native session must track checks");
    for (int n = 0; n <= 301; ++n)
        CHECK(fit_sample_due(n) == (n == 1 || n == 2 || n == 3 || n == 30 || n == 120 || n == 300),
              "unexpected sampling schedule at %d", n);
    unlink(JSR_CONF_PATH);
    g_conf_last_poll_ns = 0;
    fge_neuron_poll_conf();
    CHECK(g_conf_fit == nfit::kOff, "parser: missing file");
    std::printf("parser: neuron_fit, neuron_fit_canvas, neuron_fit_route, neuron_fit_time read and reset\n");
}

// Which import each kind of driver gets, through the backend's own device setup.
static void check_selection(VkInstance instance, VkPhysicalDevice pd, VkDevice device, VkQueue queue) {
    using neuron_ahb::Import;
    auto ready = [&](bool dmabuf, bool listed, bool enabled) {
        mock_ahb::dmabuf = dmabuf;
        mock_ahb::listed = listed;
        mock_ahb::enabled = enabled;
        logs.clear();
        fge_neuron_device_ready(mock_ahb::instance_proc, instance, pd, device, queue, 0);
        assert(g_ready);
    };
    auto pick = [](int choice) {
        g_conf_import = choice;
        return wanted_session(1280, 720).import;
    };
    const std::string reason_ahb = "available: native Android hardware buffers";
    for (bool dmabuf : {false, true})
        for (bool ahb : {false, true}) {
            ready(dmabuf, ahb, true);
            CHECK(!!fge_neuron_caps_ok() == (dmabuf || ahb), "selection %d %d", dmabuf, ahb);
            CHECK(pick(neuron_ahb::kAuto) == (dmabuf ? Import::dmabuf : ahb ? Import::ahb : Import::none), "auto");
            CHECK(pick(neuron_ahb::kDmabuf) == (dmabuf ? Import::dmabuf : Import::none), "dmabuf only");
            CHECK(pick(neuron_ahb::kAhb) == (ahb ? Import::ahb : Import::none), "ahb only");
            const std::string why = fge_neuron_caps_reason();
            CHECK(dmabuf ? why == "available" : ahb ? why == reason_ahb :
                  why == "DMA-BUF: driver lacks VK_KHR_external_memory_fd; Android hardware buffers: "
                         "driver lacks VK_ANDROID_external_memory_android_hardware_buffer", "reason: %s", why.c_str());
            // The override alone stops a session, before any worker is asked.
            g_conf_import = ahb ? neuron_ahb::kDmabuf : neuron_ahb::kAhb;
            if (dmabuf || !ahb) continue;
            assert(fge_neuron_start());
            logs.clear();
            for (int n = 0; n < 3; ++n) fge_neuron_prepare(1280, 720, rgba);
            CHECK(fge_neuron_session_state() == FGE_NEURON_UNAVAILABLE && !opens && logs.size() == 1 &&
                  logs[0].find("no plane import for neuron_import=dmabuf") != std::string::npos, "refused override");
            fge_neuron_stop();
        }
    ready(false, true, false);
    CHECK(!fge_neuron_caps_ok() && strstr(fge_neuron_caps_reason(),
          "host did not enable the Android hardware buffer extension"), "not enabled: %s", fge_neuron_caps_reason());
    g_conf_import = neuron_ahb::kAuto;
    mock_ahb::dmabuf = false;
    mock_ahb::listed = mock_ahb::enabled = true;
    std::printf("import selection: four kinds of driver, two overrides\n");
}

// A driver that keeps these images in any other form must end in pass-through, once.
static void check_storage() {
    for (auto kind : {mock_ahb::padded, mock_ahb::hidden}) {
        logs.clear();
        mock_ahb::storage = kind;
        g_last_try_ms = 0;
        g_conf_fit = nfit::kOff;
        const unsigned opens0 = opens;
        assert(fge_neuron_start());
        CHECK(!wait_ready(1280, 720) && !g_sess && opens == opens0 + 1 && opens == closes, "storage %d opened", kind);
        CHECK(saw_log("does not store Android planes as tight rows") && mock_ahb::mapped.empty(), "storage %d", kind);
        CHECK(!fge_neuron_caps_ok() && strstr(fge_neuron_caps_reason(), "tight rows"), "%s", fge_neuron_caps_reason());
        fge_neuron_stop();
        CHECK(!fge_neuron_start(), "a refused driver was offered again");
        g_ahb.refusal = nullptr;  // the next mock driver
        g_caps_ok = true;
    }
    mock_ahb::storage = mock_ahb::rows;
}

int main() {
    const bool validation = getenv("FIT_VALIDATION") && atoi(getenv("FIT_VALIDATION"));
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    const char *layer = "VK_LAYER_KHRONOS_validation";
    const char *ext = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkValidationFeatureEnableEXT enables[] = {VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT};
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    features.enabledValidationFeatureCount = 1;
    features.pEnabledValidationFeatures = enables;
    VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    mi.pfnUserCallback = on_message;
    if (validation) {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
        ci.enabledExtensionCount = 1;
        ci.ppEnabledExtensionNames = &ext;
        features.pNext = &mi;
        ci.pNext = &features;
    }
    VkInstance instance{};
    OK(vkCreateInstance(&ci, nullptr, &instance));
    VkDebugUtilsMessengerEXT messenger{};
    if (validation) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        assert(create);
        OK(create(instance, &mi, nullptr, &messenger));
    }
    uint32_t n = 1;
    VkPhysicalDevice pd{};
    vkEnumeratePhysicalDevices(instance, &n, &pd);
    assert(n == 1);
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(pd, &props);
    std::printf("device: %s, validation %s\n", props.deviceName, validation ? "on (with synchronization)" : "off");
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    float priority = 1.f;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pQueueCreateInfos = &qi;
    di.queueCreateInfoCount = 1;
    const char *host_pointer = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
    if (use_ahb()) {
        di.enabledExtensionCount = 1;
        di.ppEnabledExtensionNames = &host_pointer;
    }
    VkDevice device{};
    OK(vkCreateDevice(pd, &di, nullptr, &device));
    VkQueue queue{};
    vkGetDeviceQueue(device, 0, 0, &queue);
    mock_ahb::device = device;
    check_selection(instance, pd, device, queue);
    fge_neuron_device_ready(use_ahb() ? mock_ahb::instance_proc : vkGetInstanceProcAddr, instance, pd, device, queue, 0);
    install_emulation();
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    OK(vkCreateCommandPool(device, &pi, nullptr, &pool));

    check_parser();
    std::printf("setup validation messages (the backend's DRM-modifier probes on a device without that "
                "extension; before any case): %u\n", setup_messages);
    counting = true;
    const Case cases[] = {
        {1280, 720, nfit::kAuto, 0, 0, 0, true, "native 720 with the fit on: today's path"},
        {1920, 1080, nfit::kAuto, 0, 1, 0, true, "native 1080 with the fit on, staged route asked: today's path"},
        {1280, 640, nfit::kOff, 0, 0, 0, false, "fit off: today's pass-through"},
        {1280, 640, nfit::kAuto, 0, 1, 0, true, "staged before direct, padding"},
        {1280, 640, nfit::kAuto, 0, 0, 1, true, "auto -> pad on 720, direct, timed"},
        {640, 480, nfit::kAuto, 0, 0, 0, true, "auto -> scale x1.5 on 720, direct"},
        {640, 480, nfit::kAuto, 0, 1, 1, true, "auto -> scale x1.5 on 720, staged, timed"},
        {640, 480, nfit::kAuto, 0, 0, 0, true, "direct after staged, scaling"},
        {961, 541, nfit::kAuto, 0, 1, 0, true, "odd game size, staggered borders"},
        {720, 1280, nfit::kAuto, 0, 1, 0, true, "portrait scale down"},
        {1281, 721, nfit::kAuto, 0, 1, 0, true, "just beyond 720 canvas"},
        {320, 180, nfit::kAuto, 0, 1, 0, true, "4x scale at the upper bound"},
        {2400, 1080, nfit::kAuto, 0, 1, 0, true, "auto -> scale x0.8 on 1080, staged"},
        {1600, 900, nfit::kScale, 0, 0, 0, true, "scale x1.2 on 1080, no border, direct"},
        {962, 542, nfit::kPad, 0, 1, 0, true, "pad on 720 at odd offsets, staged"},
        {854, 480, nfit::kAuto, 0, 0, 0, true, "auto -> scale to 1280x719, one-row border"},
        {3840, 2160, nfit::kAuto, 0, 0, 0, true, "auto -> scale x0.5 on 1080"},
        {2400, 1080, nfit::kPad, 0, 0, 0, false, "pad refused: larger than 1920x1080"},
        {3000, 700, nfit::kAuto, 0, 0, 0, false, "refused: aspect beyond 4:1"},
    };
    // FIT_PART=0 or 1 runs every second case, so that two processes share the list.
    const int part = getenv("FIT_PART") ? atoi(getenv("FIT_PART")) : -1;
    assert(part >= -1 && part <= 1);
    size_t ran = 0;
    if (use_ahb() && part != 1) check_storage();
    for (size_t i = 0; i < std::size(cases); ++i)
        if (part < 0 || int(i % 2) == part) {
            run_case(cases[i]);
            ++ran;
        }

    // The direct route with a driver that lists no blit for linear planes: refused with a
    // reason, the session stays closed; the staged route still runs.
    g_fit_linear_features = g_ahb.features = 0;
    if (part != 0) {
        run_case({1280, 640, nfit::kPad, 0, 0, 0, false, "direct route, linear planes without BLIT_DST"});
        run_case({1280, 640, nfit::kPad, 0, 1, 0, true, "staged route, linear planes without BLIT_DST"});
        ran += 2;
    }
    counting = false;

    OK(vkDeviceWaitIdle(device));
    for (auto f : fences) vkDestroyFence(device, f, nullptr);
    vkDestroyCommandPool(device, pool, nullptr);
    fge_neuron_device_lost();
    vkDestroyDevice(device, nullptr);
    if (messenger) {
        auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        destroy(instance, messenger, nullptr);
    }
    vkDestroyInstance(instance, nullptr);
    std::printf("validation messages during the cases: %u\n", vk_messages.load());
    CHECK(!validation || vk_messages == 0, "validation messages during the cases");
    if (failures) {
        std::printf("FAILED: %d checks\n", failures);
        return 1;
    }
    std::printf("PASS fit stage on %s: %zu of %zu cases, validation=%s\n", props.deviceName, ran, std::size(cases) + 2,
                validation ? "True" : "False");
    return 0;
}
