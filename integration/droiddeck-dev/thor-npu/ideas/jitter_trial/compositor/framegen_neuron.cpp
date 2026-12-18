/*
 * framegen_neuron.cpp — Async queued ZeroFG Neuron+ (Hexagon v73 HVX) frame-generation
 * backend for DroidDeck (commit c83d4bc).
 */
#include "framegen_neuron.h"

#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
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
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

#include "inline.h"
#include "zero_transport.h"

extern "C" {
#include "framegen_bridge.h"
void droiddeck_log(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int  vkp_framegen_wait_idle(void);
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

constexpr const char *kConfPath = JSR_CONF_PATH;
#ifndef ZERO_START_HVX
constexpr const char *kSock720  = "thor_neuron_fg_720";
constexpr const char *kSock1080 = "thor_neuron_fg_1080";
#endif

constexpr int    kFlights        = VKP_QUEUE_FRAMES; /* 6 */
constexpr int    kMaxPending     = 2;  /* Fits 3 input slots + 2 output banks with zero aliasing */
static_assert(kMaxPending < kFlights && kMaxPending + 1 <= ZFN_INPUTS &&
              ZFN_INPUTS + kMaxPending * ZFN_OUTPUTS <= ZFN_SLOTS);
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
    PFN_vkBeginCommandBuffer                      BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer                        EndCommandBuffer = nullptr;
    PFN_vkQueueSubmit                             QueueSubmit = nullptr;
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
bool             g_wait_failed = false; // Preserve imports until DD confirms device loss.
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
    VkFence  fold_fence = VK_NULL_HANDLE;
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
int           g_sess_mode = 0;
LinearSlot    g_linear[ZFN_SLOTS]{};
// DD submits or aborts a queued read before recording another input.
// Reuse on the same queue is ordered by the input barrier. Only jobs still
// in the FIFO need distinct real images. DD keeps all its flight fences.
TiledSlot     g_real[kMaxPending]{};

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
pthread_t               g_worker{};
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
    if (n < 0) return -1;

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
    if (!n || count != 1 || (msg.msg_flags & (MSG_CTRUNC | MSG_TRUNC))) {
        if (match >= 0) close(match);
        return -1;
    }
    if (out_size) *out_size = match_sz;
    return match;
}

#ifndef ZERO_START_HVX
int connect_abstract_seqpacket(const char *name, int *out_errno) {
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        if (out_errno) *out_errno = errno;
        return -1;
    }
    sockaddr_un sa{};
    sa.sun_family = AF_UNIX;
    const size_t nlen = strlen(name);
    if (nlen + 1 >= sizeof(sa.sun_path)) {
        close(fd);
        if (out_errno) *out_errno = EINVAL;
        return -1;
    }
    sa.sun_path[0] = '\0';
    memcpy(sa.sun_path + 1, name, nlen);
    const socklen_t slen = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + nlen);
    // A full daemon backlog must not strand the worker before it can
    // publish a cancellation descriptor. Restore blocking packet I/O.
    if (connect(fd, reinterpret_cast<sockaddr *>(&sa), slen) != 0 ||
        fcntl(fd, F_SETFL, 0) != 0) {
        if (out_errno) *out_errno = errno;
        close(fd);
        return -1;
    }
    return fd;
}

#endif

void signal_answer_fd() {
    if (g_answer_fd < 0) return;
    const uint64_t one = 1;
    (void)!write(g_answer_fd, &one, sizeof(one));
}

// The presenter owns Vulkan. The existing Neuron worker opens the transport,
// negotiates the buffers and disposes any session the presenter never takes.
struct SessionSpec {
    uint32_t width, height;
    int mode, corner, workers, paired;
    bool operator==(const SessionSpec &) const = default;
};

