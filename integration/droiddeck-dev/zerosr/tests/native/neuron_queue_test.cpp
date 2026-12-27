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
#define connect local_socket
#include "../../compositor/framegen_neuron.cpp"
#undef connect

#define OK(call) assert((call) == VK_SUCCESS)
#include "mock_plane.h"
struct zfn_session { AHardwareBuffer buffer; FILE *file; int pitch; };
static zfn_session session{};
static unsigned opens, closes, idles, resets, views;
static unsigned barriers, bank, counts[4];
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
    *out = &session;
    opens++;
    return ZFN_OK;
}
AHardwareBuffer *zfn_image(zfn_session *s, int32_t slot) {
    assert(s == &session && slot >= 0 && slot < ZFN_SLOTS);
    return &s->buffer;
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
    assert(buffer == &session.buffer);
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
    int fd = fileno(session.file);
    memcpy(CMSG_DATA(c), &fd, sizeof(fd));
    return sendmsg(sock, &msg, 0) == 1 ? 0 : -1;
}

static void install_emulation() {
    assert(g_ready && g_nvk.CmdPipelineBarrier);
    g_caps_ok = true;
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
        for (unsigned i = 0; i < ni; ++i) {
            local[i] = img[i];
            local[i].srcQueueFamilyIndex = local[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        }
        vkCmdPipelineBarrier(cmd, src, dst, flags, nm, mem, nb, buf, ni, local);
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
static VkImage outputs[ZFN_OUTPUTS];
static VkDeviceMemory memory[1 + ZFN_OUTPUTS];

static void create_targets() {
    auto cmd = begin();
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = rgba;
    ci.extent = {width, height, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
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
    vkCmdClearColorImage(input, source, VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    fge_neuron_configure(1 + planned(serial), 120);
    const unsigned before = barriers;
    assert(!fge_neuron_frame(input, source, planned(serial), nullptr, nullptr, ZFN_OUTPUTS, serial));
    counts[0] = barriers - before;
}

static void check_pixel(VkCommandBuffer cmd, VkImage img, unsigned tag) {
    VkBufferImageCopy copy{};
    copy.bufferOffset = 4 * expected.size();
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {int32_t(width - 1), int32_t(height - 1), 0};
    copy.imageExtent = {1, 1, 1};
    vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_GENERAL, readback, 1, &copy);
    expected.push_back(tag);
}

static void consume(unsigned serial, unsigned expected_count) {
    auto cmd = begin();
    VkImage real{};
    uint32_t w = 0, h = 0;
    const unsigned before = barriers;
    assert(fge_neuron_queue_out(cmd, outputs, nullptr, ZFN_OUTPUTS, &real, &w, &h) == expected_count);
    assert(real && w == width && h == height);
    check_pixel(cmd, real, serial);
    if (expected_count) {
        counts[expected_count] = barriers - before;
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
    assert(fge_neuron_start());
    delay_fence = true;
    assert(wait_open(width, height, rgba) && g_sess && opens == 1 && idles == 1);
    create_targets();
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
    assert(std::size(g_real) == kMaxPending);
    assert(generations == 30 && good_tickets == 32 && !bad_tickets);
    refuse_submit = true;
    enqueue(33);
    refuse_submit = false;
    enqueue(33);
    consume(33, 0);
    fge_neuron_queue_drop();
    assert(resets == 1 && !g_prev_valid);
    enqueue(34);
    consume(34, 0);

    // A policy change has no retry cooldown. A failure with the same
    // policy does, and the compositor must suppress the generated output.
    g_last_try_ms = now_ms();
    g_conf_pair.store(!g_conf_pair.load());
    assert(wait_open(width, height, rgba) && g_sess && opens == 2 && closes == 1);
    assert(g_last_spec.paired == g_conf_pair.load());
    assert(fge_neuron_can_pair() == g_conf_pair.load());
    enqueue(35);
    consume(35, 0);
    fail_tail = getenv("TEST_FAIL_TAIL") && atoi(getenv("TEST_FAIL_TAIL"));
    delay_fence = true;
    enqueue(36);
    consume(36, 0);
    assert(!delay_fence && bad_tickets == !fail_tail && g_session_faulted && generations == 30);
    assert(fge_neuron_session_state() == FGE_NEURON_UNAVAILABLE);
    g_last_try_ms = now_ms();
    assert(fge_neuron_prepare(width, height, rgba) && !g_sess && closes == 2);
    g_last_try_ms = 0;
    assert(wait_open(width, height, rgba) && g_sess && opens == 3);
    enqueue(37);
    consume(37, 0);
    fail_pair = true;
    enqueue(38);
    consume(38, 0);
    assert(g_session_faulted && generations == 31);
    fge_neuron_queue_drop();
    assert(!g_sess && closes == 3 && idles == 4);
    assert(views == closes * std::size(g_real));
}

int main() {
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
    VkDevice device{};
    OK(vkCreateDevice(pd, &di, nullptr, &device));
    VkQueue queue{};
    vkGetDeviceQueue(device, 0, 0, &queue);
    fge_neuron_device_ready(vkGetInstanceProcAddr, instance, pd, device, nullptr, 0);
    assert(!g_ready && !fge_neuron_start());
    fge_neuron_device_ready(vkGetInstanceProcAddr, instance, pd, device, queue, 0);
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
    bi.size = 512;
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
