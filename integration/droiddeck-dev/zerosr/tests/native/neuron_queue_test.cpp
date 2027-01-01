// Linux Vulkan integration test. Run with a software ICD such as lavapipe.
// This includes the production worker, FIFO, fence waits, transfers and teardown.
// Stub only DD's submission boundary, DMA-BUF import, foreign ownership and DSP.
#include <cassert>
#include <iterator>
#include <cstdio>
#include <fcntl.h>
#include <sys/socket.h>
#include <vector>
#include <atomic>
#include <unistd.h>
static std::atomic_bool block_open, blocked, hold_open, hold_close, closing, reject_open;
static std::atomic_int peer{-1};
static int local_socket(int fd, const sockaddr *, socklen_t) {
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair));
    assert(dup2(pair[0], fd) == fd);
    close(pair[0]);
    assert(peer.exchange(pair[1]) == -1);
    return 0;
}
#include <vulkan/vulkan.h>
#define VKP_NEURON_REAL_SLOTS 2
extern "C" int vkp_effects_real_prepare(uint32_t, VkImage, VkImage, VkDeviceMemory, uint32_t, uint32_t);
extern "C" void vkp_effects_real_commit(uint32_t, VkImage *, VkDeviceMemory *);
#define VKP_NEURON_BLIT 1
extern "C" int vkp_pass_neuron_blit(VkCommandBuffer, const VkImage *, const VkImage *, uint32_t, uint32_t, uint32_t);
static char test_conf[] = "/tmp/test-neuron-XXXXXX";
#define JSR_CONF_PATH test_conf
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
// The mock planes are memory files, which have no DMA-BUF cache calls.
static int local_ioctl(int, unsigned long request, const void *) {
    assert(request == DMA_BUF_IOCTL_SYNC);
    return 0;
}
#define connect local_socket
#define ioctl local_ioctl
#include "../../compositor/framegen_neuron.cpp"
#undef ioctl
#undef connect

#define OK(call) assert((call) == VK_SUCCESS)
#include "mock_plane.h"
#include "mock_ahb.h"
static bool use_ahb;  // TEST_AHB=1: the same run through the Android import
struct zfn_session { AHardwareBuffer buffer; FILE *file; int pitch; };
static zfn_session session{};
static unsigned opens, closes, idles, resets, views;
static unsigned barriers, bank, counts[4];
static unsigned input_copies, exchanges;
static bool refuse_submit, refuse_idle, unknown;
static std::atomic_bool delay_fence, fail_pair;
static std::atomic_uint good_tickets, bad_tickets, generations;
static VkCommandPool pool;
static VkCommandBuffer input;
static std::vector<VkFence> fences;
static uint64_t current;
static struct { VkFence prefix, full; } submitted[128];
static thread_local VkFence last_wait, expect_full;
static bool fail_tail;
static constexpr uint32_t width = 1280, height = 720;
static constexpr VkFormat rgba = VK_FORMAT_R8G8B8A8_UNORM;