SessionSpec wanted_session(uint32_t w, uint32_t h) {
    return {w, h, g_conf_neuron_mode.load(std::memory_order_relaxed),
            g_conf_neuron_corner.load(std::memory_order_relaxed),
            g_conf_neuron_workers.load(std::memory_order_relaxed),
            g_conf_pair.load(std::memory_order_relaxed)};
}

enum class OpenStep { idle, queued, connecting, done, discard };
struct PendingOpen {
    OpenStep step = OpenStep::idle;
    SessionSpec spec{};
    int interrupt = -1;
    int err = 0, rc = ZFN_FAILED;
    bool cancel = false;
    zfn_session *session = nullptr;
};
PendingOpen g_open;  // g_mu
SessionSpec g_last_spec{};  // presenter only
/* g_dsp guards the previous owner's socket too. A local timeout is not
 * an acknowledgement. Keep accepting real frames while that peer drains.
 * No polling loop or extra thread is needed on either path. */
int g_retiring_htp = -1;
bool dsp_available_locked() {
    if (g_retiring_htp < 0) return true;
    pollfd fd{g_retiring_htp, POLLIN, 0};
    if (poll(&fd, 1, 0) <= 0 || !(fd.revents & POLLHUP)) return false;
    close(g_retiring_htp);
    g_retiring_htp = -1;
    NLOG("HTP worker disconnected, DSP available");
    return true;
}
bool g_hvx_exclusive = false;  // g_dsp, covers negotiation and the entire session lease
std::atomic<int> g_session_state{FGE_NEURON_STOPPED};

void connect_worker(const SessionSpec &spec) {
#ifdef ZERO_START_HVX
    int fd = ZERO_START_HVX(spec.height);
    int err = fd < 0 ? errno : 0;
#else
    int err = 0;
    int fd = connect_abstract_seqpacket(spec.height == 720 ? kSock720 : kSock1080, &err);
#endif
    int rc = ZFN_FAILED;
    zfn_session *session = nullptr;
    if (fd >= 0) {
        // zfn_open_cached consumes fd. Keep a separate reference until the
        // handshake finishes so stop never shuts down a reused descriptor.
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_open.cancel) {
            g_open.interrupt = fcntl(fd, F_DUPFD_CLOEXEC, 3);
            if (g_open.interrupt < 0) err = errno;
        }
        if (g_open.interrupt < 0) { close(fd); fd = -1; }
    }
    if (fd >= 0) {
        // Check for an incomplete previous HTP job before leasing VTCM.
        std::lock_guard<std::mutex> lock(g_dsp);
        if (!dsp_available_locked()) { close(fd); fd = -1; err = EBUSY; }
        else if (!spec.paired) g_hvx_exclusive = true;
    }
    if (fd >= 0) {
        zfn_options opts{};
        opts.width = static_cast<int32_t>(spec.width);
        opts.height = static_cast<int32_t>(spec.height);
        opts.mode = spec.mode;
        opts.workers = spec.workers;
        opts.corner = spec.corner;
        rc = zfn_open_cached(&session, fd, &opts, spec.paired ? ZFN_CACHE_PAIR : ZFN_CACHE_DEFAULT);
        if (rc != ZFN_OK || !session) {
            if (session) zfn_close(session);
            session = nullptr;
            if (!spec.paired) {
                std::lock_guard<std::mutex> lock(g_dsp);
                g_hvx_exclusive = false;
            }
        }
    }
    std::unique_lock<std::mutex> lk(g_mu);
    if (g_open.interrupt >= 0) close(g_open.interrupt);
    g_open.interrupt = -1;
    g_open.rc = rc;
    g_open.err = err;
    g_open.session = session;
    g_open.step = g_open.cancel ? OpenStep::discard : OpenStep::done;
    if (g_open.cancel) return;
    if (!session) {
        g_session_state = FGE_NEURON_UNAVAILABLE;
        return;
    }

    // A game can stop submitting immediately after prepare. Release the
    // nine unimported buffers and any session lease if nobody adopts them.
    if (!g_cv_work.wait_for(lk, std::chrono::milliseconds(2000),
            [] { return g_open.step != OpenStep::done || g_worker_shutdown; })) {
        g_open.step = OpenStep::discard;
    }
}

