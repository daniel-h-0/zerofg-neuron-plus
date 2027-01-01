/*
 * framegen_neuron.cpp — Async queued ZeroFG Neuron+ (Hexagon v73 HVX) frame-generation
 * backend for DroidDeck.
 */
#include "framegen_neuron.h"
#if defined(DD_ZERO_REPLAY) && defined(ZERO_TRACE_PAIR)
extern "C" void zero_replay_neuron(uint64_t ticket, uint64_t a, uint64_t b, unsigned planned,
                                    unsigned generated, double elapsed_ms);
#endif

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
#include <vector>

#include "inline.h"
#include "neuron_fit.h"
#include "zero_transport.h"
#include "neuron_ahb.h"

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
std::atomic<int> g_conf_exchange{0};  // native SR target exchange, 2 reserves a copy control
std::atomic<int> g_conf_blit{0};  // neuron_blit=1: native planes at queued display
std::atomic<int> g_conf_import{neuron_ahb::kAuto};  // neuron_import=auto|dmabuf|ahb
/* Fit stage (neuron_fit.h). Off by default: other sizes pass real frames through, as before. */
std::atomic<int> g_conf_fit{nfit::kOff};         // neuron_fit=off|pad|scale|auto
std::atomic<int> g_conf_fit_canvas{0};           // neuron_fit_canvas=auto|720|1080
std::atomic<int> g_conf_fit_route{1};            // neuron_fit_route=direct|staged (0, 1)
std::atomic<int> g_conf_fit_time{0};             // neuron_fit_time=1: GPU timestamps, see fit_query_ms
std::atomic<int> g_conf_fit_check{0};            // neuron_fit_check=1: CPU checks at startup and after warm-up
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
    /* Plane import without DMA-BUF. Null unless DD enabled the Android extension. */
    PFN_vkEnumerateDeviceExtensionProperties        EnumerateDeviceExtensionProperties = nullptr;
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID GetAndroidHardwareBufferPropertiesANDROID = nullptr;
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
    /* Fit stage only. None of these is part of the g_ready condition: a driver without them
     * keeps the native path and refuses the fit. */
    PFN_vkGetPhysicalDeviceFormatProperties2      GetPhysicalDeviceFormatProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceProperties             GetPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties  GetPhysicalDeviceQueueFamilyProperties = nullptr;
    PFN_vkCmdBlitImage                            CmdBlitImage = nullptr;
    PFN_vkCreateQueryPool                         CreateQueryPool = nullptr;
    PFN_vkDestroyQueryPool                        DestroyQueryPool = nullptr;
    PFN_vkCmdResetQueryPool                       CmdResetQueryPool = nullptr;
    PFN_vkCmdWriteTimestamp                       CmdWriteTimestamp = nullptr;
    PFN_vkGetQueryPoolResults                     GetQueryPoolResults = nullptr;
};

VkPhysicalDevice g_pd     = VK_NULL_HANDLE;
VkDevice         g_dev    = VK_NULL_HANDLE;
VkQueue          g_queue  = VK_NULL_HANDLE;
uint32_t         g_qfam   = 0;
NeuronVk         g_nvk{};
/* How the worker's planes reach Vulkan. Both imports are probed once per device. The session's own
 * choice is part of its spec, so neuron_import applies at the next open. */
bool             g_dmabuf_ok = false;
neuron_ahb::Support g_ahb{};
neuron_ahb::Import  g_import = neuron_ahb::Import::none;  // the open session's
VkPhysicalDeviceMemoryProperties g_memprops{};
bool             g_ready     = false;
bool             g_caps_ok   = false;
bool             g_wait_failed = false; // Preserve imports until DD confirms device loss.
char             g_caps_reason[256] = "device has not been checked";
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
    uint64_t input_start_ns = 0;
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
    uint32_t qslot      = 0;  // fit timestamps: queries 4*qslot .. 4*qslot+3
    int32_t  in_slot    = -1; // the linear plane this job's input was written to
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
#ifdef VKP_NEURON_REAL_SLOTS
static_assert(kMaxPending == VKP_NEURON_REAL_SLOTS);
bool          g_real_renderable = false;  // fixed at session opening
#endif

/* Fit stage. g_sess_w/h is the worker's canvas (what the linear planes hold); g_game_w/h is the
 * game frame's size (source, g_real and DD's ring). They differ only when g_fit.fitted. */
uint32_t      g_game_w = 0, g_game_h = 0;
nfit::Plan    g_fit{};
int           g_fit_route = 0;                      // 0 direct to the linear planes, 1 staged
TiledSlot     g_fit_in[kMaxPending]{};              // staged route: canvas per input flight
TiledSlot     g_fit_out[ZFN_OUTPUTS]{};             // staged route: canvas per generated frame
VkFormatFeatureFlags g_fit_linear_features = 0;    // RGBA8 at DRM_FORMAT_MOD_LINEAR
bool          g_fit_features_known = false;
VkQueryPool   g_fit_qp = VK_NULL_HANDLE;           // neuron_fit_time=1 only
double        g_fit_ts_ns = 0.0;                   // nanoseconds per timestamp tick
uint64_t      g_fit_ts_mask = 0;
// Arm only on a fitted session. One worker consumes fenced inputs in order.
std::atomic<int> g_fit_check_next{0};
constexpr int kLastFitSample = 300;
constexpr bool fit_sample_due(int n) {
    return (n >= 1 && n <= 3) || n == 30 || n == 120 || n == kLastFitSample;
}
uint32_t      g_fit_q_reset = 0;                    // bit q/2: pair q, q+1 has a reset recorded
static_assert(2 * kFlights <= 32, "one bit per timestamp pair");
uint32_t      g_fit_t_in_n = 0, g_fit_t_out_n = 0;
double        g_fit_t_in_sum = 0.0, g_fit_t_in_max = 0.0, g_fit_t_out_sum = 0.0, g_fit_t_out_max = 0.0;

double        g_last_try_ms = 0.0;
uint32_t      g_unsupported_w = 0, g_unsupported_h = 0;
int           g_unsupported_fit = 0;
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
    /* A driver without the modifier extension may not be asked about its tiling. */
    uint32_t n = 0;
    std::vector<VkExtensionProperties> list;
    if (g_nvk.EnumerateDeviceExtensionProperties &&
        g_nvk.EnumerateDeviceExtensionProperties(g_pd, nullptr, &n, nullptr) == VK_SUCCESS && n) {
        list.resize(n);
        if (g_nvk.EnumerateDeviceExtensionProperties(g_pd, nullptr, &n, list.data()) != VK_SUCCESS) n = 0;
        list.resize(n);
    }
    for (const char *name : {"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf",
                             "VK_EXT_image_drm_format_modifier", "VK_EXT_queue_family_foreign"}) {
        if (neuron_ahb::lists(list, name)) continue;
        snprintf(g_caps_reason, sizeof(g_caps_reason), "driver lacks %s", name);
        return false;
    }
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