extern "C" {
int zfn_open_cached(zfn_session **out, int fd, const zfn_options *opts, int cache) {
    assert(cache == (g_conf_pair.load() ? ZFN_CACHE_PAIR : ZFN_CACHE_DEFAULT));
    assert(!session.file && fd >= 0);
    if (block_open) {
        blocked = true;
        char byte;
        assert(recv(fd, &byte, 1, 0) == 0);  // Stop must interrupt this read.
        while (hold_open) usleep(100);
        close(fd);
        close(peer.exchange(-1));
        blocked = false;
        return ZFN_FAILED;
    }
    close(peer.exchange(-1));
    close(fd);
    if (reject_open) return ZFN_FAILED;
    session.file = tmpfile();
    session.pitch = opts->width * 4;
    const auto bytes = mock_plane_bytes(g_dev, opts->width, opts->height, VK_IMAGE_TILING_OPTIMAL);
    assert(session.file && !ftruncate(fileno(session.file), bytes));
    if (use_ahb) mock_ahb::open_planes(opts->width, opts->height);
    *out = &session;
    opens++;
    return ZFN_OK;
}
AHardwareBuffer *zfn_image(zfn_session *s, int32_t slot) {
    assert(s == &session && slot >= 0 && slot < ZFN_SLOTS);
    return use_ahb ? &mock_ahb::plane[slot] : &s->buffer;
}
int zfn_generate(zfn_session *s, const zfn_pair *p) {
    assert(!expect_full);
    assert(s == &session && p->a_id + 1 == p->b_id && p->a != p->b);
    assert(p->count && p->count <= ZFN_OUTPUTS);
    assert(p->output[0] == 3 || p->output[0] == 6);
    for (unsigned i = 0; i < p->count; ++i) {
        assert(p->output[i] == p->output[0] + int(i));
        assert(p->phase[i] == float(i + 1) / (p->count + 1));
    }
    generations++;
    return fail_pair.exchange(false) ? ZFN_FAILED : ZFN_OK;
}
void zfn_reset(zfn_session *s) { assert(s == &session); resets++; }
int zfn_close(zfn_session *s) {
    assert(s == &session && s->file);
    closing = true;
    while (hold_close) usleep(100);
    closing = false;
    fclose(s->file);
    s->file = nullptr;
    if (use_ahb) mock_ahb::close_planes();
    mock_ahb::forget();
    closes++;
    return ZFN_OK;
}
int vkp_completion_unknown() { return unknown; }
int vkp_framegen_wait_idle() {
    idles++;
    if (refuse_idle) unknown = true;
    return !unknown && vkDeviceWaitIdle(g_dev) == VK_SUCCESS;
}
int vkp_queue_supported() { return 1; }
int vkp_pass_can_queue() { return 1; }
void vkp_effects_forget_image(VkImage) { views++; }
void droiddeck_log(const char *, const char *, ...) {}
static std::atomic<unsigned> feedbacks;
int jsr_feedback_arm(VkCommandBuffer cmd) {
    assert(cmd && g_mult == 3);
    return 1;
}
void jsr_feedback_ready(uint64_t start, uint64_t ready) {
    assert(start && ready >= start);
    ++feedbacks;
}
uint64_t jsr_pair_claim(VkCommandBuffer cmd, uint64_t *display) {
    assert(cmd == input);
    *display = current;
    return current;
}
void jsr_before_generation(uint64_t) {}
void jsr_pair_complete(uint64_t ticket, int success, uint64_t period) {
    assert(ticket && ticket < std::size(submitted) && period && !expect_full);
    auto [prefix, full] = submitted[ticket];
    assert(last_wait == (prefix ? prefix : full));
    if (prefix) expect_full = full;
    (success ? good_tickets : bad_tickets)++;
}
}

int AHardwareBuffer_sendHandleToUnixSocket(AHardwareBuffer *buffer, int sock) {
    assert(use_ahb ? buffer->fd >= 0 : buffer == &session.buffer);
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
    int fd = use_ahb ? buffer->fd : fileno(session.file);
    memcpy(CMSG_DATA(c), &fd, sizeof(fd));
    return sendmsg(sock, &msg, 0) == 1 ? 0 : -1;
}