// Caller holds g_mu. Discarding an offer, changing settings or stopping
// never waits on the transport. Only the worker closes an unadopted session.
void cancel_open_locked() {
    if (g_open.step == OpenStep::idle) return;
    g_last_try_ms = 0;
    if (g_open.step == OpenStep::queued) {
        g_open = {};
    } else if (g_open.step == OpenStep::connecting && !g_open.cancel) {
        g_open.cancel = true;
        if (g_open.interrupt >= 0) shutdown(g_open.interrupt, SHUT_RDWR);
    } else if (g_open.step == OpenStep::done) {
        g_open.step = OpenStep::discard;
        g_cv_work.notify_one();
    }
}

void cancel_open() {
    std::lock_guard<std::mutex> lk(g_mu);
    cancel_open_locked();
}

void discard_open_worker(zfn_session *session, int paired) {
    if (session) zfn_close(session);
    if (!paired && session) {
        std::lock_guard<std::mutex> lock(g_dsp);
        g_hvx_exclusive = false;
    }
    std::lock_guard<std::mutex> lk(g_mu);
    g_open = {};
}

struct WorkerLifetimeGuard {
    ~WorkerLifetimeGuard() {
        cancel_open();
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_worker_shutdown = true;
            g_cv_work.notify_all();
        }
        if (g_worker_running) pthread_join(g_worker, nullptr);
        g_worker_running = false;
        {
            std::lock_guard<std::mutex> lock(g_dsp);
            if (g_retiring_htp >= 0) close(g_retiring_htp);
            g_retiring_htp = -1;
        }
        if (g_answer_fd >= 0) {
            close(g_answer_fd);
            g_answer_fd = -1;
        }
    }
};
WorkerLifetimeGuard g_worker_guard;

bool wait_input(VkFence fence) {
    if (g_device_abandoned.load(std::memory_order_acquire) || !g_dev ||
        !g_nvk.WaitForFences || !fence) return false;
    const VkResult rc = g_nvk.WaitForFences(g_dev, 1, &fence, VK_TRUE, kFenceWaitNs);
    if (rc != VK_SUCCESS && !g_device_abandoned.load(std::memory_order_acquire))
        NLOG("GPU input fence wait failed (%d); passing through real frame only", static_cast<int>(rc));
    return rc == VK_SUCCESS;
}

