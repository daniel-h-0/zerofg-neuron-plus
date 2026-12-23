#include "zero_child.h"
/*
 * framegen_neuron.cpp — Async queued ZeroFG Neuron+ (Hexagon v73 HVX) frame-generation
 * backend for DroidDeck (commit c83d4bc).
 */
#include "framegen_neuron.h"

#include <android/hardware_buffer.h>
#include <android/log.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "inline.h"

extern "C" {
#include "framegen_bridge.h"
void droiddeck_log(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void vkp_queue_settle(void);
int  vkp_completion_unknown(void);
void vkp_effects_forget_image(VkImage img);

/* DroidDeck builds against android-26 sysroot; resolve API-31 AHardwareBuffer_getId at runtime for libzfn.a. */
__attribute__((visibility("hidden")))
int AHardwareBuffer_getId(const AHardwareBuffer *buffer, uint64_t *outId) {
    using Fn = int (*)(const AHardwareBuffer *, uint64_t *);
    static Fn fn = []() -> Fn {
        void *sym = dlsym(RTLD_NEXT, "AHardwareBuffer_getId");
        if (!sym) {
            void *h = dlopen("libnativewindow.so", RTLD_NOW | RTLD_NOLOAD);
            if (!h) h = dlopen("libnativewindow.so", RTLD_NOW);
            if (h) sym = dlsym(h, "AHardwareBuffer_getId");
        }
        return reinterpret_cast<Fn>(sym);
    }();
    return fn ? fn(buffer, outId) : -ENOSYS;
}
}

#define NLOG(...) droiddeck_log("framegen", "ZeroFG Neuron+: " __VA_ARGS__)

namespace {

constexpr const char *kConfPath = "/data/user/0/com.droiddeck.launcher.zero/files/jitter-trial/compositor.conf";
constexpr const char *kSock720  = "thor_neuron_fg_720";
constexpr const char *kSock1080 = "thor_neuron_fg_1080";

constexpr int    kFlights        = VKP_QUEUE_FRAMES; /* 6 */
constexpr int    kMaxPending     = 2;  /* Fits 3 input slots + 2 output banks with zero aliasing */
constexpr double kRetryMs        = 2000.0;
constexpr double kStaleMs        = 250.0;
constexpr uint64_t kFenceWaitNs  = 500000000ULL; /* 500 ms */

double now_ms() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

uint64_t now_ns() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

/* ── Hot-polled compositor.conf settings ─────────────────────────────────────── */

std::atomic<int> g_conf_mode{FGE_FG_UI};
std::atomic<int> g_conf_force_mult{0};
std::atomic<int> g_conf_neuron_mode{70};
std::atomic<int> g_conf_neuron_corner{1};
std::atomic<int> g_conf_neuron_workers{4};
std::atomic<int> g_conf_pair{0};
std::mutex g_dsp;

uint64_t g_conf_last_poll_ns = 0;
time_t   g_conf_mtime = 0;
long     g_conf_nsec = 0;
off_t    g_conf_size  = -1;
int      g_conf_present = 0;

void trim_line(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

/* ── Vulkan device table ─────────────────────────────────────────────────────── */

struct NeuronVk {
    PFN_vkGetPhysicalDeviceMemoryProperties       GetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 GetPhysicalDeviceImageFormatProperties2 = nullptr;
    PFN_vkCreateImage                             CreateImage = nullptr;
    PFN_vkDestroyImage                            DestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements              GetImageMemoryRequirements = nullptr;
    PFN_vkGetImageSubresourceLayout               GetImageSubresourceLayout = nullptr;
    PFN_vkGetMemoryFdPropertiesKHR                GetMemoryFdPropertiesKHR = nullptr;
    PFN_vkAllocateMemory                          AllocateMemory = nullptr;
    PFN_vkFreeMemory                              FreeMemory = nullptr;
    PFN_vkBindImageMemory                         BindImageMemory = nullptr;
    PFN_vkCmdPipelineBarrier                      CmdPipelineBarrier = nullptr;
    PFN_vkCmdCopyImage                            CmdCopyImage = nullptr;
    PFN_vkWaitForFences                           WaitForFences = nullptr;
    PFN_vkCreateFence                             CreateFence = nullptr;
    PFN_vkDestroyFence                            DestroyFence = nullptr;
    PFN_vkCreateCommandPool                       CreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool                      DestroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers                  AllocateCommandBuffers = nullptr;
    PFN_vkFreeCommandBuffers                      FreeCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer                      BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer                        EndCommandBuffer = nullptr;
    PFN_vkQueueSubmit                             QueueSubmit = nullptr;
    PFN_vkDeviceWaitIdle                          DeviceWaitIdle = nullptr;
};

VkInstance       g_inst   = VK_NULL_HANDLE;
VkPhysicalDevice g_pd     = VK_NULL_HANDLE;
VkDevice         g_dev    = VK_NULL_HANDLE;
VkQueue          g_queue  = VK_NULL_HANDLE;
uint32_t         g_qfam   = 0;
NeuronVk         g_nvk{};
VkPhysicalDeviceMemoryProperties g_memprops{};
bool             g_ready     = false;
bool             g_caps_ok   = false;
char             g_caps_reason[160] = "device has not been checked";
char             g_build_info[128]  = "ZeroFG Neuron+ (Hexagon v73 HVX)";

/* ── Engine & session state ──────────────────────────────────────────────────── */

struct LinearSlot {
    VkImage        img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
};

struct TiledSlot {
    VkImage        img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    bool           defined = false;
};

struct Job {
    uint64_t sr_ticket = 0;
    uint64_t period_ns = 0;
    uint32_t flight_idx = 0;
    VkFence  gpu_fence  = VK_NULL_HANDLE;
    bool     do_gen     = false;
    zfn_pair pair{};
    bool     done       = false;
    uint32_t out_ngen   = 0;
    double   dsp_ms     = 0.0;
};

bool          g_started = false;
uint32_t      g_mult    = 2;
float         g_refresh_hz = 120.0f;

int           g_answer_fd = -1;
zfn_session  *g_sess = nullptr;
uint32_t      g_sess_w = 0, g_sess_h = 0;
uint32_t      g_want_w = 0, g_want_h = 0;
VkFormat      g_want_fmt = VK_FORMAT_UNDEFINED;
int           g_sess_mode = 0, g_sess_corner = 0, g_sess_workers = 0;
int           g_sess_pair = 0;
LinearSlot    g_linear[ZFN_SLOTS]{};
TiledSlot     g_real[kFlights]{};

double        g_last_try_ms = 0.0;
uint32_t      g_unsupported_w = 0, g_unsupported_h = 0;
int           g_connect_fail_logged = 0;

/* Producer continuity tracking (compositor thread only). */
uint64_t      g_id_seq   = 0;
uint32_t      g_in_seq   = 0;
uint32_t      g_pair_seq = 0;
bool          g_prev_valid = false;
uint64_t      g_prev_display = 0;
int32_t       g_prev_slot  = -1;
uint64_t      g_prev_id    = 0;
uint32_t      g_last_serial = 0;
double        g_last_frame_ms = 0.0;

/* Worker thread & FIFO ring. */
std::mutex              g_mu;
std::condition_variable g_cv_work;
std::condition_variable g_cv_done;
std::thread             g_worker;
bool                    g_worker_running = false;
bool                    g_worker_shutdown = false;
bool                    g_worker_busy = false;
std::atomic<bool>       g_session_faulted{false};
std::atomic<bool>       g_device_abandoned{false};

Job      g_jobs[kFlights]{};
uint64_t g_head = 0; /* oldest unconsumed by queueOut */
uint64_t g_work = 0; /* oldest not yet finished by worker */
uint64_t g_tail = 0; /* next to enqueue in queueFrame */

/* Telemetry (compositor thread only). */
uint32_t g_stat_pairs = 0;
double   g_stat_ms_sum = 0.0;
double   g_stat_ms_max = 0.0;

uint32_t find_mem_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < g_memprops.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) && (g_memprops.memoryTypes[i].propertyFlags & want) == want)
            return i;
    }
    return UINT32_MAX;
}