static void install_emulation() {
    assert(g_ready && g_nvk.CmdPipelineBarrier);
    if (use_ahb) assert(g_caps_ok && !g_dmabuf_ok && g_ahb.ok());
    else g_caps_ok = g_dmabuf_ok = true;
    g_nvk.CreateImage = [](VkDevice dev, const VkImageCreateInfo *ci,
                           const VkAllocationCallbacks *a, VkImage *img) {
        auto local = *ci;
        local.pNext = nullptr;
        local.tiling = VK_IMAGE_TILING_OPTIMAL;
        return vkCreateImage(dev, &local, a, img);
    };
    g_nvk.GetMemoryFdPropertiesKHR = [](VkDevice, VkExternalMemoryHandleTypeFlagBits, int fd,
                                       VkMemoryFdPropertiesKHR *props) {
        assert(fcntl(fd, F_GETFD) == FD_CLOEXEC);
        props->memoryTypeBits = UINT32_MAX;
        return VK_SUCCESS;
    };
    g_nvk.AllocateMemory = [](VkDevice dev, const VkMemoryAllocateInfo *ai,
                              const VkAllocationCallbacks *a, VkDeviceMemory *mem) {
        auto local = *ai;
        local.pNext = nullptr;
        const auto rc = vkAllocateMemory(dev, &local, a, mem);
        if (ai->pNext && rc == VK_SUCCESS) close(static_cast<const VkImportMemoryFdInfoKHR *>(ai->pNext)->fd);
        return rc;
    };
    g_nvk.GetImageSubresourceLayout = [](VkDevice, VkImage, const VkImageSubresource *, VkSubresourceLayout *layout) {
        *layout = {};
        layout->rowPitch = session.pitch;
    };
    g_nvk.CmdPipelineBarrier = [](VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                                 VkDependencyFlags flags, uint32_t nm, const VkMemoryBarrier *mem,
                                 uint32_t nb, const VkBufferMemoryBarrier *buf,
                                 uint32_t ni, const VkImageMemoryBarrier *img) {
        VkImageMemoryBarrier local[ZFN_SLOTS]{};
        barriers++;
        assert(ni <= ZFN_SLOTS);
        mock_ahb::track(ni, img);
        for (unsigned i = 0; i < ni; ++i) {
            local[i] = img[i];
            local[i].srcQueueFamilyIndex = local[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        }
        vkCmdPipelineBarrier(cmd, src, dst, flags, nm, mem, nb, buf, ni, local);
    };
    g_nvk.CmdCopyImage = [](VkCommandBuffer cmd, VkImage src, VkImageLayout src_layout,
                            VkImage dst, VkImageLayout dst_layout, uint32_t n, const VkImageCopy *regions) {
        if (cmd == input) ++input_copies;
        mock_ahb::used(src);
        mock_ahb::used(dst);
        vkCmdCopyImage(cmd, src, src_layout, dst, dst_layout, n, regions);
    };
    g_nvk.WaitForFences = [](VkDevice dev, uint32_t count, const VkFence *f, VkBool32 all, uint64_t ns) {
        assert(count == 1);
        const bool tail = !!expect_full;
        if (tail) {
            assert(*f == expect_full && *f != last_wait);
            expect_full = VK_NULL_HANDLE;
        }
        last_wait = *f;
        OK(vkWaitForFences(dev, count, f, all, ns));
        return tail == fail_tail && delay_fence.exchange(false) ? VK_TIMEOUT : VK_SUCCESS;
    };
    if (use_ahb) {
        g_nvk.CreateImage = mock_ahb::create_image;
        g_nvk.AllocateMemory = mock_ahb::allocate;
        g_nvk.FreeMemory = mock_ahb::free_memory;
    }
}

// What blits may do with the planes of the import in use.
static void set_features(bool known, VkFormatFeatureFlags f) {
    g_fit_features_known = known;
    g_fit_linear_features = f;
    g_ahb.features = known ? f : 0;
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

static void submit(VkCommandBuffer cmd, VkFence fence = VK_NULL_HANDLE) {
    OK(vkEndCommandBuffer(cmd));
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &cmd;
    OK(vkQueueSubmit(g_queue, 1, &s, fence));
}

extern "C" VkFence vkp_pass_queue_neuron(VkFence *fold) {
    *fold = VK_NULL_HANDLE;
    if (refuse_submit) {
        OK(vkEndCommandBuffer(input));
        return VK_NULL_HANDLE;
    }
    VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence{};
    OK(vkCreateFence(g_dev, &info, nullptr, &fence));
    fences.push_back(fence);
    // Switch policy on successive inputs with two jobs outstanding. The
    // worker must consume each job's fences independent of newer options.
    if (current & 1) {
        OK(vkCreateFence(g_dev, &info, nullptr, fold));
        fences.push_back(*fold);
        OK(vkQueueSubmit(g_queue, 0, nullptr, *fold));
    }
    assert(current < std::size(submitted) && !submitted[current].full);
    submitted[current] = {*fold, fence};
    submit(input, fence);
    return fence;
}

static VkBuffer readback;
static std::vector<unsigned char> expected;
static VkImage source;
static TiledSlot scaled[2]{};
static VkImage outputs[ZFN_OUTPUTS];
static VkDeviceMemory memory[1 + ZFN_OUTPUTS];

// Stand in only for the effects chain's ownership decisions. Keep two
// inputs outstanding and verify both the real and DSP input tags below.
static bool reject_target;
static int linear_slot[128];
extern "C" int vkp_effects_real_prepare(uint32_t slot, VkImage scene, VkImage spare, VkDeviceMemory mem,
                                       uint32_t w, uint32_t h) {
    assert(slot == g_tail % kMaxPending && source == scene && spare != scene && memory[0] != mem);
    assert(spare == g_real[slot].img && mem == g_real[slot].mem && w == width && h == height);
    return !reject_target;
}
extern "C" void vkp_effects_real_commit(uint32_t slot, VkImage *img, VkDeviceMemory *mem) {
    assert(!refuse_submit && slot == g_tail % kMaxPending && !reject_target);
    std::swap(source, *img);
    std::swap(memory[0], *mem);
    ++exchanges;
}

// The real queued presenter is tested separately. Emulate only its offer
// and blit here, so all of the output buffers still reach pixel readback.
static VkImage offered[ZFN_OUTPUTS];
static unsigned n_offer, seen[ZFN_OUTPUTS + 1];
static bool decline;
extern "C" int vkp_pass_neuron_blit(VkCommandBuffer cmd, const VkImage *ring, const VkImage *planes,
                                     uint32_t count, uint32_t w, uint32_t h) {
    assert(cmd && ring == outputs && planes && w == width && h == height);
    assert(count && count <= ZFN_OUTPUTS && !n_offer);
    if (decline) return 0;
    for (unsigned i = 0; i < count; ++i) offered[i] = planes[i];
    n_offer = count;
    return 1;
}

static void test_display_blit(VkCommandBuffer cmd) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    auto sync = [&]() {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 1, &b, 0, nullptr, 0, nullptr);
    };
    sync();
    VkImageBlit r{};
    r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    r.srcOffsets[1] = r.dstOffsets[1] = {int32_t(width), int32_t(height), 1};
    for (unsigned i = 0; i < n_offer; i++) {
        assert(offered[i] == g_linear[ZFN_INPUTS + (bank % 2) * ZFN_OUTPUTS + i].img);
        vkCmdBlitImage(cmd, offered[i], VK_IMAGE_LAYOUT_GENERAL, outputs[i], VK_IMAGE_LAYOUT_GENERAL,
                       1, &r, VK_FILTER_NEAREST);
    }
    sync();
    seen[n_offer]++;
    n_offer = 0;
}