void *worker_loop(void *) {
    for (;;) {
        uint64_t idx = 0;
        Job job{};
        {
            std::unique_lock<std::mutex> lk(g_mu);
            g_cv_work.wait(lk, [] {
                return g_worker_shutdown || g_open.step == OpenStep::queued ||
                       g_open.step == OpenStep::discard || g_work < g_tail;
            });
            if (g_open.step == OpenStep::discard) {
                zfn_session *abandoned = g_open.session;
                const int paired = g_open.spec.paired;
                lk.unlock();
                discard_open_worker(abandoned, paired);
                continue;
            }
            if (g_worker_shutdown) return nullptr;
            if (g_open.step == OpenStep::queued) {
                g_open.step = OpenStep::connecting;
                const auto spec = g_open.spec;
                lk.unlock();
                connect_worker(spec);
                continue;
            }
            idx = g_work;
            job = g_jobs[idx % kFlights];
            g_worker_busy = true;
        }

        uint32_t out_ngen = 0;
        double dsp_ms = 0.0;

        /* HTP needs only the folded input. The real image, linear HVX
         * input and command lifetime always depend on the full fence. */
        const bool early = job.fold_fence && job.sr_ticket;
        bool fence_ok = wait_input(early ? job.fold_fence : job.gpu_fence);
        if (!fence_ok) g_session_faulted.store(true, std::memory_order_release);
        if (job.sr_ticket) jsr_pair_complete(job.sr_ticket, fence_ok, job.period_ns);
        if (early && !wait_input(job.gpu_fence)) {
            g_session_faulted.store(true, std::memory_order_release);
            fence_ok = false;
        }
        if (fence_ok && job.do_gen && g_sess && !g_session_faulted.load(std::memory_order_acquire)) {
            const double t0 = now_ms();
            int rc = ZFN_INVALID;
            bool allowed;
            {
                std::lock_guard<std::mutex> lock(g_dsp);
                allowed = dsp_available_locked();
                if (allowed) rc = zfn_generate(g_sess, &job.pair);
            }
            dsp_ms = allowed ? now_ms() - t0 : 0.0;
            if (!allowed) {
                out_ngen = 0;
            } else if (rc == ZFN_OK) {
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
        const int err = pthread_create(&g_worker, nullptr, worker_loop, nullptr);
        if (err) {
            NLOG("worker thread unavailable (%s)", strerror(err));
            close(g_answer_fd);
            g_answer_fd = -1;
            return false;
        }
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
        for (int i = 0; i < kMaxPending; ++i) {
            if (g_real[i].img) {
                vkp_effects_forget_image(g_real[i].img);
                if (g_nvk.DestroyImage) g_nvk.DestroyImage(g_dev, g_real[i].img, nullptr);
            }
            if (g_real[i].mem && g_nvk.FreeMemory) g_nvk.FreeMemory(g_dev, g_real[i].mem, nullptr);
        }
    }
    for (auto &slot : g_linear) slot = {};
    for (auto &slot : g_real) slot = {};
}

// Queue submission is serialized by DroidDeck on the compositor thread.
// A failed wait means either device loss (DD owns recovery) or a quarantined
// queue. Neither case permits recycling a DMA-BUF or opening a replacement.
bool wait_for_gpu() {
    if (!g_wait_failed && !vkp_completion_unknown() && vkp_framegen_wait_idle()) return true;
    g_wait_failed = true;
    g_session_faulted.store(true, std::memory_order_release);
    return false;
}

bool close_session(bool settle_gpu) {
    cancel_open();
    if (g_started) g_session_state = FGE_NEURON_UNAVAILABLE;
    drain_worker_and_clear_queue();
    if (g_sess && settle_gpu && !wait_for_gpu()) return false;
    if (vkp_completion_unknown()) return false;
    destroy_vulkan_resources(!g_device_abandoned.load(std::memory_order_acquire));
    if (g_sess) {
        std::lock_guard<std::mutex> lock(g_dsp);
        const int rc = zfn_close(g_sess);
        g_sess = nullptr;
        g_hvx_exclusive = false;
        NLOG("session closed (%ux%u, rc=%d)", g_sess_w, g_sess_h, rc);
    }
    g_sess_w = g_sess_h = 0;
    g_sess_mode = 0;
    g_session_faulted.store(false, std::memory_order_release);
    g_in_seq = 0;
    g_pair_seq = 0;
    g_stat_pairs = 0;
    g_stat_ms_sum = 0.0;
    g_stat_ms_max = 0.0;
    return true;
}

bool init_linear_slot_ownership() {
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
        ok = g_nvk.QueueSubmit(g_queue, 1, &si, fence) == VK_SUCCESS;
        if (ok) {
            const VkResult waited = g_nvk.WaitForFences(g_dev, 1, &fence, VK_TRUE, 1000000000ULL);
            // A timeout leaves the command buffer pending. Keep its pool,
            // fence and imports alive on the same terminal path as DD.
            if (waited != VK_SUCCESS && !wait_for_gpu()) return false;
            ok = (waited == VK_SUCCESS || waited == VK_TIMEOUT);
        }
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

    for (int i = 0; i < kMaxPending; ++i) {
        if (g_nvk.CreateImage(g_dev, &ici, nullptr, &g_real[i].img) != VK_SUCCESS) {
            g_real[i].img = VK_NULL_HANDLE;
            return false;
        }
        VkMemoryRequirements mr{};
        g_nvk.GetImageMemoryRequirements(g_dev, g_real[i].img, &mr);
        uint32_t idx = find_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (idx == UINT32_MAX) idx = find_mem_type(mr.memoryTypeBits, 0);
        if (idx == UINT32_MAX) return false;
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = idx;
        if (g_nvk.AllocateMemory(g_dev, &mai, nullptr, &g_real[i].mem) != VK_SUCCESS) {
            g_real[i].mem = VK_NULL_HANDLE;
            return false;
        }
        if (g_nvk.BindImageMemory(g_dev, g_real[i].img, g_real[i].mem, 0) != VK_SUCCESS) return false;
        g_real[i].defined = false;
    }
    return true;
}

bool open_session(uint32_t w, uint32_t h) {
    if (g_wait_failed || vkp_completion_unknown()) return false;
    const auto spec = wanted_session(w, h);
    const auto &[width, height, mode, corner, workers, paired] = spec;

    if (g_sess) {
        if (spec == g_last_spec && !g_session_faulted.load(std::memory_order_acquire)) return true;
        if (!close_session(true)) return false;
    }

    if (!((width == 1280 && height == 720) || (width == 1920 && height == 1080))) {
        cancel_open();
        g_session_state = FGE_NEURON_UNSUPPORTED;
        if (g_unsupported_w != w || g_unsupported_h != h) {
            g_unsupported_w = w;
            g_unsupported_h = h;
            NLOG("geometry %ux%u unsupported (Neuron+ supports 1280x720 and 1920x1080); passing through real frames",
                 w, h);
        }
        return false;
    }
    g_unsupported_w = g_unsupported_h = 0;

    std::unique_lock<std::mutex> lk(g_mu);
    if (g_open.step != OpenStep::idle && g_open.spec != spec) {
        cancel_open_locked();
        g_session_state = FGE_NEURON_OPENING;
        return false;
    }
    if (g_open.step == OpenStep::idle) {
        const double now = now_ms();
        if (spec == g_last_spec && g_last_try_ms > 0.0 && (now - g_last_try_ms) < kRetryMs) {
            g_session_state = FGE_NEURON_UNAVAILABLE;
            return false;
        }
        g_last_try_ms = now;
        g_last_spec = spec;
        g_open.spec = spec;
        g_open.step = OpenStep::queued;
        g_session_state = FGE_NEURON_OPENING;
        g_cv_work.notify_one();
        return false;
    }
    if (g_open.step != OpenStep::done) {
        // The same geometry can become valid again before cancellation
        // finishes. Keep reporting startup until a fresh offer arrives.
        if (g_open.cancel || g_open.step == OpenStep::discard)
            g_session_state = FGE_NEURON_OPENING;
        return false;
    }
    const PendingOpen result = g_open;
    g_open = {};
    g_cv_work.notify_one();
    lk.unlock();
    if (result.rc != ZFN_OK || !result.session) {
        g_last_try_ms = now_ms();
        g_session_state = FGE_NEURON_UNAVAILABLE;
        if (!g_connect_fail_logged) {
            g_connect_fail_logged = 1;
            NLOG("connection failed (%ux%u mode=%d, rc=%d err=%d), passing through real frames",
                 w, h, mode, result.rc, result.err);
        }
        return false;
    }
    g_sess = result.session;
    g_sess_w = w;
    g_sess_h = h;
    g_sess_mode = mode;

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
            g_linear[i].img = VK_NULL_HANDLE;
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
        VkMemoryDedicatedAllocateInfo dedicated{};
        dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
        dedicated.image = g_linear[i].img;

        VkImportMemoryFdInfoKHR imp{};
        imp.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
        imp.pNext = &dedicated;
        imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        imp.fd = dma_fd; // SCM_RIGHTS already returned our own close-on-exec descriptor.

        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.pNext = &imp;
        mai.allocationSize = alloc_sz;
        mai.memoryTypeIndex = mtype;

        if (g_nvk.AllocateMemory(g_dev, &mai, nullptr, &g_linear[i].mem) != VK_SUCCESS) {
            g_linear[i].mem = VK_NULL_HANDLE;
            close(dma_fd);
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
        // The only possible submission here completed in init_linear_slot_ownership
        // or hit the terminal wait failure. Do not wait on unrelated GPU work.
        if (!g_wait_failed) close_session(false);
        return false;
    }

    g_connect_fail_logged = 0;
    g_session_state = FGE_NEURON_READY;
    snprintf(g_build_info, sizeof(g_build_info),
             "ZeroFG Neuron+ HVX (%ux%u mode %d, %dw c%d)", w, h, mode, workers, corner);
    NLOG("ready: %ux%u mode=%d workers=%d corner=%d VTCM=%s (9 linear DMA-BUF slots, async queued)",
         w, h, mode, workers, corner, paired ? "pair" : "session");
    return true;
}

VkImageMemoryBarrier linear_owner_barrier(VkImage img, bool take, VkAccessFlags access) {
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
    return b;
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
    if (g_hvx_exclusive || !dsp_available_locked()) {
        g_dsp.unlock();
        return 0;
    }
    return 1;
}
void fge_dsp_retire(int fd) {
    // The service completes its current graph, sees EOF on the next
    // receive, frees the context and closes. Keep the read side open.
    shutdown(fd, SHUT_WR);
    g_retiring_htp = fd;
    NLOG("HTP worker has an unconfirmed reply, deferring DSP work");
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
    if (g_wait_failed || vkp_completion_unknown()) return;
    g_inst = inst;
    g_pd = pd;
    g_dev = dev;
    g_queue = queue;
    g_qfam = qfam;
    g_nvk = {};
    g_memprops = {};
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
            NLOAD(BeginCommandBuffer);
            NLOAD(EndCommandBuffer);
            NLOAD(QueueSubmit);
#undef NLOAD
        }
    }
    if (g_nvk.GetPhysicalDeviceMemoryProperties && pd)
        g_nvk.GetPhysicalDeviceMemoryProperties(pd, &g_memprops);
    g_ready = dev && pd && queue && g_memprops.memoryTypeCount &&
              g_nvk.CreateImage && g_nvk.DestroyImage && g_nvk.GetImageMemoryRequirements &&
              g_nvk.AllocateMemory && g_nvk.FreeMemory && g_nvk.BindImageMemory &&
              g_nvk.CmdCopyImage && g_nvk.CmdPipelineBarrier && g_nvk.WaitForFences &&
              g_nvk.CreateCommandPool && g_nvk.DestroyCommandPool && g_nvk.AllocateCommandBuffers &&
              g_nvk.BeginCommandBuffer && g_nvk.EndCommandBuffer && g_nvk.QueueSubmit &&
              g_nvk.CreateFence && g_nvk.DestroyFence;
    if (!g_ready) snprintf(g_caps_reason, sizeof(g_caps_reason), "missing Vulkan queue, memory or commands");
    g_caps_ok = g_ready && probe_linear_import_support();
}