bool probe_linear_import_support() {
    if (!g_nvk.GetPhysicalDeviceImageFormatProperties2 || !g_nvk.GetMemoryFdPropertiesKHR ||
        !g_nvk.GetImageSubresourceLayout || !g_nvk.CmdCopyImage || !g_nvk.WaitForFences) {
        snprintf(g_caps_reason, sizeof(g_caps_reason), "missing Vulkan DMA-BUF / DRM modifier entrypoints");
        return false;
    }
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT mod{};
    mod.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT;
    mod.drmFormatModifier = 0; /* DRM_FORMAT_MOD_LINEAR */
    mod.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkPhysicalDeviceExternalImageFormatInfo ext{};
    ext.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO;
    ext.pNext = &mod;
    ext.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;

    VkPhysicalDeviceImageFormatInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
    info.pNext = &ext;
    info.format = VK_FORMAT_R8G8B8A8_UNORM;
    info.type = VK_IMAGE_TYPE_2D;
    info.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    VkExternalImageFormatProperties ext_props{};
    ext_props.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES;
    VkImageFormatProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
    props.pNext = &ext_props;

    if (g_nvk.GetPhysicalDeviceImageFormatProperties2(g_pd, &info, &props) != VK_SUCCESS) {
        snprintf(g_caps_reason, sizeof(g_caps_reason), "driver declined linear RGBA8 DMA-BUF format probe");
        return false;
    }
    if ((ext_props.externalMemoryProperties.externalMemoryFeatures &
         VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) == 0 ||
        props.imageFormatProperties.maxExtent.width < 1920 ||
        props.imageFormatProperties.maxExtent.height < 1080) {
        snprintf(g_caps_reason, sizeof(g_caps_reason), "linear DMA-BUF image not importable up to 1920x1080");
        return false;
    }
    snprintf(g_caps_reason, sizeof(g_caps_reason), "available");
    return true;
}

int extract_ahb_dmabuf_fd(AHardwareBuffer *buffer, off_t minimum, off_t maximum, size_t *out_size) {
    int sockets[2] = {-1, -1};
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) != 0) return -1;
    int rc = AHardwareBuffer_sendHandleToUnixSocket(buffer, sockets[0]);
    alignas(cmsghdr) char control[CMSG_SPACE(32 * sizeof(int))]{};
    char payload[4096];
    iovec iov{payload, sizeof(payload)};
    msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    ssize_t n = (rc == 0) ? recvmsg(sockets[1], &msg, MSG_CMSG_CLOEXEC | MSG_DONTWAIT) : -1;
    close(sockets[0]);
    close(sockets[1]);
    if (n <= 0) return -1;

    int match = -1;
    int count = 0;
    size_t match_sz = 0;
    for (cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) continue;
        for (size_t off = 0; off + sizeof(int) <= c->cmsg_len - CMSG_LEN(0); off += sizeof(int)) {
            int fd = -1;
            memcpy(&fd, CMSG_DATA(c) + off, sizeof(fd));
            struct stat st{};
            if (fstat(fd, &st) == 0 && st.st_size >= minimum && st.st_size <= maximum && ++count == 1) {
                match = fd;
                match_sz = static_cast<size_t>(st.st_size);
            } else {
                close(fd);
            }
        }
    }
    if (count != 1 || (msg.msg_flags & (MSG_CTRUNC | MSG_TRUNC))) {
        if (match >= 0) close(match);
        return -1;
    }
    if (out_size) *out_size = match_sz;
    return match;
}

void signal_answer_fd() {
    if (g_answer_fd < 0) return;
    const uint64_t one = 1;
    (void)!write(g_answer_fd, &one, sizeof(one));
}

struct WorkerLifetimeGuard {
    ~WorkerLifetimeGuard() {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_worker_shutdown = true;
            g_cv_work.notify_all();
        }
        if (g_worker.joinable()) g_worker.join();
        g_worker_running = false;
        if (g_answer_fd >= 0) {
            close(g_answer_fd);
            g_answer_fd = -1;
        }
    }
};
WorkerLifetimeGuard g_worker_guard;