static void create_targets() {
    auto cmd = begin();
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = rgba;
    ci.extent = {width, height, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ci.usage |= VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (int i = 0; i <= ZFN_OUTPUTS; ++i) {
        VkImage *img = i ? &outputs[i - 1] : &source;
        OK(vkCreateImage(g_dev, &ci, nullptr, img));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(g_dev, *img, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = find_mem_type(req.memoryTypeBits, 0);
        OK(vkAllocateMemory(g_dev, &ai, nullptr, &memory[i]));
        OK(vkBindImageMemory(g_dev, *img, memory[i], 0));
        b.image = *img;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &b);
    }
    // Give each emulated DSP output a unique tag. The slot order and every
    // transfer to a DD destination can now be checked by readback.
    for (int i = ZFN_INPUTS; i < ZFN_SLOTS; i++) {
        VkClearColorValue color{};
        color.float32[0] = (90 + i) / 255.f;
        vkCmdClearColorImage(cmd, g_linear[i].img, VK_IMAGE_LAYOUT_GENERAL, &color, 1, &b.subresourceRange);
    }
    submit(cmd);
}

static unsigned planned(unsigned serial) { return 1 + (serial % ZFN_OUTPUTS); }

static void enqueue(unsigned serial) {
    current = serial + (serial > 16); // Skip one SR source while serials continue.
    input = begin();
    VkMemoryBarrier order{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    order.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    order.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(input, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 1, &order, 0, nullptr, 0, nullptr);
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkClearColorValue color{};
    color.float32[0] = serial / 255.f;
    // The spare may be a fresh, never-written target. Discard as on a
    // real colour attachment before placing this serial's Vulkan tag.
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = source;
    b.subresourceRange = range;
    vkCmdPipelineBarrier(input, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    vkCmdClearColorImage(input, source, VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    g_conf_exchange = serial == 5 ? 2 : serial == 6 ? 0 : 1;
    reject_target = serial == 7;
    const bool direct = g_real_renderable && g_conf_exchange == 1 && !reject_target;
    const VkImage original = source;
    const unsigned commits = exchanges;
    linear_slot[serial] = g_in_seq;
    input_copies = 0;
    fge_neuron_configure(1 + planned(serial), 120);
    const unsigned before = barriers;
    assert(!fge_neuron_frame(input, source, planned(serial), nullptr, nullptr, ZFN_OUTPUTS, serial));
    counts[0] = barriers - before;
    assert(input_copies == (direct ? 1u : 2u));
    assert(exchanges == commits + (direct && !refuse_submit));
    assert((original != source) == (direct && !refuse_submit));
}

static void check_pixel(VkCommandBuffer cmd, VkImage img, unsigned tag,
                        int x = int(width - 1), int y = int(height - 1)) {
    VkBufferImageCopy copy{};
    copy.bufferOffset = 4 * expected.size();
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {x, y, 0};
    copy.imageExtent = {1, 1, 1};
    vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_GENERAL, readback, 1, &copy);
    expected.push_back(tag);
}

// Read the visible endpoint at two sizes while its colour target can
// still be in use by the GPU. Even a failed worker must keep the real
// frame for the ordinary full-size blit and both scaled consumers.
static void check_scaled(VkCommandBuffer cmd, VkImage real, unsigned serial) {
    for (unsigned i = 0; i < 2; ++i) {
        const int w = i ? 160 : 640, h = i ? 90 : 360;
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image = scaled[i].img;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        auto sync = [&] {
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &b);
        };
        sync();
        VkImageBlit rect{};
        rect.srcSubresource = rect.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        rect.srcOffsets[1] = {int(width), int(height), 1};
        rect.dstOffsets[1] = {w, h, 1};
        vkCmdBlitImage(cmd, real, VK_IMAGE_LAYOUT_GENERAL, b.image, VK_IMAGE_LAYOUT_GENERAL,
                       1, &rect, VK_FILTER_LINEAR);
        b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        std::swap(b.srcAccessMask, b.dstAccessMask);
        sync();
        check_pixel(cmd, b.image, serial, w - 1, h - 1);
        check_pixel(cmd, b.image, serial, 0, 0);
    }
}

static void consume(unsigned serial, unsigned expected_count) {
    auto cmd = begin();
    VkImage real{};
    uint32_t w = 0, h = 0;
    // Alternate eligible, refused and ordinary copies with a full FIFO.
    // Declining a loan must still produce every pixel through the old path.
    const bool enable = serial >= 5 && serial <= 24;
    g_conf_blit = enable;
    set_features(serial != 6, (serial == 7 ? 0 : VK_FORMAT_FEATURE_BLIT_SRC_BIT) |
                              (serial == 8 ? 0 : VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT));
    decline = serial == 9 || serial == 10;
    const auto saved = g_nvk.CmdBlitImage;
    if (serial == 11) g_nvk.CmdBlitImage = nullptr;
    const unsigned before = barriers;
    assert(fge_neuron_queue_out(cmd, outputs, nullptr, ZFN_OUTPUTS, &real, &w, &h) == expected_count);
    g_nvk.CmdBlitImage = saved;
    const bool eligible = enable && (serial < 6 || serial > 11);
    assert(n_offer == (eligible ? expected_count : 0));
    if (n_offer) {
        assert(barriers == before);
        test_display_blit(cmd);
    } else if (expected_count) {
        counts[expected_count] = barriers - before;
        assert(counts[expected_count] == 2);
    }
    assert(real && w == width && h == height);
    check_pixel(cmd, real, serial);
    check_pixel(cmd, g_linear[linear_slot[serial]].img, serial);
    check_pixel(cmd, real, serial, 0, 0);
    check_pixel(cmd, g_linear[linear_slot[serial]].img, serial, 0, 0);
    check_scaled(cmd, real, serial);
    if (expected_count) {
        const unsigned first = 90 + ZFN_INPUTS + (bank++ % 2) * ZFN_OUTPUTS;
        for (unsigned i = 0; i < expected_count; i++) check_pixel(cmd, outputs[i], first + i);
    }
    submit(cmd);
}

static bool wait_open(uint32_t w, uint32_t h, VkFormat fmt) {
    const double limit = now_ms() + 1500;
    do {
        if (!fge_neuron_prepare(w, h, fmt)) return false;
        if (fge_neuron_session_state() == FGE_NEURON_READY) return true;
        usleep(500);
    } while (now_ms() < limit);
    return false;
}

static void wait_phase(OpenStep phase) {
    const double limit = now_ms() + 4500;
    do {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (g_open.step == phase) return;
        }
        usleep(500);
    } while (now_ms() < limit);
    assert(false);
}

static void exercise_startup() {
    assert(fge_neuron_session_state() == FGE_NEURON_STOPPED);
    for (int paired = 0; paired < 2; ++paired) {
        g_conf_pair = paired;
        assert(fge_neuron_start());
        block_open = true;
        hold_open = true;
        assert(fge_neuron_prepare(width, height, rgba));
        for (int k = 0; k < 1000 && !blocked; ++k) usleep(1000);
        assert(blocked && !fge_neuron_can_pair() && !g_sess);
        assert(fge_dsp_begin() == paired);
        if (paired) fge_dsp_end();
        for (int k = 0; k < 200; ++k) {
            assert(fge_neuron_prepare(width, height, rgba));
            assert(fge_neuron_session_state() == FGE_NEURON_OPENING);
            assert(!fge_neuron_frame({}, {}, 1, nullptr, nullptr, 1, k));
        }
        // Nothing was queued. An empty output read and queue drop cannot
        // wait for the connection or report a failed generation attempt.
        uint32_t w = 1, h = 1;
        VkImage real{};
        assert(!fge_neuron_queue_ready(1));
        assert(!fge_neuron_queue_out({}, nullptr, nullptr, 0, &real, &w, &h));
        assert(!real && !w && !h && !generations && !idles);
        fge_neuron_queue_drop();
        if (paired) {
            assert(fge_neuron_prepare(400, 400, rgba));
            assert(fge_neuron_session_state() == FGE_NEURON_UNSUPPORTED);
        }
        fge_neuron_stop();
        assert(fge_neuron_session_state() == FGE_NEURON_STOPPED && blocked);
        hold_open = false;
        wait_phase(OpenStep::idle);
        assert(!blocked && !g_sess && !g_hvx_exclusive && peer < 0);
        assert(fge_dsp_begin());
        fge_dsp_end();
        block_open = false;
    }

    // A failed open releases the lease before the next poll. Retrying
    // that policy respects the cooldown. A new policy can open at once.
    g_conf_pair = 0;
    assert(fge_neuron_start());
    reject_open = true;
    assert(fge_neuron_prepare(width, height, rgba));
    wait_phase(OpenStep::done);
    assert(fge_neuron_session_state() == FGE_NEURON_UNAVAILABLE && fge_dsp_begin());
    fge_dsp_end();
    assert(fge_neuron_prepare(width, height, rgba));
    reject_open = false;
    assert(fge_neuron_prepare(width, height, rgba));
    wait_phase(OpenStep::idle);
    assert(fge_neuron_session_state() == FGE_NEURON_UNAVAILABLE && !opens);
    g_conf_pair = 1;
    assert(fge_neuron_prepare(width, height, rgba));
    wait_phase(OpenStep::done);
    assert(fge_neuron_can_pair() && !g_sess && opens == 1);
    assert(fge_neuron_prepare(width, height, VK_FORMAT_UNDEFINED));
    assert(fge_neuron_session_state() == FGE_NEURON_UNSUPPORTED && !fge_neuron_can_pair());
    wait_phase(OpenStep::idle);
    assert(opens == closes);

    // A completed offer for stale settings may require a slow close.
    // Stopping and changing policy must return before that close ends.
    g_conf_pair = 0;
    hold_close = true;
    assert(fge_neuron_prepare(width, height, rgba));
    wait_phase(OpenStep::done);
    assert(!g_sess && opens == 2);
    g_conf_pair = 1;
    assert(fge_neuron_prepare(width, height, rgba));
    for (int k = 0; k < 1000 && !closing; ++k) usleep(1000);
    assert(closing && !g_sess && !fge_neuron_can_pair());
    assert(fge_neuron_prepare(width, height, rgba));
    assert(!fge_dsp_begin());
    fge_neuron_stop();
    assert(closing);
    hold_close = false;
    wait_phase(OpenStep::idle);
    assert(!closing && opens == closes && !g_hvx_exclusive);

    // The game never supplies a frame after the first prepare, and does
    // not call stop. An unclaimed offer must expire on the worker alone.
    g_conf_pair = 0;
    assert(fge_neuron_start() && fge_neuron_prepare(width, height, rgba));
    wait_phase(OpenStep::done);
    assert(!fge_dsp_begin() && !g_sess && !idles && !views);
    wait_phase(OpenStep::idle);
    assert(opens == 3 && opens == closes && !g_hvx_exclusive);
    assert(peer < 0 && !resets && !generations && !g_tail && !g_worker_busy);
    assert(fge_dsp_begin());
    fge_dsp_end();
    fge_neuron_stop();
    opens = closes = 0;
    printf("nonblocking startup, stop, stale options, retry and abandoned offer passed\n");
}

static void exercise_queue() {
    g_conf_exchange = 2;  // Compatible allocation, ordinary copy until requested.
    assert(fge_neuron_start());
    delay_fence = true;
    assert(wait_open(width, height, rgba) && g_sess && opens == 1 && idles == 1);
    create_targets();
    assert(create_canvases(scaled, 1, 640, 360, 0));
    assert(create_canvases(scaled + 1, 1, 160, 90, 0));
    assert(!g_conf_blit && !g_fit.fitted);
    assert(g_real_renderable);
    g_conf_blit = 1;
    set_features(true, VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
    g_fit.fitted = true;
    assert(!offer_linear_blits({}, outputs, Job{}, 1));
    g_fit.fitted = false;
    g_conf_blit = 0;
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(g_dev, g_real[0].img, &req);
    printf("real_bytes_720p=%llu\n", (unsigned long long)req.size * std::size(g_real));
    refuse_submit = true;
    enqueue(1);
    assert(!g_real[0].defined && !g_in_seq && !g_id_seq && !g_tail);
    refuse_submit = false;
    enqueue(1);
    for (unsigned i = 2; i <= 32; ++i) {
        enqueue(i);
        assert(fge_neuron_queue_ready(1));
        consume(i - 1, i == 2 || i == 18 ? 0 : planned(i - 1));
    }
    consume(32, planned(32));
    unsigned expected_feedbacks = 0;
    for (unsigned i = 2; i <= 32; ++i)
        if (i != 17 && planned(i) == 2) ++expected_feedbacks;
    assert(feedbacks == expected_feedbacks);
    printf("barrier_calls_input=%u output_x2=%u output_x3=%u output_x4=%u\n",
           counts[0], counts[1], counts[2], counts[3]);
    for (const auto count : counts) assert(count == 2);
    assert(seen[1] && seen[2] && seen[3]);
    printf("native display loan readbacks x2=%u x3=%u x4=%u\n", seen[1], seen[2], seen[3]);
    assert(std::size(g_real) == kMaxPending);
    assert(generations == 30 && good_tickets == 32 && !bad_tickets);
    refuse_submit = true;
    enqueue(33);
    refuse_submit = false;
    enqueue(33);
    consume(33, 0);
    fge_neuron_queue_drop();
    assert(resets == 1 && !g_prev_valid);
    // Simulate a display abort with an accepted input and no output.
    // The next real target must survive repeated slot-zero reuse.
    for (unsigned serial : {34u, 35u}) {
        enqueue(serial);
        assert(g_tail == 1 && !g_head);
        fge_neuron_queue_drop();
        assert(!g_head && !g_tail && !g_prev_valid);
    }
    assert(resets == 3);
    enqueue(36);
    consume(36, 0);
    assert(exchanges == 33);
    printf("first session native SR exchanges=%u\n", exchanges);
    g_conf_exchange = 0;

    // A policy change has no retry cooldown. A failure with the same
    // policy does, and the compositor must suppress the generated output.
    g_last_try_ms = now_ms();
    g_conf_pair.store(!g_conf_pair.load());
    assert(wait_open(width, height, rgba) && g_sess && opens == 2 && closes == 1);
    assert(g_last_spec.paired == g_conf_pair.load());
    assert(fge_neuron_can_pair() == g_conf_pair.load());
    assert(!g_real_renderable);
    enqueue(37);
    consume(37, 0);
    fail_tail = getenv("TEST_FAIL_TAIL") && atoi(getenv("TEST_FAIL_TAIL"));
    delay_fence = true;
    enqueue(38);
    consume(38, 0);
    assert(!delay_fence && bad_tickets == !fail_tail && g_session_faulted && generations == 30);
    assert(fge_neuron_session_state() == FGE_NEURON_UNAVAILABLE);
    g_last_try_ms = now_ms();
    assert(fge_neuron_prepare(width, height, rgba) && !g_sess && closes == 2);
    g_last_try_ms = 0;
    assert(wait_open(width, height, rgba) && g_sess && opens == 3);
    enqueue(39);
    consume(39, 0);
    fail_pair = true;
    enqueue(40);
    consume(40, 0);
    assert(g_real_renderable && exchanges == 35);
    assert(g_session_faulted && generations == 31);
    fge_neuron_queue_drop();
    assert(!g_sess && closes == 3 && idles == 4);
    assert(views == closes * std::size(g_real));
}

int main() {
    assert(!g_conf_blit && !g_conf_exchange);
    const int fd = mkstemp(test_conf);
    static const char request[] = "fg=neuron\nneuron_blit=1\nneuron_exchange=ready\n";
    assert(fd >= 0 && write(fd, request, sizeof(request)-1) == sizeof(request)-1);
    assert(!close(fd));
    fge_neuron_poll_conf();
    assert(g_conf_blit && g_conf_exchange == 2);
    assert(!unlink(test_conf));
    g_conf_last_poll_ns = 0;
    fge_neuron_poll_conf();
    assert(!g_conf_blit && !g_conf_exchange);
    for (const char *value : {"0", "1", "01", "on", "ready"}) {
        const auto config = std::string("fg=neuron\nneuron_exchange=") + value + "\n";
        const int file = open(test_conf, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        assert(file >= 0 && write(file, config.data(), config.size()) == ssize_t(config.size()));
        assert(!close(file));
        g_conf_last_poll_ns = 0;
        fge_neuron_poll_conf();
        assert(g_conf_exchange == (!strcmp(value, "1") ? 1 : !strcmp(value, "ready") ? 2 : 0));
        assert(!unlink(test_conf));
        g_conf_last_poll_ns = 0;
        fge_neuron_poll_conf();
        assert(!g_conf_exchange);
    }
    VkInstance instance{};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    OK(vkCreateInstance(&ci, nullptr, &instance));
    uint32_t n = 1;
    VkPhysicalDevice pd{};
    OK(vkEnumeratePhysicalDevices(instance, &n, &pd));
    assert(n == 1);
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    float priority = 1.f;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pQueueCreateInfos = &qi;
    di.queueCreateInfoCount = 1;
    use_ahb = getenv("TEST_AHB") && atoi(getenv("TEST_AHB"));
    const char *host_pointer = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
    if (use_ahb) {
        di.enabledExtensionCount = 1;
        di.ppEnabledExtensionNames = &host_pointer;
    }
    const auto loader = use_ahb ? mock_ahb::instance_proc : vkGetInstanceProcAddr;
    VkDevice device{};
    OK(vkCreateDevice(pd, &di, nullptr, &device));
    VkQueue queue{};
    vkGetDeviceQueue(device, 0, 0, &queue);
    mock_ahb::device = device;
    fge_neuron_device_ready(loader, instance, pd, device, nullptr, 0);
    assert(!g_ready && !fge_neuron_start());
    fge_neuron_device_ready(loader, instance, pd, device, queue, 0);
    install_emulation();
    assert(fge_neuron_accepts_size(1280,720) && fge_neuron_accepts_size(1920,1080));
    assert(!fge_neuron_accepts_size(2048,1152));
    g_conf_fit = nfit::kAuto;
    assert(fge_neuron_accepts_size(2048,1152));
    const auto blit = g_nvk.CmdBlitImage;
    g_nvk.CmdBlitImage = nullptr;
    assert(!fge_neuron_accepts_size(2048,1152) && fge_neuron_accepts_size(1920,1080));
    g_nvk.CmdBlitImage = blit;
    g_conf_fit = nfit::kOff;
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    OK(vkCreateCommandPool(device, &pi, nullptr, &pool));

    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.size = 2048;
    OK(vkCreateBuffer(device, &bi, nullptr, &readback));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device, readback, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory readmem{};
    OK(vkAllocateMemory(device, &ai, nullptr, &readmem));
    OK(vkBindBufferMemory(device, readback, readmem, 0));

    // A timeout after RUN transfers ownership. Neither local shutdown
    // nor a delayed packet proves the remote worker has freed the graph.
    for (int n = 0; n < 32; ++n) {
        int sockets[2];
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets));
        assert(fge_dsp_begin());
        fge_dsp_retire(sockets[0]);
        fge_dsp_end();
        char byte;
        assert(!read(sockets[1], &byte, 1));
        assert(!fge_dsp_begin());
        if (n % 2) {
            assert(write(sockets[1], "!", 1) == 1);
            assert(!fge_dsp_begin());
        }
        assert(!close(sockets[1]));
        assert(fge_dsp_begin());
        assert(g_retiring_htp == -1 && fcntl(sockets[0], F_GETFD) < 0 && errno == EBADF);
        fge_dsp_end();
    }
    exercise_startup();
    exercise_queue();
    OK(vkDeviceWaitIdle(device));
    void *mapped = nullptr;
    OK(vkMapMemory(device, readmem, 0, VK_WHOLE_SIZE, 0, &mapped));
    for (size_t i = 0; i < expected.size(); ++i)
        assert(static_cast<unsigned char *>(mapped)[4 * i] == expected[i]);
    vkUnmapMemory(device, readmem);
    vkDestroyBuffer(device, readback, nullptr);
    vkFreeMemory(device, readmem, nullptr);
    for (auto &slot : scaled) {
        vkDestroyImage(device, slot.img, nullptr);
        vkFreeMemory(device, slot.mem, nullptr);
    }
    vkDestroyImage(device, source, nullptr);
    for (auto img : outputs) vkDestroyImage(device, img, nullptr);
    for (auto mem : memory) vkFreeMemory(device, mem, nullptr);
    for (auto fence : fences) vkDestroyFence(device, fence, nullptr);
    vkDestroyCommandPool(device, pool, nullptr);

    g_last_try_ms = 0;
    assert(wait_open(1920, 1080, rgba) && g_sess && opens == 4);
    vkGetImageMemoryRequirements(device, g_real[0].img, &req);
    printf("verified=%zu slots=%zu real_bytes_1080p=%llu\n", expected.size(), std::size(g_real),
           (unsigned long long)req.size * std::size(g_real));
    refuse_idle = true;
    fge_neuron_stop();
    assert(unknown && g_wait_failed && g_sess && closes == 3 && g_real[0].img);
    assert(!fge_neuron_start() && !fge_neuron_prepare(width, height, rgba));
    // The test still owns a healthy Vulkan device. Drain it explicitly
    // before simulating DD's confirmed device-loss callback.
    unknown = false;
    OK(vkDeviceWaitIdle(device));
    destroy_vulkan_resources(true);
    fge_neuron_device_lost();
    assert(!g_wait_failed && !g_sess && closes == opens);
    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(instance, nullptr);
}