void fge_neuron_device_lost(void) {
    g_device_abandoned.store(true, std::memory_order_release);
    g_wait_failed = !close_session(false);
    g_started = false;
    g_session_state = FGE_NEURON_STOPPED;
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
    if (!g_caps_ok || !g_ready || g_wait_failed || vkp_completion_unknown()) return 0;
    if (!ensure_worker()) return 0;
    g_started = true;
    g_session_state = FGE_NEURON_OPENING;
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
    g_session_state = FGE_NEURON_STOPPED;
    g_want_w = g_want_h = 0;
    g_want_fmt = VK_FORMAT_UNDEFINED;
}

int fge_neuron_session_state(void) {
    const int state = g_session_state.load(std::memory_order_relaxed);
    if (state == FGE_NEURON_READY && g_session_faulted.load(std::memory_order_acquire))
        return FGE_NEURON_UNAVAILABLE;
    return state;
}

int fge_neuron_can_pair(void) {
    if (!g_started || g_wait_failed || g_want_fmt != VK_FORMAT_R8G8B8A8_UNORM ||
        g_session_faulted.load(std::memory_order_acquire)) return 0;
    const auto spec = wanted_session(g_want_w, g_want_h);
    if (!spec.paired) return 0;
    if (g_sess) return spec == g_last_spec;
    std::lock_guard<std::mutex> lk(g_mu);
    return g_open.step == OpenStep::done && g_open.session && g_open.rc == ZFN_OK &&
           g_open.spec == spec;
}