/* Fit stage: what the driver says RGBA8 can do at DRM_FORMAT_MOD_LINEAR. The direct route blits
 * into the linear planes (BLIT_DST) and, when it resamples, back out of them with a linear filter
 * (BLIT_SRC, SAMPLED_IMAGE_FILTER_LINEAR). The staged route needs none of these: it blits only
 * between optimal-tiling RGBA8 images, whose blit and linear-filter support the Vulkan spec
 * requires, and copies to and from the planes as today. */
void probe_fit_features() {
    g_fit_linear_features = 0;
    g_fit_features_known = false;
    if (!g_nvk.GetPhysicalDeviceFormatProperties2 || !g_pd) return;
    VkDrmFormatModifierPropertiesListEXT list{};
    list.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT;
    VkFormatProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
    props.pNext = &list;
    g_nvk.GetPhysicalDeviceFormatProperties2(g_pd, VK_FORMAT_R8G8B8A8_UNORM, &props);
    VkDrmFormatModifierPropertiesEXT mods[32]{};
    list.drmFormatModifierCount = std::min<uint32_t>(list.drmFormatModifierCount, 32u);
    list.pDrmFormatModifierProperties = mods;
    if (list.drmFormatModifierCount) g_nvk.GetPhysicalDeviceFormatProperties2(g_pd, VK_FORMAT_R8G8B8A8_UNORM, &props);
    for (uint32_t i = 0; i < list.drmFormatModifierCount; ++i) {
        if (mods[i].drmFormatModifier == 0 /* DRM_FORMAT_MOD_LINEAR */) {
            g_fit_linear_features = mods[i].drmFormatModifierTilingFeatures;
            g_fit_features_known = true;
        }
    }
}

/* What blits may do with the planes of this import: the linear modifier's features for a DMA-BUF,
 * RGBA8's optimal-tiling features for an Android image. False when the driver does not say. */
bool plane_features(neuron_ahb::Import import, VkFormatFeatureFlags *out) {
    const bool ahb = import == neuron_ahb::Import::ahb;
    *out = ahb ? g_ahb.features : g_fit_linear_features;
    return ahb ? g_ahb.ok() : g_fit_features_known;
}