void worker_loop() {
    for (;;) {
        uint64_t idx = 0;
        Job job{};
        {
            std::unique_lock<std::mutex> lk(g_mu);
            g_cv_work.wait(lk, [] { return g_worker_shutdown || g_work < g_tail; });
            if (g_worker_shutdown) return;
            idx = g_work;
            job = g_jobs[idx % kFlights];
            g_worker_busy = true;
        }

        uint32_t out_ngen = 0;
        double dsp_ms = 0.0;

        bool fence_ok = false;
        if (!g_device_abandoned.load(std::memory_order_acquire) && g_dev != VK_NULL_HANDLE &&
            g_nvk.WaitForFences && job.gpu_fence != VK_NULL_HANDLE) {
            VkResult fr = g_nvk.WaitForFences(g_dev, 1, &job.gpu_fence, VK_TRUE, kFenceWaitNs);
            fence_ok = (fr == VK_SUCCESS);
            if (!fence_ok && !g_device_abandoned.load(std::memory_order_acquire)) {
                NLOG("GPU input fence wait failed (%d); passing through real frame only", static_cast<int>(fr));
            }
        }

        if (!fence_ok) g_session_faulted.store(true, std::memory_order_release);
        if (job.sr_ticket) jsr_pair_complete(job.sr_ticket, fence_ok, job.period_ns);
        if (fence_ok && job.do_gen && g_sess && !g_session_faulted.load(std::memory_order_acquire)) {
            const double t0 = now_ms();
            int rc;
            {
                std::lock_guard<std::mutex> lock(g_dsp);
                rc = zfn_generate(g_sess, &job.pair);
            }
            dsp_ms = now_ms() - t0;
            if (rc == ZFN_OK) {
                out_ngen = job.pair.count;
            } else {
                NLOG("zfn_generate returned %d (a=%d b=%d count=%u); no GPU fallback, real frame only",
                     rc, job.pair.a, job.pair.b, job.pair.count);
                if (rc == ZFN_FAILED) g_session_faulted.store(true, std::memory_order_release);
                out_ngen = 0;
            }
        }

        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (idx >= g_head && idx < g_tail) {
                g_jobs[idx % kFlights].out_ngen = out_ngen;
                g_jobs[idx % kFlights].dsp_ms = dsp_ms;
                g_jobs[idx % kFlights].done = true;
            }
            if (g_work == idx) g_work++;
            g_worker_busy = false;
            g_cv_done.notify_all();
        }
        signal_answer_fd();
    }
}

bool ensure_worker() {
    if (g_answer_fd < 0) {
        g_answer_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (g_answer_fd < 0) return false;
    }
    if (!g_worker_running) {
        g_worker_shutdown = false;
        g_worker = std::thread(worker_loop);
        g_worker_running = true;
    }
    return true;
}

void drain_worker_and_clear_queue() {
    {
        std::unique_lock<std::mutex> lk(g_mu);
        for (uint64_t i = g_work; i < g_tail; ++i) g_jobs[i % kFlights].do_gen = false;
        g_cv_work.notify_all();
        g_cv_done.wait(lk, [] { return !g_worker_busy && g_work == g_tail; });
        g_head = g_work = g_tail = 0;
    }
    g_prev_valid = false;
    g_prev_slot = -1;
    g_prev_id = 0;
}

void destroy_vulkan_resources(bool can_destroy) {
    if (can_destroy && g_dev != VK_NULL_HANDLE) {
        for (int i = 0; i < ZFN_SLOTS; ++i) {
            if (g_linear[i].img && g_nvk.DestroyImage) g_nvk.DestroyImage(g_dev, g_linear[i].img, nullptr);
            if (g_linear[i].mem && g_nvk.FreeMemory) g_nvk.FreeMemory(g_dev, g_linear[i].mem, nullptr);
        }
        for (int i = 0; i < kFlights; ++i) {
            if (g_real[i].img) {
                vkp_effects_forget_image(g_real[i].img);
                if (g_nvk.DestroyImage) g_nvk.DestroyImage(g_dev, g_real[i].img, nullptr);
            }
            if (g_real[i].mem && g_nvk.FreeMemory) g_nvk.FreeMemory(g_dev, g_real[i].mem, nullptr);
        }
    }
    memset(g_linear, 0, sizeof(g_linear));
    memset(g_real, 0, sizeof(g_real));
}

void close_session(bool settle_gpu) {
    drain_worker_and_clear_queue();
    if (settle_gpu && !g_device_abandoned.load(std::memory_order_acquire) && g_dev != VK_NULL_HANDLE) {
        vkp_queue_settle();
        if (!vkp_completion_unknown() && g_nvk.DeviceWaitIdle)
            g_nvk.DeviceWaitIdle(g_dev);
    }
    const bool safe_vk = !vkp_completion_unknown() && !g_device_abandoned.load(std::memory_order_acquire);
    destroy_vulkan_resources(safe_vk);
    if (g_sess) {
        std::lock_guard<std::mutex> lock(g_dsp);
        const int rc = zfn_close(g_sess);
        g_sess = nullptr;
        NLOG("session closed (%ux%u, rc=%d)", g_sess_w, g_sess_h, rc);
    }
    g_sess_w = g_sess_h = 0;
    g_sess_mode = g_sess_corner = g_sess_workers = 0;
    g_session_faulted.store(false, std::memory_order_release);
    g_in_seq = 0;
    g_pair_seq = 0;
    g_stat_pairs = 0;
    g_stat_ms_sum = 0.0;
    g_stat_ms_max = 0.0;
}