int fge_neuron_active(void) { return g_started ? 1 : 0; }
int fge_neuron_unavailable(void) { return 0; } /* Never permanently locks out; retries daemon / new sizes */

void fge_neuron_configure(uint32_t multiplier, float refresh_hz) {
    g_mult = std::clamp(multiplier, 2u, 4u);
    g_refresh_hz = refresh_hz > 1.0f ? refresh_hz : 120.0f;
}

int fge_neuron_prepare(uint32_t w, uint32_t h, VkFormat fmt) {
    if (!g_started || !g_ready || g_wait_failed || vkp_completion_unknown()) return 0;
    const bool geom_changed = (g_want_w != w || g_want_h != h || g_want_fmt != fmt);
    g_want_w = w;
    g_want_h = h;
    g_want_fmt = fmt;
    if (geom_changed) g_last_try_ms = 0.0;
    if (fmt != VK_FORMAT_R8G8B8A8_UNORM) {
        if (g_sess && !close_session(true)) return 0;
        cancel_open();
        g_session_state = FGE_NEURON_UNSUPPORTED;
        return 1; /* Pass through non-RGBA8 without marking engine permanently failed */
    }
    (void)open_session(w, h);
    return !g_wait_failed;
}

uint32_t fge_neuron_plan(uint32_t capacity, uint64_t) {
    const uint32_t want = g_mult > 1 ? g_mult - 1u : 1u;
    return std::min<uint32_t>({want, capacity, static_cast<uint32_t>(ZFN_OUTPUTS)});
}