/* Null when the plan can run on this device with this route, else the reason it cannot. */
const char *fit_device_refusal(const nfit::Plan &p, int route, neuron_ahb::Import import) {
    if (!p.fitted) return nullptr;
    if (!g_nvk.CmdBlitImage) return "vkCmdBlitImage unavailable";
    if (route == 1) return nullptr;
    VkFormatFeatureFlags f = 0;
    if (!plane_features(import, &f)) return "driver lists no RGBA8 DRM_FORMAT_MOD_LINEAR features";
    if (p.bordered() && !(f & VK_FORMAT_FEATURE_BLIT_DST_BIT))
        return "linear RGBA8 lacks BLIT_DST (try neuron_fit_route=staged)";
    if (p.resample() && (!(f & VK_FORMAT_FEATURE_BLIT_DST_BIT) || !(f & VK_FORMAT_FEATURE_BLIT_SRC_BIT) ||
                         !(f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)))
        return "linear RGBA8 lacks BLIT_SRC/BLIT_DST/linear filter (try neuron_fit_route=staged)";
    return nullptr;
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
/* width x height is the worker's canvas. The game size and the fit settings are part of the
 * spec, so a new game size or a fit change reopens the session. At the two native sizes the fit
 * fields are always zero, so a neuron_fit change never touches a native session. */
struct SessionSpec {
    uint32_t width, height;
    int mode, corner, workers, paired;
    uint32_t game_w = 0, game_h = 0;
    int fit = 0, fit_canvas = 0, fit_route = 0, fit_time = 0, fit_check = 0;
    neuron_ahb::Import import = neuron_ahb::Import::none;
    bool operator==(const SessionSpec &) const = default;
};

nfit::Plan spec_plan(const SessionSpec &s) {
    return nfit::plan(s.game_w, s.game_h, s.fit, s.fit_canvas);
}

SessionSpec wanted_session(uint32_t w, uint32_t h) {
    SessionSpec s{w, h, g_conf_neuron_mode.load(std::memory_order_relaxed),
                  g_conf_neuron_corner.load(std::memory_order_relaxed),
                  g_conf_neuron_workers.load(std::memory_order_relaxed),
                  g_conf_pair.load(std::memory_order_relaxed)};
    s.game_w = w;
    s.game_h = h;
    s.import = neuron_ahb::choose(g_conf_import.load(std::memory_order_relaxed), g_dmabuf_ok, g_ahb.ok());
    s.fit_time = g_conf_fit_time.load(std::memory_order_relaxed);
    if (nfit::native(w, h)) return s;
    s.fit = g_conf_fit.load(std::memory_order_relaxed);
    s.fit_canvas = g_conf_fit_canvas.load(std::memory_order_relaxed);
    s.fit_check = g_conf_fit_check.load(std::memory_order_relaxed);
    s.fit_route = g_conf_fit_route.load(std::memory_order_relaxed);
    const nfit::Plan p = spec_plan(s);
    if (p.ok() && p.fitted && !fit_device_refusal(p, s.fit_route, s.import)) {
        s.width = p.canvas_w;
        s.height = p.canvas_h;
    }
    return s;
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

/* neuron_fit_check=1 (worker thread, after the input fence): read a fitted input plane on the
 * CPU and log whether its border keeps the edge fill. The planes are allocated with
 * CPU_READ_RARELY (zerofg planes.hpp). This is the device's own answer to "did the blit into the
 * linear plane write the right pixels" (report item M4); it reads no game frame out of the
 * process, only counts. g_fit and g_sess do not change while jobs are queued: a session change
 * drains the worker first. */
void fit_cpu_check(int32_t slot, int sample) {
#ifdef __ANDROID__
    if (!g_sess || !g_fit.fitted) return;
    AHardwareBuffer *ahb = zfn_image(g_sess, slot);
    if (!ahb) return;
    AHardwareBuffer_Desc d{};
    AHardwareBuffer_describe(ahb, &d);
    void *ptr = nullptr;
    if (AHardwareBuffer_lock(ahb, AHARDWAREBUFFER_USAGE_CPU_READ_RARELY, -1, nullptr, &ptr) != 0 || !ptr) {
        NLOG("fit check slot %d: CPU lock failed at input %d", slot, sample);
        return;
    }
    const auto *px = static_cast<const uint32_t *>(ptr);
    uint32_t checked = 0;
    const uint32_t bad = nfit::border_mismatches(g_fit, px, d.stride, &checked);
    uint32_t nonzero = 0, opaque = 0;
    for (uint32_t y = g_fit.pic.y; y < g_fit.pic.y + g_fit.pic.h; ++y)
        for (uint32_t x = g_fit.pic.x; x < g_fit.pic.x + g_fit.pic.w; ++x) {
            const uint32_t rgba = px[size_t(y) * d.stride + x];
            nonzero += (rgba & 0xFFFFFFu) != 0;
            opaque += (rgba >> 24) == 255;
        }
    AHardwareBuffer_unlock(ahb, nullptr);
    NLOG("fit check slot %d: %ux%u stride %u, border %u px, %u break the edge fill; picture %u of %u px non-black; "
         "input %d, opaque %u", slot, d.width, d.height, d.stride, checked, bad, nonzero,
         g_fit.pic.w * g_fit.pic.h, sample, opaque);
#else
    (void)sample;
    (void)slot;
#endif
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
        const int sample = g_fit_check_next.load(std::memory_order_relaxed);
        if (job.input_start_ns) jsr_feedback_ready(job.input_start_ns, fence_ok ? now_ns() : 0);
        if (sample && fence_ok && job.in_slot >= 0) {
            g_fit_check_next.store(sample == kLastFitSample ? 0 : sample + 1, std::memory_order_relaxed);
            if (fit_sample_due(sample)) fit_cpu_check(job.in_slot, sample);
        }
        if (fence_ok && job.do_gen && g_sess && !g_session_faulted.load(std::memory_order_acquire)) {
            if (!job.sr_ticket && g_conf_pair.load(std::memory_order_relaxed))
                jsr_before_generation(job.period_ns);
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
        // Fit stage images never reach DD, so DD has no view of them to forget.
        auto drop = [](TiledSlot &s) {
            if (s.img && g_nvk.DestroyImage) g_nvk.DestroyImage(g_dev, s.img, nullptr);
            if (s.mem && g_nvk.FreeMemory) g_nvk.FreeMemory(g_dev, s.mem, nullptr);
        };
        for (auto &s : g_fit_in) drop(s);
        for (auto &s : g_fit_out) drop(s);
        if (g_fit_qp && g_nvk.DestroyQueryPool) g_nvk.DestroyQueryPool(g_dev, g_fit_qp, nullptr);
    }
    for (auto &slot : g_linear) slot = {};
    for (auto &slot : g_real) slot = {};
#ifdef VKP_NEURON_REAL_SLOTS
    g_real_renderable = false;
#endif
    for (auto &slot : g_fit_in) slot = {};
    for (auto &slot : g_fit_out) slot = {};
    g_fit_qp = VK_NULL_HANDLE;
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
    g_game_w = g_game_h = 0;
    g_fit = {};
    g_fit_route = 0;
    g_fit_t_in_n = g_fit_t_out_n = 0;
    g_fit_t_in_sum = g_fit_t_in_max = g_fit_t_out_sum = g_fit_t_out_max = 0.0;
    g_sess_mode = 0;
    g_session_faulted.store(false, std::memory_order_release);
    g_in_seq = 0;
    g_pair_seq = 0;
    g_stat_pairs = 0;
    g_stat_ms_sum = 0.0;
    g_stat_ms_max = 0.0;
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

/* Session setup only: record one command buffer, submit it and wait for it. */
template<class Record>
bool run_setup(Record &&record) {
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
        record(cmd);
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

/* All nine planes between the worker and this queue. discard: first use, contents undefined. */
void record_plane_owner(VkCommandBuffer cmd, bool take, bool discard, VkAccessFlags access) {
    VkImageMemoryBarrier b[ZFN_SLOTS]{};
    for (int i = 0; i < ZFN_SLOTS; ++i) {
        b[i] = linear_owner_barrier(g_linear[i].img, take, access);
        if (discard) b[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, ZFN_SLOTS, b);
}

bool init_linear_slot_ownership() {
    return run_setup([](VkCommandBuffer cmd) {
        constexpr VkAccessFlags access = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        record_plane_owner(cmd, true, true, access);
        record_plane_owner(cmd, false, false, access);
    });
}

/* An Android image does not state its pitch or tiling. Before the first frame, have the GPU move
 * test windows between the planes and read them back from the allocation the NPU maps. */
bool prove_ahb_rows(uint32_t w, uint32_t h) {
    const size_t bytes = size_t(w) * h * 4;
    struct Fds {
        int fd[ZFN_SLOTS];
        Fds() { std::fill(std::begin(fd), std::end(fd), -1); }
        ~Fds() { for (int f : fd) if (f >= 0) close(f); }
    } planes;
    for (int i = 0; i < ZFN_SLOTS; ++i) {
        planes.fd[i] = extract_ahb_dmabuf_fd(zfn_image(g_sess, i), static_cast<off_t>(bytes),
                                             static_cast<off_t>(bytes + size_t(w) * 4 * 128), nullptr);
        neuron_ahb::Rows rows(planes.fd[i], bytes, true);
        if (!neuron_ahb::paint(rows.data(), w, h, i, ZFN_SLOTS) || !rows.done()) {
            NLOG("slot %d: cannot map the Android plane to check its layout", i);
            return false;
        }
    }
    const bool copied = run_setup([w, h](VkCommandBuffer cmd) {
        VkImageCopy r[neuron_ahb::windows];
        const uint32_t n = neuron_ahb::window_copies(w, h, r);
        constexpr VkAccessFlags access = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        record_plane_owner(cmd, true, false, access);
        for (int i = 0; i < ZFN_SLOTS; ++i)
            g_nvk.CmdCopyImage(cmd, g_linear[i].img, VK_IMAGE_LAYOUT_GENERAL, g_linear[(i + 1) % ZFN_SLOTS].img,
                               VK_IMAGE_LAYOUT_GENERAL, n, r);
        record_plane_owner(cmd, false, false, access);
    });
    if (!copied) {
        NLOG("Android plane layout check was not submitted");
        return false;
    }
    for (int i = 0; i < ZFN_SLOTS; ++i) {
        neuron_ahb::Rows rows(planes.fd[i], bytes, false);
        if (!rows.data()) {
            NLOG("slot %d: cannot map the Android plane to check its layout", i);
            return false;
        }
        const uint32_t bad = neuron_ahb::check(rows.data(), w, h, i, ZFN_SLOTS);
        if (!bad) continue;
        // This is how the driver stores these images. Another attempt cannot differ.
        NLOG("slot %d: the driver does not store Android planes as tight rows (%u test pixels wrong)", i, bad);
        g_ahb.refusal = "driver does not store these planes as the tight rows the NPU reads";
        g_caps_ok = g_dmabuf_ok;
        if (!g_caps_ok) snprintf(g_caps_reason, sizeof(g_caps_reason), "Android hardware buffers: %s", g_ahb.refusal);
        return false;
    }
    return true;
}

/* Optimal-tiling images the backend owns: the real frames, which DroidDeck also samples (extra), and the
 * canvases of the staged fit route. */
bool create_canvases(TiledSlot *slots, int n, uint32_t w, uint32_t h, VkImageUsageFlags extra) {
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | extra;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    for (int i = 0; i < n; ++i) {
        if (g_nvk.CreateImage(g_dev, &ici, nullptr, &slots[i].img) != VK_SUCCESS) {
            slots[i].img = VK_NULL_HANDLE;
            return false;
        }
        VkMemoryRequirements mr{};
        g_nvk.GetImageMemoryRequirements(g_dev, slots[i].img, &mr);
        uint32_t idx = find_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (idx == UINT32_MAX) idx = find_mem_type(mr.memoryTypeBits, 0);
        if (idx == UINT32_MAX) return false;
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = idx;
        if (g_nvk.AllocateMemory(g_dev, &mai, nullptr, &slots[i].mem) != VK_SUCCESS) {
            slots[i].mem = VK_NULL_HANDLE;
            return false;
        }
        if (g_nvk.BindImageMemory(g_dev, slots[i].img, slots[i].mem, 0) != VK_SUCCESS) return false;
        slots[i].defined = false;
    }
    return true;
}

/* neuron_fit_time=1: four timestamps per flight (input begin/end, output begin/end). Without
 * timestamp support on DD's queue family the session runs untimed. */
void create_fit_queries() {
    if (!g_nvk.CreateQueryPool || !g_nvk.CmdResetQueryPool || !g_nvk.CmdWriteTimestamp ||
        !g_nvk.GetQueryPoolResults || !g_nvk.GetPhysicalDeviceProperties ||
        !g_nvk.GetPhysicalDeviceQueueFamilyProperties) {
        NLOG("fit timing unavailable: timestamp entrypoints missing");
        return;
    }
    VkPhysicalDeviceProperties pp{};
    g_nvk.GetPhysicalDeviceProperties(g_pd, &pp);
    uint32_t nq = 0;
    g_nvk.GetPhysicalDeviceQueueFamilyProperties(g_pd, &nq, nullptr);
    VkQueueFamilyProperties qf[16]{};
    nq = std::min<uint32_t>(nq, 16u);
    g_nvk.GetPhysicalDeviceQueueFamilyProperties(g_pd, &nq, qf);
    const uint32_t bits = g_qfam < nq ? qf[g_qfam].timestampValidBits : 0;
    if (!bits || pp.limits.timestampPeriod <= 0.0f) {
        NLOG("fit timing unavailable: queue family %u has no timestamps", g_qfam);
        return;
    }
    VkQueryPoolCreateInfo qi{};
    qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = 4 * kFlights;
    if (g_nvk.CreateQueryPool(g_dev, &qi, nullptr, &g_fit_qp) != VK_SUCCESS) {
        g_fit_qp = VK_NULL_HANDLE;
        return;
    }
    g_fit_q_reset = 0;
    g_fit_ts_ns = pp.limits.timestampPeriod;
    g_fit_ts_mask = bits >= 64 ? ~0ULL : ((1ULL << bits) - 1);
}

/* Milliseconds between queries first and first+1, or a negative value when either is not yet
 * available. A slot's values come only from its last write: the next reset of that slot is
 * recorded kFlights jobs later, after this read. */
double fit_query_ms(uint32_t first) {
    uint64_t v[4]{};
    // A query that was never reset may not be read (VUID-vkGetQueryPoolResults-None-09401).
    if (!g_fit_qp || !(g_fit_q_reset & (1u << (first / 2)))) return -1.0;
    if (g_nvk.GetQueryPoolResults(g_dev, g_fit_qp, first, 2, sizeof(v), v, 2 * sizeof(uint64_t),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) != VK_SUCCESS || !v[1] || !v[3])
        return -1.0;
    return static_cast<double>((v[2] - v[0]) & g_fit_ts_mask) * g_fit_ts_ns * 1e-6;
}

void fit_stamp(VkCommandBuffer cmd, uint32_t query, bool begin) {
    if (!g_fit_qp) return;
    if (begin) {
        g_nvk.CmdResetQueryPool(cmd, g_fit_qp, query, 2);
        g_fit_q_reset |= 1u << (query / 2);
    }
    g_nvk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, g_fit_qp, query + (begin ? 0 : 1));
}

VkImageBlit to_blit(const nfit::Region &r) {
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[0] = {r.sx0, r.sy0, 0};
    b.srcOffsets[1] = {r.sx1, r.sy1, 1};
    b.dstOffsets[0] = {r.dx0, r.dy0, 0};
    b.dstOffsets[1] = {r.dx1, r.dy1, 1};
    return b;
}

VkImageCopy to_copy(const nfit::Region &r) {
    VkImageCopy c{};
    c.srcSubresource = c.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.srcOffset = {r.sx0, r.sy0, 0};
    c.dstOffset = {r.dx0, r.dy0, 0};
    c.extent = {static_cast<uint32_t>(r.sx1 - r.sx0), static_cast<uint32_t>(r.sy1 - r.sy0), 1};
    return c;
}

/* The picture and its edge fill, from the game frame onto a canvas (the linear plane on the
 * direct route, a staging canvas on the staged one). Both images are in GENERAL layout and
 * ready for transfer; every region reads the source and writes disjoint canvas pixels, so no
 * barrier is needed between them. */
void record_fit_picture(VkCommandBuffer cmd, VkImage source, VkImage canvas) {
    const nfit::Region pic = g_fit.picture_in();
    if (g_fit.resample()) {
        const VkImageBlit b = to_blit(pic);
        g_nvk.CmdBlitImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL, canvas, VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                           VK_FILTER_LINEAR);
    } else {
        const VkImageCopy c = to_copy(pic);
        g_nvk.CmdCopyImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL, canvas, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    }
    nfit::Region bars[8];
    const int n = g_fit.border(bars);
    VkImageBlit b[8];
    for (int i = 0; i < n; ++i) b[i] = to_blit(bars[i]);
    if (n) g_nvk.CmdBlitImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL, canvas, VK_IMAGE_LAYOUT_GENERAL,
                              static_cast<uint32_t>(n), b, VK_FILTER_NEAREST);
}

/* The picture rectangle of a generated canvas back onto a frame of the game's size: a copy when
 * the fit did not resample, otherwise a bilinear blit, the exact inverse of picture_in. */
void record_fit_back(VkCommandBuffer cmd, VkImage canvas, VkImage frame) {
    const nfit::Region back = g_fit.picture_out();
    if (g_fit.resample()) {
        const VkImageBlit b = to_blit(back);
        g_nvk.CmdBlitImage(cmd, canvas, VK_IMAGE_LAYOUT_GENERAL, frame, VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                           VK_FILTER_LINEAR);
    } else {
        const VkImageCopy c = to_copy(back);
        g_nvk.CmdCopyImage(cmd, canvas, VK_IMAGE_LAYOUT_GENERAL, frame, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    }
}

/* A staging canvas is overwritten whole on every use (picture plus border, or a full-canvas
 * copy), so it is always taken from UNDEFINED: nothing to track across a refused submission.
 * The barrier's stages still order the write after the previous use's read. */
VkImageMemoryBarrier staging_barrier(VkImage img, bool discard, VkAccessFlags src, VkAccessFlags dst) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.image = img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcAccessMask = discard ? 0 : src;
    b.dstAccessMask = dst;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    return b;
}

bool open_session(uint32_t w, uint32_t h) {
    if (g_wait_failed || vkp_completion_unknown()) return false;
    const auto spec = wanted_session(w, h);
    const uint32_t width = spec.width, height = spec.height;
    const int mode = spec.mode, corner = spec.corner, workers = spec.workers, paired = spec.paired;

    if (g_sess) {
        if (spec == g_last_spec && !g_session_faulted.load(std::memory_order_acquire)) return true;
        if (!close_session(true)) return false;
    }

    if (spec.import == neuron_ahb::Import::none) {
        cancel_open();
        g_session_state = FGE_NEURON_UNAVAILABLE;
        if (!g_connect_fail_logged) {
            g_connect_fail_logged = 1;
            NLOG("no plane import for neuron_import=%s (DMA-BUF %s; Android buffers: %s), passing through real frames",
                 neuron_ahb::choice_name(g_conf_import.load(std::memory_order_relaxed)),
                 g_dmabuf_ok ? "available" : "unavailable", g_ahb.ok() ? "available" : g_ahb.refusal);
        }
        return false;
    }

    /* width x height is the canvas: the game size at the native sizes, the fitted canvas when
     * neuron_fit places this size, else the game size again, which the gate refuses as before. */
    if (!nfit::native(width, height)) {
        cancel_open();
        g_session_state = FGE_NEURON_UNSUPPORTED;
        // Once per size, and again when the fit settings change at the same size.
        const int fit_key = spec.fit | (spec.fit_canvas << 4) | (spec.fit_route << 16);
        if (g_unsupported_w != w || g_unsupported_h != h || g_unsupported_fit != fit_key) {
            g_unsupported_w = w;
            g_unsupported_h = h;
            g_unsupported_fit = fit_key;
            NLOG("geometry %ux%u unsupported (Neuron+ supports 1280x720 and 1920x1080); passing through real frames",
                 w, h);
            if (spec.fit != nfit::kOff) {
                const nfit::Plan p = spec_plan(spec);
                const char *why = p.ok() ? fit_device_refusal(p, spec.fit_route, spec.import) : nfit::refusal_name(p.refusal);
                NLOG("fit refused for %ux%u (neuron_fit=%s canvas=%d route=%s): %s", w, h,
                     nfit::mode_name(spec.fit), spec.fit_canvas, spec.fit_route ? "staged" : "direct",
                     why ? why : "unknown");
            }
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
    /* The worker's planes have the canvas size; g_real and DD's ring keep the game size. At the
     * native sizes the plan is the identity, so width == w and height == h as before. */
    g_fit = spec_plan(spec);
    g_fit_route = spec.fit_route;
    g_game_w = w;
    g_game_h = h;
    g_sess_w = width;
    g_sess_h = height;
    g_sess_mode = mode;
    g_import = spec.import;
    const bool ahb_import = g_import == neuron_ahb::Import::ahb;

    const uint32_t row_bytes = width * 4u;
    const off_t min_bytes = static_cast<off_t>(row_bytes) * static_cast<off_t>(height);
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
    ici.extent = {width, height, 1};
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
        if (ahb_import) {
            const char *why = neuron_ahb::import_image(g_nvk, g_dev, g_memprops, ahb, width, height,
                                                       g_linear[i].img, g_linear[i].mem);
            if (why) NLOG("slot %d: Android hardware buffer import failed (%s)", i, why);
            ok = !why;
            continue;
        }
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
    if (ok && ahb_import) ok = prove_ahb_rows(width, height);
    VkImageUsageFlags real_usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
#ifdef VKP_NEURON_REAL_SLOTS
    /* Match FX_TARGET_USAGE on request. Existing sessions cannot gain
     * colour attachment support on a settings reload. */
    g_real_renderable = nfit::native(w, h) && w == width && h == height && !g_fit.fitted && !g_fit_route &&
                        g_conf_exchange.load(std::memory_order_relaxed);
    if (g_real_renderable) real_usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
#endif
    if (ok) ok = create_canvases(g_real, kMaxPending, w, h, real_usage);
    if (ok && g_fit.fitted && g_fit_route == 1)
        ok = create_canvases(g_fit_in, kMaxPending, width, height, 0) &&
             create_canvases(g_fit_out, ZFN_OUTPUTS, width, height, 0);
    if (ok && spec.fit_time) create_fit_queries();

    if (!ok) {
        NLOG("Vulkan %s import failed for %ux%u; closing session", ahb_import ? "Android plane" : "linear DMA-BUF", w, h);
        // Every submission made here completed in run_setup
        // or hit the terminal wait failure. Do not wait on unrelated GPU work.
        if (!g_wait_failed) close_session(false);
        return false;
    }

    g_connect_fail_logged = 0;
    g_session_state = FGE_NEURON_READY;
    snprintf(g_build_info, sizeof(g_build_info),
             "ZeroFG Neuron+ HVX (%ux%u mode %d, %dw c%d)", w, h, mode, workers, corner);
    if (ahb_import)
        NLOG("ready: %ux%u mode=%d workers=%d corner=%d VTCM=%s (9 Android hardware buffer slots, async queued)",
             width, height, mode, workers, corner, paired ? "pair" : "session");
    else
        NLOG("ready: %ux%u mode=%d workers=%d corner=%d VTCM=%s (9 linear DMA-BUF slots, async queued)",
             width, height, mode, workers, corner, paired ? "pair" : "session");
    g_fit_check_next.store(g_fit.fitted && spec.fit_check ? 1 : 0, std::memory_order_relaxed);
    if (g_fit.fitted)
        NLOG("fit active: game %ux%u -> canvas %ux%u, neuron_fit=%s (%s), rect %u,%u %ux%u, scale %.4f x %.4f, "
             "border %s, route %s, GPU resize only (generation stays on the NPU)",
             w, h, width, height, nfit::mode_name(spec.fit), nfit::mode_name(g_fit.method),
             g_fit.pic.x, g_fit.pic.y, g_fit.pic.w, g_fit.pic.h, g_fit.sx(), g_fit.sy(),
             g_fit.bordered() ? "edge" : "none", g_fit_route ? "staged" : "direct");
    return true;
}

}  // namespace

extern "C" {

void fge_neuron_poll_conf(void) {
    const uint64_t now = now_ns();
    if (g_conf_last_poll_ns && (now - g_conf_last_poll_ns) < 250000000ULL) return;
    g_conf_last_poll_ns = now;

    struct stat st{};
    const bool present = stat(kConfPath, &st) == 0;
    if (!present && !g_conf_present) return;
    if (present && g_conf_present && st.st_mtime == g_conf_mtime &&
        st.st_mtim.tv_nsec == g_conf_nsec && st.st_size == g_conf_size) return;

    // A removed file puts every setting back to its default.
    FILE *f = present ? fopen(kConfPath, "r") : nullptr;
    if (present && !f) return;

    int mode = FGE_FG_UI;
    int force_mult = 0;
    int n_mode = 70;
    int n_corner = 1;
    int n_workers = 4;
    int htp = 0, blit = 0, exchange = 0, import = neuron_ahb::kAuto;
    int fit = nfit::kOff, fit_canvas = 0, fit_route = 1, fit_time = 0, fit_check = 0;

    char line[384];
    while (f && fgets(line, sizeof(line), f)) {
        trim_line(line);
        if (line[0] == '\0' || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line;
        const char *v = eq + 1;
        if (strcmp(k, "grid") == 0) {
            htp = strcmp(v, "npu") == 0;
        } else if (strcmp(k, "fg") == 0) {
            if (strcmp(v, "neuron") == 0) mode = FGE_FG_NEURON;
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
        } else if (strcmp(k, "neuron_exchange") == 0) {
            exchange = !strcmp(v, "1") ? 1 : !strcmp(v, "ready") ? 2 : 0;
        } else if (strcmp(k, "neuron_blit") == 0) {
            blit = strcmp(v, "1") == 0;
        } else if (strcmp(k, "neuron_import") == 0) {
            import = neuron_ahb::parse_choice(v);
        } else if (strcmp(k, "neuron_fit") == 0) {
            fit = nfit::parse_mode(v);
        } else if (strcmp(k, "neuron_fit_canvas") == 0) {
            fit_canvas = nfit::parse_canvas(v);
        } else if (strcmp(k, "neuron_fit_route") == 0) {
            fit_route = strcmp(v, "direct") == 0 ? 0 : 1;
        } else if (strcmp(k, "neuron_fit_time") == 0) {
            fit_time = strcmp(v, "1") == 0 ? 1 : 0;
        } else if (strcmp(k, "neuron_fit_check") == 0) {
            fit_check = strcmp(v, "1") == 0 ? 1 : 0;
        }
    }
    if (f) fclose(f);

    const int prev_fit = g_conf_fit.exchange(fit, std::memory_order_relaxed);
    const int prev_fit_canvas = g_conf_fit_canvas.exchange(fit_canvas, std::memory_order_relaxed);
    const int prev_fit_route = g_conf_fit_route.exchange(fit_route, std::memory_order_relaxed);
    const int prev_fit_time = g_conf_fit_time.exchange(fit_time, std::memory_order_relaxed);
    const int prev_fit_check = g_conf_fit_check.exchange(fit_check, std::memory_order_relaxed);
    if (prev_fit != fit || prev_fit_canvas != fit_canvas || prev_fit_route != fit_route || prev_fit_time != fit_time ||
        prev_fit_check != fit_check)
        NLOG("config reload: neuron_fit=%s canvas=%s route=%s time=%d check=%d", nfit::mode_name(fit),
             fit_canvas ? (fit_canvas == 720 ? "720" : "1080") : "auto", fit_route ? "staged" : "direct", fit_time,
             fit_check);

    g_conf_pair.store(htp && mode == FGE_FG_NEURON, std::memory_order_relaxed);
    g_conf_blit.store(blit && mode == FGE_FG_NEURON, std::memory_order_relaxed);
    if (g_conf_import.exchange(import, std::memory_order_relaxed) != import) {
        g_connect_fail_logged = 0;
        NLOG("config reload: neuron_import=%s", neuron_ahb::choice_name(import));
    }
    g_conf_exchange.store(mode == FGE_FG_NEURON ? exchange : 0, std::memory_order_relaxed);
    const int prev_mode = g_conf_mode.exchange(mode, std::memory_order_relaxed);
    const int prev_mult = g_conf_force_mult.exchange(force_mult, std::memory_order_relaxed);
    g_conf_neuron_mode.store(n_mode, std::memory_order_relaxed);
    g_conf_neuron_corner.store(n_corner, std::memory_order_relaxed);
    g_conf_neuron_workers.store(n_workers, std::memory_order_relaxed);

    g_conf_present = present;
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
        g_nvk.EnumerateDeviceExtensionProperties =
            reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
                gipa(inst, "vkEnumerateDeviceExtensionProperties"));
        g_nvk.GetPhysicalDeviceFormatProperties2 =
            reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(
                gipa(inst, "vkGetPhysicalDeviceFormatProperties2"));
        g_nvk.GetPhysicalDeviceProperties =
            reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
        g_nvk.GetPhysicalDeviceQueueFamilyProperties =
            reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
                gipa(inst, "vkGetPhysicalDeviceQueueFamilyProperties"));
        auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(inst, "vkGetDeviceProcAddr"));
        if (gdpa && dev) {
#define NLOAD(n) g_nvk.n = reinterpret_cast<PFN_vk##n>(gdpa(dev, "vk" #n))
            NLOAD(CreateImage);
            NLOAD(DestroyImage);
            NLOAD(GetImageMemoryRequirements);
            NLOAD(GetImageSubresourceLayout);
            NLOAD(GetMemoryFdPropertiesKHR);
            NLOAD(GetAndroidHardwareBufferPropertiesANDROID);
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
            NLOAD(CmdBlitImage);
            NLOAD(CreateQueryPool);
            NLOAD(DestroyQueryPool);
            NLOAD(CmdResetQueryPool);
            NLOAD(CmdWriteTimestamp);
            NLOAD(GetQueryPoolResults);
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
    g_ahb = {};
    g_fit_linear_features = 0;
    g_fit_features_known = false;
    g_dmabuf_ok = g_ready && probe_linear_import_support();
    if (g_ready) {
        g_ahb = neuron_ahb::probe(pd, {g_nvk.EnumerateDeviceExtensionProperties,
                                       g_nvk.GetPhysicalDeviceImageFormatProperties2,
                                       g_nvk.GetPhysicalDeviceFormatProperties2,
                                       g_nvk.GetAndroidHardwareBufferPropertiesANDROID});
        NLOG("plane import: DMA-BUF %s; Android buffers %s%s", g_caps_reason,
             g_ahb.ok() ? "available" : "unavailable: ", g_ahb.ok() ? "" : g_ahb.refusal);
    }
    g_caps_ok = g_dmabuf_ok || g_ahb.ok();
    if (!g_dmabuf_ok && g_ahb.ok()) {
        snprintf(g_caps_reason, sizeof(g_caps_reason), "available: native Android hardware buffers");
    } else if (g_ready && !g_caps_ok) {
        char dmabuf[sizeof(g_caps_reason)];
        memcpy(dmabuf, g_caps_reason, sizeof(dmabuf));
        snprintf(g_caps_reason, sizeof(g_caps_reason), "DMA-BUF: %.100s; Android hardware buffers: %.100s",
                 dmabuf, g_ahb.refusal);
    }
    if (g_dmabuf_ok) probe_fit_features();
    if (g_caps_ok) {
        VkFormatFeatureFlags f = 0;
        const bool known = plane_features(neuron_ahb::choose(neuron_ahb::kAuto, g_dmabuf_ok, g_ahb.ok()), &f);
        NLOG("fit: linear RGBA8 features %s0x%x (blit src %d, blit dst %d, linear filter %d), vkCmdBlitImage %s",
             known ? "" : "not listed, ", static_cast<unsigned>(f),
             !!(f & VK_FORMAT_FEATURE_BLIT_SRC_BIT), !!(f & VK_FORMAT_FEATURE_BLIT_DST_BIT),
             !!(f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT), g_nvk.CmdBlitImage ? "loaded" : "missing");
    }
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
    g_dmabuf_ok = false;
    g_ahb = {};
    g_dev = VK_NULL_HANDLE;
    g_queue = VK_NULL_HANDLE;
    g_pd = VK_NULL_HANDLE;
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

int fge_neuron_accepts_size(uint32_t width, uint32_t height) {
    if (nfit::native(width, height)) return 1;
    const auto spec = wanted_session(width, height);
    return nfit::native(spec.width, spec.height);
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

    /* The normal path copies to two disjoint destinations. On a native
     * exchange, the complete SR target stays in GENERAL for queued
     * display. The separate input for the DSP is still mandatory. */
    auto &real = g_real[flight_idx];
    bool exchange = false;
#ifdef VKP_NEURON_REAL_SLOTS
    const int exchange_mode = g_conf_exchange.load(std::memory_order_relaxed);
    exchange = g_real_renderable && exchange_mode == 1 &&
               vkp_effects_real_prepare(flight_idx, source, real.img, real.mem, g_game_w, g_game_h);
#endif
    VkMemoryBarrier order{};
    order.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    order.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    order.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;

    /* Returning the spare to the renderer can put an attachment write
     * after an older queued read. Order those uses on the same queue. */
    VkPipelineStageFlags dst = VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (exchange) {
        order.srcAccessMask |= VK_ACCESS_MEMORY_READ_BIT;
        order.dstAccessMask |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dst |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    }
    const VkImage linear = g_linear[b_slot].img;
    VkImageMemoryBarrier images[2] = {
        staging_barrier(real.img, !real.defined, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT),
        linear_owner_barrier(linear, true, VK_ACCESS_TRANSFER_WRITE_BIT)};
    const uint32_t first = exchange ? 1 : 0;
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, dst,
                             0, 1, &order, 0, nullptr, 2 - first, images + first);

    const uint32_t qslot = static_cast<uint32_t>(seq % kFlights);
    fit_stamp(cmd, 4 * qslot, true);
    if (!exchange) {
        VkImageCopy whole{};
        whole.srcSubresource = whole.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        whole.extent = {g_game_w, g_game_h, 1};
        g_nvk.CmdCopyImage(cmd, source, VK_IMAGE_LAYOUT_GENERAL, real.img, VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
    }
    if (g_fit_route == 0) {
        record_fit_picture(cmd, source, linear);
    } else {
        const VkImage stage = g_fit_in[flight_idx].img;
        VkImageMemoryBarrier b = staging_barrier(stage, true, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &b);
        record_fit_picture(cmd, source, stage);
        b = staging_barrier(stage, false, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &b);
        VkImageCopy canvas{};
        canvas.srcSubresource = canvas.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        canvas.extent = {g_sess_w, g_sess_h, 1};
        g_nvk.CmdCopyImage(cmd, stage, VK_IMAGE_LAYOUT_GENERAL, linear, VK_IMAGE_LAYOUT_GENERAL, 1, &canvas);
    }
    fit_stamp(cmd, 4 * qslot, false);

    images[0] = staging_barrier(real.img, false, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT);
    images[1] = linear_owner_barrier(linear, false, VK_ACCESS_TRANSFER_WRITE_BIT);
    g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, 2 - first, images + first);

    /* Submit without waiting and hand the input fence to the Neuron+ worker. */
    VkFence fold = VK_NULL_HANDLE;
    const bool feedback = g_mult == 3 && jsr_feedback_arm(cmd);
    const VkFence fence = vkp_pass_queue_neuron(&fold);
    if (fence == VK_NULL_HANDLE) return 0;

    uint64_t display = 0;
    const uint64_t ticket = jsr_pair_claim(cmd, &display);
    const bool adjacent = (!display && !g_prev_display) ||
                          (display && g_prev_display && display == g_prev_display + 1);
    g_real[flight_idx].defined = true;
#ifdef VKP_NEURON_REAL_SLOTS
    if (exchange) vkp_effects_real_commit(flight_idx, &real.img, &real.mem);
#endif
    g_in_seq = (g_in_seq + 1) % ZFN_INPUTS;
    const uint64_t b_id = ++g_id_seq;
    const bool consecutive = adjacent && had_previous && (serial == g_last_serial + 1) && ((now - g_last_frame_ms) <= kStaleMs);
    const uint32_t want_gen = std::min<uint32_t>({planned, capacity, static_cast<uint32_t>(ZFN_OUTPUTS)});
    const bool do_gen = consecutive && want_gen >= 1 && (g_prev_slot != b_slot) && (g_prev_id != 0);

    Job job{};
    if (feedback && do_gen && want_gen == 2) job.input_start_ns = now_ns();
    job.flight_idx = flight_idx;
    job.gpu_fence  = fence;
    job.sr_ticket  = ticket;
    job.period_ns  = static_cast<uint64_t>(1e9 * g_mult / g_refresh_hz);
    job.fold_fence = fold;
    job.do_gen     = do_gen;
    job.done       = false;
    job.out_ngen   = 0;
    job.qslot      = qslot;
    job.in_slot    = g_fit.fitted ? b_slot : -1;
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

#ifdef VKP_NEURON_BLIT
// Only native RGBA8 generation can bypass the intermediate output copy.
// A fitted canvas must be cropped or rescaled by the existing fit pass.
// The presenter's display mapping may call for linear filtering.
static bool offer_linear_blits(VkCommandBuffer cmd, const VkImage *images,
                               const Job &job, uint32_t gn) {
    constexpr VkFormatFeatureFlags required =
            VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if (!g_conf_blit.load(std::memory_order_relaxed) || g_fit.fitted || g_fit_route ||
        !g_game_w || !g_game_h || g_game_w != g_sess_w || g_game_h != g_sess_h ||
        g_want_fmt != VK_FORMAT_R8G8B8A8_UNORM || g_fit_qp || !g_nvk.CmdBlitImage) return false;
    VkFormatFeatureFlags features = 0;
    if (!plane_features(g_import, &features) || (features & required) != required) return false;
    VkImage planes[ZFN_OUTPUTS]{};
    for (uint32_t i = 0; i < gn; ++i) planes[i] = g_linear[job.pair.output[i]].img;
    return vkp_pass_neuron_blit(cmd, images, planes, gn, g_game_w, g_game_h);
}
#endif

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
#if defined(DD_ZERO_REPLAY) && defined(ZERO_TRACE_PAIR)
    zero_replay_neuron(job.sr_ticket, job.pair.a_id, job.pair.b_id, job.pair.count, gn, job.dsp_ms);
#endif

    /* neuron_fit_time=1: this job's input stamps completed with its fence; the output pair of
     * this slot is read before its reset is recorded again below. */
    if (g_fit_qp) {
        const double in_ms = fit_query_ms(4 * job.qslot);
        const double out_ms = fit_query_ms(4 * job.qslot + 2);
        if (in_ms >= 0.0) {
            g_fit_t_in_n++;
            g_fit_t_in_sum += in_ms;
            g_fit_t_in_max = std::max(g_fit_t_in_max, in_ms);
        }
        if (out_ms >= 0.0) {
            // A job that generates nothing records no new pair. Count this one once.
            g_fit_q_reset &= ~(1u << (2 * job.qslot + 1));
            g_fit_t_out_n++;
            g_fit_t_out_sum += out_ms;
            g_fit_t_out_max = std::max(g_fit_t_out_max, out_ms);
        }
        if (g_fit_t_in_n >= 120) {
            NLOG("fit timing %ux%u -> %ux%u %s %s: input avg %.3f max %.3f ms (%u), output avg %.3f max %.3f ms (%u)",
                 g_game_w, g_game_h, g_sess_w, g_sess_h, g_fit.fitted ? nfit::mode_name(g_fit.method) : "native",
                 g_fit.fitted ? (g_fit_route ? "staged" : "direct") : "copy",
                 g_fit_t_in_sum / g_fit_t_in_n, g_fit_t_in_max, g_fit_t_in_n,
                 g_fit_t_out_n ? g_fit_t_out_sum / g_fit_t_out_n : 0.0, g_fit_t_out_max, g_fit_t_out_n);
            g_fit_t_in_n = g_fit_t_out_n = 0;
            g_fit_t_in_sum = g_fit_t_in_max = g_fit_t_out_sum = g_fit_t_out_max = 0.0;
        }
    }

#ifdef VKP_NEURON_BLIT
    const bool borrowed = gn && offer_linear_blits(cmd, images, job, gn);
#else
    constexpr bool borrowed = false;
#endif
    if (gn && !borrowed) {
        fit_stamp(cmd, 4 * job.qslot + 2, true);
        const bool staged = g_fit_route == 1;
        // The DSP bank and DD's output ring each provide one distinct image
        // per generation. All copies share the same dependency boundaries.
        VkImageMemoryBarrier barriers[3 * ZFN_OUTPUTS]{};
        uint32_t nb = 0;
        for (uint32_t g = 0; g < gn; ++g) {
            barriers[nb++] = linear_owner_barrier(g_linear[job.pair.output[g]].img, true, VK_ACCESS_TRANSFER_READ_BIT);
            barriers[nb++] = staging_barrier(images[g], false, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                                             VK_ACCESS_TRANSFER_WRITE_BIT);
            if (staged) barriers[nb++] = staging_barrier(g_fit_out[g].img, true, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        }
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, nb, barriers);
        nb = 0;
        if (staged) {
            // The whole generated canvas to a tiled copy, then the picture back from there.
            VkImageCopy canvas{};
            canvas.srcSubresource = canvas.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            canvas.extent = {g_sess_w, g_sess_h, 1};
            for (uint32_t g = 0; g < gn; ++g) {
                const VkImage src = g_linear[job.pair.output[g]].img;
                g_nvk.CmdCopyImage(cmd, src, VK_IMAGE_LAYOUT_GENERAL, g_fit_out[g].img, VK_IMAGE_LAYOUT_GENERAL,
                                   1, &canvas);
                barriers[nb++] = linear_owner_barrier(src, false, VK_ACCESS_TRANSFER_READ_BIT);
                barriers[nb++] = staging_barrier(g_fit_out[g].img, false, VK_ACCESS_TRANSFER_WRITE_BIT,
                                                 VK_ACCESS_TRANSFER_READ_BIT);
            }
            g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                     0, 0, nullptr, 0, nullptr, nb, barriers);
            nb = 0;
        }
        for (uint32_t g = 0; g < gn; ++g) {
            const VkImage src = g_linear[job.pair.output[g]].img;
            record_fit_back(cmd, staged ? g_fit_out[g].img : src, images[g]);
            if (!staged) barriers[nb++] = linear_owner_barrier(src, false, VK_ACCESS_TRANSFER_READ_BIT);
            barriers[nb++] = staging_barrier(images[g], false, VK_ACCESS_TRANSFER_WRITE_BIT,
                                             VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT);
        }
        g_nvk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 0, 0, nullptr, 0, nullptr, nb, barriers);
        fit_stamp(cmd, 4 * job.qslot + 2, false);
    }

    if (gn > 0) {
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
    if (job.do_gen)
        zero_live_job(g_sess_h, g_sess_mode, job.pair.count, gn, job.dsp_ms, g_game_w, g_game_h,
                      g_fit.fitted ? static_cast<unsigned>(g_fit.method) : 0u, g_fit.pic.w, g_fit.pic.h);
#endif
    // The real frame and DD's ring have the game's size; the canvas never leaves this file.
    if (real) *real = g_real[job.flight_idx].img;
    if (w) *w = g_game_w;
    if (h) *h = g_game_h;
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