bool init_linear_slot_ownership() {
    if (!g_nvk.CreateCommandPool || !g_nvk.AllocateCommandBuffers || !g_nvk.BeginCommandBuffer ||
        !g_nvk.EndCommandBuffer || !g_nvk.QueueSubmit || !g_nvk.CreateFence ||
        !g_nvk.WaitForFences || !g_nvk.DestroyFence || !g_nvk.DestroyCommandPool)
        return false;

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.queueFamilyIndex = g_qfam;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    if (g_nvk.CreateCommandPool(g_dev, &pci, nullptr, &pool) != VK_SUCCESS) return false;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cai{};
    cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cai.commandPool = pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    if (g_nvk.AllocateCommandBuffers(g_dev, &cai, &cmd) != VK_SUCCESS) {
        g_nvk.DestroyCommandPool(g_dev, pool, nullptr);
        return false;
    }

    VkFence fence = VK_NULL_HANDLE;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (g_nvk.CreateFence(g_dev, &fci, nullptr, &fence) != VK_SUCCESS) {
        g_nvk.DestroyCommandPool(g_dev, pool, nullptr);
        return false;
    }

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    bool ok = (g_nvk.BeginCommandBuffer(cmd, &bi) == VK_SUCCESS);
    if (ok) {
        VkImageMemoryBarrier acq[ZFN_SLOTS]{};
        VkImageMemoryBarrier rel[ZFN_SLOTS]{};
        for (int i = 0; i < ZFN_SLOTS; ++i) {
            acq[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            acq[i].image = g_linear[i].img;
            acq[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            acq[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            acq[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            acq[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
            acq[i].dstQueueFamilyIndex = g_qfam;
            acq[i].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;

            rel[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            rel[i].image = g_linear[i].img;
            rel[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            rel[i].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            rel[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            rel[i].srcQueueFamilyIndex = g_qfam;
            rel[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
            rel[i].srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        }
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 0, 0, nullptr, 0, nullptr, ZFN_SLOTS, acq);
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 0, 0, nullptr, 0, nullptr, ZFN_SLOTS, rel);
        ok = (g_nvk.EndCommandBuffer(cmd) == VK_SUCCESS);
    }
    if (ok) {
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        ok = (g_nvk.QueueSubmit(g_queue, 1, &si, fence) == VK_SUCCESS) &&
             (g_nvk.WaitForFences(g_dev, 1, &fence, VK_TRUE, 1000000000ULL) == VK_SUCCESS);
    }
    g_nvk.DestroyFence(g_dev, fence, nullptr);
    g_nvk.DestroyCommandPool(g_dev, pool, nullptr);
    return ok;
}

bool create_real_ring(uint32_t w, uint32_t h) {
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    for (int i = 0; i < kFlights; ++i) {
        if (g_nvk.CreateImage(g_dev, &ici, nullptr, &g_real[i].img) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        g_nvk.GetImageMemoryRequirements(g_dev, g_real[i].img, &mr);
        uint32_t idx = find_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (idx == UINT32_MAX) idx = find_mem_type(mr.memoryTypeBits, 0);
        if (idx == UINT32_MAX) return false;
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = idx;
        if (g_nvk.AllocateMemory(g_dev, &mai, nullptr, &g_real[i].mem) != VK_SUCCESS) return false;
        if (g_nvk.BindImageMemory(g_dev, g_real[i].img, g_real[i].mem, 0) != VK_SUCCESS) return false;
        g_real[i].defined = false;
    }
    return true;
}

bool open_session(uint32_t w, uint32_t h) {
    const int mode    = g_conf_neuron_mode.load(std::memory_order_relaxed);
    const int corner  = g_conf_neuron_corner.load(std::memory_order_relaxed);
    const int workers = g_conf_neuron_workers.load(std::memory_order_relaxed);
    const int paired  = g_conf_pair.load(std::memory_order_relaxed);

    if (g_sess && !g_session_faulted.load(std::memory_order_acquire) &&
        g_sess_w == w && g_sess_h == h &&
        g_sess_mode == mode && g_sess_corner == corner && g_sess_workers == workers && g_sess_pair == paired) {
        return true;
    }

    if (g_sess) close_session(true);

    if (!((w == 1280 && h == 720) || (w == 1920 && h == 1080))) {
        if (g_unsupported_w != w || g_unsupported_h != h) {
            g_unsupported_w = w;
            g_unsupported_h = h;
            NLOG("geometry %ux%u unsupported (Neuron+ supports 1280x720 and 1920x1080); passing through real frames",
                 w, h);
        }
        return false;
    }
    g_unsupported_w = g_unsupported_h = 0;

    const double now = now_ms();
    if (g_last_try_ms > 0.0 && (now - g_last_try_ms) < kRetryMs) return false;
    g_last_try_ms = now;

    if (!ensure_worker()) return false;

    const char *sock_name = (h == 720) ? kSock720 : kSock1080;
    int err = 0;
    int fd = zero_spawn((int)h, NULL);
    if (fd < 0) err = errno;
    if (fd < 0) {
        if (!g_connect_fail_logged) {
            g_connect_fail_logged = 1;
            NLOG("daemon @%s unavailable (%s); passing through real frames (no GPU fallback, retrying every 2s)",
                 sock_name, strerror(err));
        }
        return false;
    }

    zfn_options opts{};
    opts.width   = static_cast<int32_t>(w);
    opts.height  = static_cast<int32_t>(h);
    opts.mode    = mode;
    opts.workers = workers;
    opts.corner  = corner;

    zfn_session *sess = nullptr;
    // Effects and FG poll at different times. Serialize the actual VTCM
    // acquisition with HTP and publish the session and policy together.
    std::unique_lock<std::mutex> lease(g_dsp);
    const int rc = zfn_open_cached(&sess, fd, &opts, paired ? ZFN_CACHE_PAIR : ZFN_CACHE_DEFAULT);
    if (rc != ZFN_OK || !sess) {
        NLOG("zfn_open(%ux%u mode=%d workers=%d corner=%d) failed (rc=%d); no GPU fallback",
             w, h, mode, workers, corner, rc);
        return false;
    }
    g_sess = sess;
    g_sess_w = w;
    g_sess_h = h;
    g_sess_mode = mode;
    g_sess_corner = corner;
    g_sess_workers = workers;
    g_sess_pair = paired;
    lease.unlock();

    const uint32_t row_bytes = w * 4u;
    const off_t min_bytes = static_cast<off_t>(row_bytes) * static_cast<off_t>(h);
    const off_t max_bytes = min_bytes + static_cast<off_t>(row_bytes) * 128;

    VkSubresourceLayout row{};
    row.rowPitch = row_bytes;
    VkImageDrmFormatModifierExplicitCreateInfoEXT drm{};
    drm.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT;
    drm.drmFormatModifier = 0; /* DRM_FORMAT_MOD_LINEAR */
    drm.drmFormatModifierPlaneCount = 1;
    drm.pPlaneLayouts = &row;

    VkExternalMemoryImageCreateInfo ext_img{};
    ext_img.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    ext_img.pNext = &drm;
    ext_img.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;

    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.pNext = &ext_img;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    bool ok = true;
    for (int i = 0; i < ZFN_SLOTS && ok; ++i) {
        AHardwareBuffer *ahb = zfn_image(g_sess, i);
        if (!ahb) { ok = false; break; }
        size_t alloc_sz = 0;
        int dma_fd = extract_ahb_dmabuf_fd(ahb, min_bytes, max_bytes, &alloc_sz);
        if (dma_fd < 0) {
            NLOG("slot %d: could not extract linear DMA-BUF fd", i);
            ok = false;
            break;
        }
        if (g_nvk.CreateImage(g_dev, &ici, nullptr, &g_linear[i].img) != VK_SUCCESS) {
            close(dma_fd);
            ok = false;
            break;
        }
        VkMemoryRequirements mr{};
        g_nvk.GetImageMemoryRequirements(g_dev, g_linear[i].img, &mr);
        VkMemoryFdPropertiesKHR fd_props{};
        fd_props.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR;
        if (mr.size > alloc_sz ||
            g_nvk.GetMemoryFdPropertiesKHR(g_dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
                                           dma_fd, &fd_props) != VK_SUCCESS) {
            close(dma_fd);
            ok = false;
            break;
        }
        const uint32_t mtype = find_mem_type(mr.memoryTypeBits & fd_props.memoryTypeBits, 0);
        if (mtype == UINT32_MAX) {
            close(dma_fd);
            ok = false;
            break;
        }
        int imp_fd = fcntl(dma_fd, F_DUPFD_CLOEXEC, 0);
        close(dma_fd);
        if (imp_fd < 0) { ok = false; break; }

        VkMemoryDedicatedAllocateInfo dedicated{};
        dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
        dedicated.image = g_linear[i].img;

        VkImportMemoryFdInfoKHR imp{};
        imp.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
        imp.pNext = &dedicated;
        imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        imp.fd = imp_fd;

        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.pNext = &imp;
        mai.allocationSize = alloc_sz;
        mai.memoryTypeIndex = mtype;

        if (g_nvk.AllocateMemory(g_dev, &mai, nullptr, &g_linear[i].mem) != VK_SUCCESS) {
            close(imp_fd);
            ok = false;
            break;
        }
        if (g_nvk.BindImageMemory(g_dev, g_linear[i].img, g_linear[i].mem, 0) != VK_SUCCESS) {
            ok = false;
            break;
        }
        VkImageSubresource sub{VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT, 0, 0};
        VkSubresourceLayout got{};
        g_nvk.GetImageSubresourceLayout(g_dev, g_linear[i].img, &sub, &got);
        if (got.offset != 0 || got.rowPitch != row_bytes) {
            NLOG("slot %d: linear layout mismatch (offset=%llu pitch=%llu want=%u)",
                 i, static_cast<unsigned long long>(got.offset),
                 static_cast<unsigned long long>(got.rowPitch), row_bytes);
            ok = false;
            break;
        }
    }

    if (ok) ok = init_linear_slot_ownership();
    if (ok) ok = create_real_ring(w, h);

    if (!ok) {
        NLOG("Vulkan linear DMA-BUF import failed for %ux%u; closing session", w, h);
        close_session(true);
        return false;
    }

    g_connect_fail_logged = 0;
    snprintf(g_build_info, sizeof(g_build_info),
             "ZeroFG Neuron+ HVX (%ux%u mode %d, %dw c%d)", w, h, mode, workers, corner);
    NLOG("ready: %ux%u mode=%d workers=%d corner=%d VTCM=%s (9 linear DMA-BUF slots, async queued)",
         w, h, mode, workers, corner, paired ? "pair" : "session");
    return true;
}

void linear_owner_barrier(VkCommandBuffer cmd, VkImage img, bool take, VkAccessFlags access,
                          VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.image = img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = take ? VK_QUEUE_FAMILY_FOREIGN_EXT : g_qfam;
    b.dstQueueFamilyIndex = take ? g_qfam : VK_QUEUE_FAMILY_FOREIGN_EXT;
    if (take) b.dstAccessMask = access;
    else      b.srcAccessMask = access;
    g_nvk.CmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

}  // namespace

extern "C" {

void fge_neuron_poll_conf(void) {
    const uint64_t now = now_ns();
    if (g_conf_last_poll_ns && (now - g_conf_last_poll_ns) < 250000000ULL) return;
    g_conf_last_poll_ns = now;

    struct stat st{};
    if (stat(kConfPath, &st) != 0) {
        if (g_conf_present) {
            g_conf_present = 0;
            g_conf_mtime = 0;
            g_conf_size = -1;
            g_conf_mode.store(FGE_FG_UI, std::memory_order_relaxed);
            g_conf_force_mult.store(0, std::memory_order_relaxed);
            g_conf_neuron_mode.store(70, std::memory_order_relaxed);
            g_conf_neuron_corner.store(1, std::memory_order_relaxed);
            g_conf_neuron_workers.store(4, std::memory_order_relaxed);
            g_conf_pair.store(0, std::memory_order_relaxed);
        }
        return;
    }
    if (g_conf_present && st.st_mtime == g_conf_mtime &&
        st.st_mtim.tv_nsec == g_conf_nsec && st.st_size == g_conf_size) return;

    FILE *f = fopen(kConfPath, "r");
    if (!f) return;

    int mode = FGE_FG_UI;
    int force_mult = 0;
    int n_mode = 70;
    int n_corner = 1;
    int n_workers = 4;
    int htp = 0;

    char line[384];
    while (fgets(line, sizeof(line), f)) {
        trim_line(line);
        if (line[0] == '\0' || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line;
        const char *v = eq + 1;
        if (strcmp(k, "grid") == 0) {
            htp = strcmp(v, "npu") == 0 || strcmp(v, "3") == 0;
        } else if (strcmp(k, "fg") == 0) {
            if (strcmp(v, "neuron") == 0 || strcmp(v, "npu") == 0) mode = FGE_FG_NEURON;
            else if (strcmp(v, "gpu") == 0) mode = FGE_FG_GPU;
            else if (strcmp(v, "off") == 0) mode = FGE_FG_OFF;
            else mode = FGE_FG_UI;
        } else if (strcmp(k, "fg_force_mult") == 0) {
            int m = atoi(v);
            if (m >= 2 && m <= 4) force_mult = m;
            else force_mult = 0;
        } else if (strcmp(k, "neuron_mode") == 0) {
            int nm = atoi(v);
            if (nm >= 52 && nm <= 70) n_mode = nm;
        } else if (strcmp(k, "neuron_corner") == 0) {
            int nc = atoi(v);
            if (nc >= 1 && nc <= 3) n_corner = nc;
        } else if (strcmp(k, "neuron_workers") == 0) {
            int nw = atoi(v);
            if (nw >= 1 && nw <= 4) n_workers = nw;
        }
    }
    fclose(f);

    g_conf_pair.store(htp && mode == FGE_FG_NEURON, std::memory_order_relaxed);
    const int prev_mode = g_conf_mode.exchange(mode, std::memory_order_relaxed);
    const int prev_mult = g_conf_force_mult.exchange(force_mult, std::memory_order_relaxed);
    g_conf_neuron_mode.store(n_mode, std::memory_order_relaxed);
    g_conf_neuron_corner.store(n_corner, std::memory_order_relaxed);
    g_conf_neuron_workers.store(n_workers, std::memory_order_relaxed);

    g_conf_present = 1;
    g_conf_mtime = st.st_mtime;
    g_conf_nsec = st.st_mtim.tv_nsec;
    g_conf_size = st.st_size;

    if (prev_mode != mode || prev_mult != force_mult) {
        const char *mname = (mode == FGE_FG_NEURON) ? "neuron"
                          : (mode == FGE_FG_GPU)    ? "gpu"
                          : (mode == FGE_FG_OFF)    ? "off" : "ui";
        NLOG("config reload: fg=%s force_mult=%d neuron_mode=%d corner=%d workers=%d",
             mname, force_mult, n_mode, n_corner, n_workers);
    }
}

int fge_dsp_begin(void) {
    g_dsp.lock();
    // A session lease survives the gap between generation calls. Never
    // dispatch a fold against that lease, even if the file now says paired.
    if (g_sess && !g_sess_pair) {
        g_dsp.unlock();
        return 0;
    }
    return 1;
}
void fge_dsp_end(void) { g_dsp.unlock(); }

int fge_neuron_conf_mode(void) {
    return g_conf_mode.load(std::memory_order_relaxed);
}

int fge_neuron_force_mult(void) {
    return g_conf_force_mult.load(std::memory_order_relaxed);
}

void fge_neuron_device_ready(PFN_vkGetInstanceProcAddr gipa, VkInstance inst,
                             VkPhysicalDevice pd, VkDevice dev, VkQueue queue, uint32_t qfam) {
    g_inst = inst;
    g_pd = pd;
    g_dev = dev;
    g_queue = queue;
    g_qfam = qfam;
    g_nvk = {};
    g_device_abandoned.store(false, std::memory_order_release);

    if (gipa && inst) {
        g_nvk.GetPhysicalDeviceMemoryProperties =
            reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
                gipa(inst, "vkGetPhysicalDeviceMemoryProperties"));
        g_nvk.GetPhysicalDeviceImageFormatProperties2 =
            reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties2>(
                gipa(inst, "vkGetPhysicalDeviceImageFormatProperties2"));
        auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(inst, "vkGetDeviceProcAddr"));
        if (gdpa && dev) {
#define NLOAD(n) g_nvk.n = reinterpret_cast<PFN_vk##n>(gdpa(dev, "vk" #n))
            NLOAD(CreateImage);
            NLOAD(DestroyImage);
            NLOAD(GetImageMemoryRequirements);
            NLOAD(GetImageSubresourceLayout);
            NLOAD(GetMemoryFdPropertiesKHR);
            NLOAD(AllocateMemory);
            NLOAD(FreeMemory);
            NLOAD(BindImageMemory);
            NLOAD(CmdPipelineBarrier);
            NLOAD(CmdCopyImage);
            NLOAD(WaitForFences);
            NLOAD(CreateFence);
            NLOAD(DestroyFence);
            NLOAD(CreateCommandPool);
            NLOAD(DestroyCommandPool);
            NLOAD(AllocateCommandBuffers);
            NLOAD(FreeCommandBuffers);
            NLOAD(BeginCommandBuffer);
            NLOAD(EndCommandBuffer);
            NLOAD(QueueSubmit);
            NLOAD(DeviceWaitIdle);
#undef NLOAD
        }
    }
    if (g_nvk.GetPhysicalDeviceMemoryProperties && pd)
        g_nvk.GetPhysicalDeviceMemoryProperties(pd, &g_memprops);
    g_ready = (dev != VK_NULL_HANDLE && g_nvk.CreateImage && g_nvk.CmdCopyImage && g_nvk.WaitForFences);
    g_caps_ok = g_ready && probe_linear_import_support();
}

void fge_neuron_device_lost(void) {
    g_device_abandoned.store(true, std::memory_order_release);
    close_session(false);
    g_started = false;
    g_want_w = g_want_h = 0;
    g_want_fmt = VK_FORMAT_UNDEFINED;
    g_ready = false;
    g_caps_ok = false;
    g_dev = VK_NULL_HANDLE;
    g_queue = VK_NULL_HANDLE;
    g_pd = VK_NULL_HANDLE;
    g_inst = VK_NULL_HANDLE;
    g_nvk = {};
    snprintf(g_caps_reason, sizeof(g_caps_reason), "device lost");
}

int fge_neuron_caps_ok(void) { return g_caps_ok ? 1 : 0; }
const char *fge_neuron_caps_reason(void) { return g_caps_reason; }
int fge_neuron_format_ok(VkFormat fmt) { return (g_caps_ok && fmt == VK_FORMAT_R8G8B8A8_UNORM) ? 1 : 0; }

int fge_neuron_start(void) {
    if (!g_caps_ok || !g_ready) return 0;
    if (!ensure_worker()) return 0;
    g_started = true;
    g_last_try_ms = 0.0;
    g_connect_fail_logged = 0;
    g_unsupported_w = g_unsupported_h = 0;
    snprintf(g_build_info, sizeof(g_build_info), "ZeroFG Neuron+ HVX (mode %d, %dw c%d)",
             g_conf_neuron_mode.load(std::memory_order_relaxed),
             g_conf_neuron_workers.load(std::memory_order_relaxed),
             g_conf_neuron_corner.load(std::memory_order_relaxed));
    return 1;
}

void fge_neuron_stop(void) {
    close_session(true);
    g_started = false;
    g_want_w = g_want_h = 0;
    g_want_fmt = VK_FORMAT_UNDEFINED;
}

int fge_neuron_active(void) { return g_started ? 1 : 0; }
int fge_neuron_unavailable(void) { return 0; } /* Never permanently locks out; retries daemon / new sizes */

void fge_neuron_configure(uint32_t multiplier, float refresh_hz) {
    g_mult = std::clamp(multiplier, 2u, 4u);
    g_refresh_hz = refresh_hz > 1.0f ? refresh_hz : 120.0f;
}

int fge_neuron_prepare(uint32_t w, uint32_t h, VkFormat fmt) {
    if (!g_started || !g_ready) return 0;
    const bool geom_changed = (g_want_w != w || g_want_h != h || g_want_fmt != fmt);
    g_want_w = w;
    g_want_h = h;
    g_want_fmt = fmt;
    if (geom_changed) g_last_try_ms = 0.0;
    if (fmt != VK_FORMAT_R8G8B8A8_UNORM) {
        if (g_sess) close_session(true);
        return 1; /* Pass through non-RGBA8 without marking engine permanently failed */
    }
    (void)open_session(w, h);
    return 1;
}

uint32_t fge_neuron_plan(uint32_t capacity, uint64_t) {
    const uint32_t want = g_mult > 1 ? g_mult - 1u : 1u;
    return std::min<uint32_t>({want, capacity, static_cast<uint32_t>(ZFN_OUTPUTS)});
}

const char *fge_neuron_build_info(void) { return g_build_info; }

int fge_neuron_queues(void) {
    return (g_started && vkp_queue_supported()) ? 1 : 0;
}

uint32_t fge_neuron_frame(VkCommandBuffer cmd, VkImage source, uint32_t planned,
                          const VkImage *, const VkImageView *, uint32_t capacity, uint32_t serial) {
    if (!g_started || !g_ready || !vkp_pass_can_queue()) return 0;

    /* Lazy reconnect / live config reload if session is closed, faulted, or mode/corner/workers changed. */
    const bool cfg_changed = g_sess && (
        g_sess_mode != g_conf_neuron_mode.load(std::memory_order_relaxed) ||
        g_sess_corner != g_conf_neuron_corner.load(std::memory_order_relaxed) ||
        g_sess_workers != g_conf_neuron_workers.load(std::memory_order_relaxed) ||
        g_sess_pair != g_conf_pair.load(std::memory_order_relaxed));
    if (cfg_changed) g_last_try_ms = 0.0;
    if (!g_sess || g_session_faulted.load(std::memory_order_acquire) || cfg_changed) {
        if (g_want_fmt == VK_FORMAT_R8G8B8A8_UNORM && g_want_w > 0 && g_want_h > 0) {
            if (!open_session(g_want_w, g_want_h)) return 0;
        } else {
            return 0;
        }
    }

    uint64_t pending = 0;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        pending = g_tail - g_head;
    }
    if (pending >= static_cast<uint64_t>(kMaxPending)) return 0;

    const uint64_t seq = g_tail;
    const uint32_t flight_idx = static_cast<uint32_t>(seq % kFlights);
    const int32_t  b_slot = static_cast<int32_t>((g_in_seq++) % ZFN_INPUTS);
    const uint64_t b_id   = ++g_id_seq;
    const double   now    = now_ms();

    /* Order any prior queueOut transfer reads on g_queue before this submission's gpu_fence signals. */
    VkMemoryBarrier order_bar{};
    order_bar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    order_bar.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    order_bar.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 1, &order_bar, 0, nullptr, 0, nullptr);

    /* 1. Save real frame to private tiled GPU ring slot (never read back from linear AHB). */
    VkImageMemoryBarrier rbar{};
    rbar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    rbar.image = g_real[flight_idx].img;
    rbar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    rbar.oldLayout = g_real[flight_idx].defined ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
    rbar.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    rbar.srcAccessMask = g_real[flight_idx].defined ? VK_ACCESS_TRANSFER_READ_BIT : 0;
    rbar.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    rbar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    rbar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &rbar);
    g_real[flight_idx].defined = true;

    VkImageCopy region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {g_sess_w, g_sess_h, 1};
    g_nvk.CmdCopyImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL,
                       g_real[flight_idx].img, VK_IMAGE_LAYOUT_GENERAL, 1, &region);

    rbar.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    rbar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    rbar.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &rbar);

    /* 2. Copy real frame into linear AHB input slot b_slot and release to FOREIGN_EXT for Hexagon DSP. */
    linear_owner_barrier(cmd, g_linear[b_slot].img, true, VK_ACCESS_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    g_nvk.CmdCopyImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL,
                       g_linear[b_slot].img, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    linear_owner_barrier(cmd, g_linear[b_slot].img, false, VK_ACCESS_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);

    /* 3. Submit non-blockingly and hand gpu_fence to Neuron+ worker thread. */
    const VkFence fence = vkp_pass_queue();
    if (fence == VK_NULL_HANDLE) return 0;

    uint64_t display = 0;
    const uint64_t ticket = jsr_pair_claim(cmd, &display);
    const bool adjacent = (!display && !g_prev_display) ||
                          (display && g_prev_display && display == g_prev_display + 1);
    const bool consecutive = adjacent && g_prev_valid && (serial == g_last_serial + 1) && ((now - g_last_frame_ms) <= kStaleMs);
    const uint32_t want_gen = std::min<uint32_t>({planned, capacity, static_cast<uint32_t>(ZFN_OUTPUTS)});
    const bool do_gen = consecutive && want_gen >= 1 && (g_prev_slot != b_slot) && (g_prev_id != 0);

    Job job{};
    job.flight_idx = flight_idx;
    job.gpu_fence  = fence;
    job.sr_ticket  = ticket;
    job.period_ns  = static_cast<uint64_t>(1e9 * g_mult / g_refresh_hz);
    job.do_gen     = do_gen;
    job.done       = false;
    job.out_ngen   = 0;
    if (do_gen) {
        const int bank = static_cast<int>((g_pair_seq++) & 1u);
        const int base = ZFN_INPUTS + bank * ZFN_OUTPUTS; /* 3..5 or 6..8 */
        job.pair.a_id  = g_prev_id;
        job.pair.b_id  = b_id;
        job.pair.a     = g_prev_slot;
        job.pair.b     = b_slot;
        job.pair.count = want_gen;
        for (uint32_t k = 0; k < want_gen; ++k) {
            job.pair.output[k] = base + static_cast<int>(k);
            job.pair.phase[k]  = static_cast<float>(k + 1u) / static_cast<float>(want_gen + 1u);
        }
    }

    g_prev_valid    = true;
    g_prev_display  = display;
    g_prev_slot     = b_slot;
    g_prev_id       = b_id;
    g_last_serial   = serial;
    g_last_frame_ms = now;

    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_jobs[seq % kFlights] = job;
        g_tail = seq + 1;
        g_cv_work.notify_one();
    }
    return 0; /* Queued asynchronously; vkp_pass_begin_generate returns VKP_PASS_QUEUED */
}

int fge_neuron_queue_ready(int make_room) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_head == g_tail) return 0;
    if (g_jobs[g_head % kFlights].done) return 1;
    if (make_room && (g_tail - g_head) >= static_cast<uint64_t>(kMaxPending)) return 1;
    return 0;
}

int fge_neuron_queue_peek(int, uint32_t *, uint32_t *, uint32_t *) {
    /* Use standard queued g_ring path (also supports post_upscale and avoids UBWC direct-write edge cases). */
    return 0;
}

uint32_t fge_neuron_queue_out(VkCommandBuffer cmd, const VkImage *images, const VkImageView *,
                              uint32_t capacity, VkImage *real, uint32_t *w, uint32_t *h) {
    Job job{};
    bool have = false;
    {
        std::unique_lock<std::mutex> lk(g_mu);
        g_cv_done.wait(lk, [] { return g_head == g_tail || g_jobs[g_head % kFlights].done; });
        if (g_head < g_tail) {
            job = g_jobs[g_head % kFlights];
            g_head++;
            have = true;
        }
    }
    if (!have) {
        if (real) *real = VK_NULL_HANDLE;
        if (w) *w = 0;
        if (h) *h = 0;
        return 0;
    }

    uint32_t gn = job.out_ngen;
    if (gn > capacity || !g_sess || g_session_faulted.load(std::memory_order_acquire)) gn = 0;

    if (gn > 0 && images) {
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {g_sess_w, g_sess_h, 1};

        for (uint32_t g = 0; g < gn; ++g) {
            const int32_t slot = job.pair.output[g];
            linear_owner_barrier(cmd, g_linear[slot].img, true, VK_ACCESS_TRANSFER_READ_BIT,
                                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkImageMemoryBarrier dbar{};
            dbar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            dbar.image = images[g];
            dbar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            dbar.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            dbar.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            dbar.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            dbar.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            dbar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            dbar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                     0, 0, nullptr, 0, nullptr, 1, &dbar);

            g_nvk.CmdCopyImage(cmd, g_linear[slot].img, VK_IMAGE_LAYOUT_GENERAL,
                               images[g], VK_IMAGE_LAYOUT_GENERAL, 1, &region);

            linear_owner_barrier(cmd, g_linear[slot].img, false, VK_ACCESS_TRANSFER_READ_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            dbar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            dbar.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
            g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                     0, 0, nullptr, 0, nullptr, 1, &dbar);
        }

        g_stat_pairs++;
        if (g_stat_pairs == 1 || g_stat_pairs % 30 == 0) {
            char line[120];
            snprintf(line,sizeof(line),"Neuron+  %up x%u   M%d   %.2f ms last pair",g_sess_h,gn+1u,g_sess_mode,job.dsp_ms);
            zero_report("fg.live",line);
        }
        g_stat_ms_sum += job.dsp_ms;
        if (job.dsp_ms > g_stat_ms_max) g_stat_ms_max = job.dsp_ms;
        if (g_stat_pairs >= 120) {
            NLOG("%ux%u mode %d x%u: %u pairs, avg %.2f ms NPU, max %.2f ms",
                 g_sess_w, g_sess_h, g_sess_mode, gn + 1u, g_stat_pairs,
                 g_stat_ms_sum / static_cast<double>(g_stat_pairs), g_stat_ms_max);
            g_stat_pairs = 0;
            g_stat_ms_sum = 0.0;
            g_stat_ms_max = 0.0;
        }
    }

    if (real) *real = g_real[job.flight_idx].img;
    if (w) *w = g_sess_w;
    if (h) *h = g_sess_h;
    return gn;
}

void fge_neuron_queue_drop(void) {
    drain_worker_and_clear_queue();
    if (g_sess) {
        if (g_session_faulted.load(std::memory_order_acquire)) {
            close_session(true);
        } else {
            zfn_reset(g_sess);
        }
    }
}

int fge_neuron_answer_fd(void) { return g_answer_fd; }

}  // extern "C"