const char *fge_neuron_build_info(void) { return g_build_info; }

int fge_neuron_queues(void) {
    return (g_started && !g_wait_failed && vkp_queue_supported()) ? 1 : 0;
}

uint32_t fge_neuron_frame(VkCommandBuffer cmd, VkImage source, uint32_t planned,
                          const VkImage *, const VkImageView *, uint32_t capacity, uint32_t serial) {
    const bool had_previous = g_prev_valid;
    g_prev_valid = false; // Every rejected input breaks the pair, even on a retried serial.
    if (!g_started || !g_ready || g_wait_failed || vkp_completion_unknown() || !vkp_pass_can_queue()) return 0;

    /* Lazy reconnect / live config reload if session is closed, faulted, or mode/corner/workers changed. */
    const bool cfg_changed = g_sess && wanted_session(g_want_w, g_want_h) != g_last_spec;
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
    const uint32_t flight_idx = static_cast<uint32_t>(seq % kMaxPending);
    const int32_t  b_slot = static_cast<int32_t>(g_in_seq);
    const double   now    = now_ms();

    // Both copies read the same source and write disjoint images. Acquire
    // them together and publish both writes before the input fence signals.
    VkMemoryBarrier order{};
    order.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    order.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    order.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;

    const auto &real = g_real[flight_idx];
    const VkImage linear = g_linear[b_slot].img;
    VkImageMemoryBarrier images[2]{};
    auto &tiled = images[0];
    tiled.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    tiled.image = real.img;
    tiled.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    tiled.oldLayout = real.defined ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
    tiled.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    tiled.srcAccessMask = real.defined ? VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT : 0;
    tiled.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    tiled.srcQueueFamilyIndex = tiled.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    images[1] = linear_owner_barrier(linear, true, VK_ACCESS_TRANSFER_WRITE_BIT);
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 1, &order, 0, nullptr, 2, images);

    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {g_sess_w, g_sess_h, 1};
    g_nvk.CmdCopyImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL, real.img, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    g_nvk.CmdCopyImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL, linear, VK_IMAGE_LAYOUT_GENERAL, 1, &region);

    tiled.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    tiled.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    tiled.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
    images[1] = linear_owner_barrier(linear, false, VK_ACCESS_TRANSFER_WRITE_BIT);
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, 2, images);

    /* Submit without waiting and hand the input fence to the Neuron+ worker. */
    VkFence fold = VK_NULL_HANDLE;
    const VkFence fence = vkp_pass_queue_neuron(&fold);
    if (fence == VK_NULL_HANDLE) return 0;

    uint64_t display = 0;
    const uint64_t ticket = jsr_pair_claim(cmd, &display);
    const bool adjacent = (!display && !g_prev_display) ||
                          (display && g_prev_display && display == g_prev_display + 1);
    g_real[flight_idx].defined = true;
    g_in_seq = (g_in_seq + 1) % ZFN_INPUTS;
    const uint64_t b_id = ++g_id_seq;
    const bool consecutive = adjacent && had_previous && (serial == g_last_serial + 1) && ((now - g_last_frame_ms) <= kStaleMs);
    const uint32_t want_gen = std::min<uint32_t>({planned, capacity, static_cast<uint32_t>(ZFN_OUTPUTS)});
    const bool do_gen = consecutive && want_gen >= 1 && (g_prev_slot != b_slot) && (g_prev_id != 0);

    Job job{};
    job.flight_idx = flight_idx;
    job.gpu_fence  = fence;
    job.sr_ticket  = ticket;
    job.period_ns  = static_cast<uint64_t>(1e9 * g_mult / g_refresh_hz);
    job.fold_fence = fold;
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
    if (!images || gn > capacity || gn > ZFN_OUTPUTS || !g_sess ||
        g_session_faulted.load(std::memory_order_acquire)) gn = 0;

    if (gn > 0) {
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {g_sess_w, g_sess_h, 1};

        // The DSP bank and DD's output ring each provide one distinct image
        // per generation. All copies share the same dependency boundaries.
        VkImageMemoryBarrier barriers[2 * ZFN_OUTPUTS]{};
        for (uint32_t g = 0; g < gn; ++g) {
            const VkImage src = g_linear[job.pair.output[g]].img;
            barriers[2 * g] = linear_owner_barrier(src, true, VK_ACCESS_TRANSFER_READ_BIT);
            auto &dst = barriers[2 * g + 1];
            dst.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            dst.image = images[g];
            dst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            dst.oldLayout = dst.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            dst.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            dst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            dst.srcQueueFamilyIndex = dst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        }
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, 2 * gn, barriers);
        for (uint32_t g = 0; g < gn; ++g) {
            const VkImage src = barriers[2 * g].image;
            g_nvk.CmdCopyImage(cmd, src, VK_IMAGE_LAYOUT_GENERAL, images[g], VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            barriers[2 * g] = linear_owner_barrier(src, false, VK_ACCESS_TRANSFER_READ_BIT);
            auto &dst = barriers[2 * g + 1];
            dst.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            dst.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        }
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 0, 0, nullptr, 0, nullptr, 2 * gn, barriers);

        g_stat_pairs++;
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

#ifdef DD_ZERO_PRIVATE
    if (job.do_gen) zero_live_job(g_sess_h, g_sess_mode, job.pair.count, gn, job.dsp_ms);
#endif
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
