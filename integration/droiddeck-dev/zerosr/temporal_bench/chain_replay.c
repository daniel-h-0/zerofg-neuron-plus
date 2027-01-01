// Run the compositor's real effects chain over a stream of frames on the host GPU.
//
//   chain_replay IN.rgba LABELS.txt OUT.rgba [size=1280x720] [out=1920x1080] [pattern=1|5]
//                [drop=N] [ms=33] [loops=N] [passes=1] [stock=N[:PCT]] [recenter=1] [conf key=value ...]
//
// LABELS is render.cpp's: frame, phase, jx, jy. drop=N withholds every Nth frame
// from the chain and repeats the previous picture, as a missed composition does.
// loops=N submits each frame's commands N more times and times the last, so that a phone's
// GPU clock is up; passes=1 also times every render pass. Times on stderr at the end are medians.
// stock=N shows DroidDeck's own filter instead (3 SGSR, 4 FSR 1, 7 NIS, 8 SGSR HQ,
// 9 ZeroSR in the copy made with spatial/into_chain.py) at a sharpness of PCT.
// knots=FILE supplies one frame of spatial HTP corrections per input from
// knots_ref.cpp. Replay the one-source delay, skipping the first warmup and
// submitting one extra frame to drain it. For pixel tests only.
// acc_knots=FILE uses the unsharpened stream with RGSS and the accumulator.
// replies=101... supplies one bit per input with either knot stream.
// A zero presents the packet with a stale source ID. The original picture
// must still pass through the compositor without a neural correction.
// features=FILE and acc_features=FILE replay the Lab 13 eight-channel
// Grid Lite worker. These reject its two specialized 1080p sizes.
// residuals=FILE and acc_residuals=FILE take the unfolded R8 residual
// planes of the Lab 13 1.5x and 2x specialists, only at those sizes.
// lead=N labels every picture N frames too new, slip=AT:N changes that lag at frame AT.
// evidence=1 reads post-process phase and detail decisions for the sources using it.
// state=FILE writes one record per input, with a state_frame row on stderr.
// Unwritten planes contain zeros. Check the row before interpreting flow.
// log=1 prints the compositor's own log.
// history=FILE saves the RGBA8 history attachment once per voted frame.
// The channels hold luma, two colour differences and curvature. This extra
// readback invalidates the GPU timings. Use a fresh path for each replay.
// Anything else is written to compositor.conf as it stands. One line a frame goes
// to stdout: frame, phase, verify verdict, frames locked so far, GPU microseconds, and
// once the accumulator runs the detector's rotation, the vote and the vote's share.
#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE
#ifdef DD_ZERO_DRIVER
#define VK_NO_PROTOTYPES
#endif
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "zsr_npu_proto.h"
#define JSR_CONF_PATH "compositor.conf"
#define JSR_SHM_DEFAULT "ledger.bin"
static _Atomic uint64_t sim_ns = 1000000000ull;
#ifdef DD_ZERO_REPLAY
static int live_rate;
#endif
static int sim_clock(clockid_t id, struct timespec *ts) {
#ifdef DD_ZERO_REPLAY
    if (live_rate) return clock_gettime(id, ts);
#endif
    if (id != CLOCK_MONOTONIC) return clock_gettime(id, ts);
    const uint64_t ns = sim_ns; *ts = (struct timespec){ns / 1000000000, ns % 1000000000}; return 0;
}
#define clock_gettime sim_clock
#include "effects_chain.c"
#ifdef __ANDROID__
int droiddeck_vsync_wake(void) { return 0; }   // the app defines it next to its Java side
#endif
#undef clock_gettime

#ifdef DD_ZERO_DRIVER
// Keep every dispatch, including timestamps and teardown, on the exact
// loader used by the Android GPU check. It supplies the effects' g_vk.
#define REPLAY_INSTANCE(X) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetDeviceProcAddr) X(CreateDevice) X(DestroyInstance)
#define REPLAY_DEVICE(X) X(GetDeviceQueue) X(CreateCommandPool) X(AllocateCommandBuffers) \
    X(CreateFence) X(CreateQueryPool) X(ResetCommandBuffer) X(BeginCommandBuffer) \
    X(CmdCopyBufferToImage) X(CmdResetQueryPool) X(CmdWriteTimestamp) X(CmdCopyImageToBuffer) \
    X(CmdPipelineBarrier) X(EndCommandBuffer) X(ResetFences) X(QueueSubmit) X(WaitForFences) \
    X(QueueWaitIdle) X(GetQueryPoolResults) X(DeviceWaitIdle) X(UnmapMemory) X(DestroyBuffer) \
    X(FreeMemory) X(DestroyQueryPool) X(DestroyFence) X(DestroyCommandPool) X(DestroyDevice)
#define DECLARE(n) static PFN_vk##n vk##n;
DECLARE(GetInstanceProcAddr) REPLAY_INSTANCE(DECLARE) REPLAY_DEVICE(DECLARE)
#undef DECLARE
#else
struct vk_api g_vk;
#endif
static VkInstance replay_instance;
static VkCommandPool replay_pool;
static VkQueue queue; static VkCommandBuffer cmdb; static VkFence fence; static VkQueryPool times; static float tick;
static int quiet = 1, passes, pass_n;
enum { RP_MAX = 40 };
static double pass_us[RP_MAX + 1][512];   /* the last: whole frames */
static int pass_cnt[RP_MAX];
/* The cursor remembers the last vote across repaints and some resets.
 * Observe this recording's bindings instead. Keep other threads out of
 * the trace, including any worker using the same Vulkan dispatch table. */
struct replay_passes { int active, phase, coarse, half, post; };
static _Thread_local struct replay_passes recorded;
static PFN_vkCmdBindPipeline bind_pipeline;
static void VKAPI_CALL observe_pipeline(VkCommandBuffer c, VkPipelineBindPoint point, VkPipeline pipe) {
    if (recorded.active && point == VK_PIPELINE_BIND_POINT_GRAPHICS && pipe) {
        recorded.phase |= pipe == g_acc_prog.pipe[ACC_PHASE];
        recorded.coarse |= pipe == g_acc_prog.pipe[ACC_COARSE];
        recorded.half |= pipe == g_acc_prog.pipe[ACC_HALF];
#ifdef JSR_HAS_POST_MOTION
        recorded.post |= pipe == g_acc_prog.pipe[ACC_POST];
#endif
    }
    bind_pipeline(c, point, pipe);
}
static void state_frame(unsigned row, int frame, int pid, int submitted, int voted, int motion,
                        uint8_t *data, const size_t at[8]) {
    /* A first vote writes half-resolution planes, but has no predecessor
     * to search. Never export an older tile or an untouched mapped byte. */
    if (!motion) memset(data, 0, voted ? at[4] : at[7]);
    fprintf(stderr, "state_frame %u %d %d %d %d %d %d\n",
            row, frame, pid, submitted, voted, motion, motion && recorded.post);
}
static PFN_vkCmdEndRenderPass end_pass;
static void VKAPI_CALL timed_end(VkCommandBuffer c) {
    end_pass(c);
    if (passes && pass_n < RP_MAX) vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, times, 2 + pass_n++);
}
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
/* Failure can be reported from the SR thread while the main thread is
 * recording. Running driver destructors on that thread can mask the
 * actual failure. Only a completed replay can publish a complete trace. */
static _Noreturn void replay_failed(void) {
    fflush(stderr);
    _Exit(1);
}
#define OK(c) do { VkResult r_ = (c); if (r_ != VK_SUCCESS) { fprintf(stderr, "Vulkan %d at line %d\n", r_, __LINE__); replay_failed(); } } while (0)
#define NEED(c) do { if (!(c)) { fprintf(stderr, "failed: %s (line %d)\n", #c, __LINE__); replay_failed(); } } while (0)

void droiddeck_log(const char *tag, const char *fmt, ...) {
    if (quiet) return;
    va_list a; va_start(a, fmt); fprintf(stderr, "[%s] ", tag); vfprintf(stderr, fmt, a); fputc('\n', stderr); va_end(a);
}
int vkp_framegen_wait_idle(void) { OK(vkDeviceWaitIdle(g_dev)); return 1; }
void vkp_queue_settle(void) { OK(vkQueueWaitIdle(queue)); }
int vkp_completion_unknown(void) { return 0; }
uint64_t vkp_queue_mark(void) { return 0; }
void blendp_forget_image(VkImage i) { (void)i; }
const char *vkp_gpu_name(void) { return "host-replay"; }
int vkp_framegen_queues(void) { return 0; }
int vkp_framegen_lsfg_npu(void) { return 0; }
int vkp_pass_can_queue(void) { return 0; }
int fge_neuron_conf_mode(void) { return FGE_FG_OFF; }
int fge_neuron_accepts_size(uint32_t w, uint32_t h) { (void)w; (void)h; return 1; }
int fge_neuron_can_pair(void) { return 0; }
#ifdef DD_ZERO_REPLAY
#include "live_replay.h"
int fge_dsp_begin(void) { return live_worker != NULL; }
#else
int fge_dsp_begin(void) { return 0; }
#endif
void fge_dsp_retire(int fd) { (void)fd; }
void fge_dsp_end(void) {}
int vkp_pass_wait_source(VkCommandBuffer c, VkSemaphore s, uint64_t v, uint64_t *r) { (void)c; (void)s; (void)v; (void)r; return 0; }
VkFence vkp_pass_fold_now(VkCommandBuffer c, void (*m)(VkCommandBuffer)) { (void)c; (void)m; return VK_NULL_HANDLE; }
VkCommandBuffer vkp_pass_fold(VkCommandBuffer c) { return c; }

static void start(void) {
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_2};
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    VkInstance inst;
#ifdef DD_ZERO_DRIVER
    const char *profile = getenv("ZPROFILE"), *lib = getenv("ZLIBRARY"), *hooks = getenv("ZHOOKS");
    NEED(!!profile == !!lib && !!lib == !!hooks);
    NEED(!vk_loader_open(profile, lib, hooks));
    vkGetInstanceProcAddr = vk_loader_gipa();
    OK(g_vk.CreateInstance(&ici, NULL, &inst));
#define LOAD(n) NEED((vk##n = (PFN_vk##n)vkGetInstanceProcAddr(inst, "vk" #n)));
    REPLAY_INSTANCE(LOAD)
#undef LOAD
#else
    OK(vkCreateInstance(&ici, NULL, &inst));
#endif
    uint32_t n = 8; VkPhysicalDevice all[8]; vkEnumeratePhysicalDevices(inst, &n, all); NEED(n);
    VkPhysicalDevice pd = all[0]; VkPhysicalDeviceProperties p;
    for (uint32_t i = 0; i < n; i++) { vkGetPhysicalDeviceProperties(all[i], &p); if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) pd = all[i]; }
    vkGetPhysicalDeviceProperties(pd, &p); tick = p.limits.timestampPeriod;
#ifdef DD_ZERO_DRIVER
    VkPhysicalDeviceDriverProperties driver = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver};
    PFN_vkGetPhysicalDeviceProperties2 properties = (PFN_vkGetPhysicalDeviceProperties2)
        vkGetInstanceProcAddr(inst, "vkGetPhysicalDeviceProperties2");
    NEED(properties);
    properties(pd, &props);
    fprintf(stderr, "driver %u %s %s gpu %s\n", driver.driverID, driver.driverName, driver.driverInfo, p.deviceName);
    NEED(!profile || driver.driverID == VK_DRIVER_ID_MESA_TURNIP);
#endif
    uint32_t qn = 8, qf = 0; VkQueueFamilyProperties qp[8]; vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qp);
    while (qf < qn && (qp[qf].queueFlags & 3) != 3) qf++;
    NEED(qf < qn && qp[qf].timestampValidBits && tick > 0);
    float prio = 1; VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio};
    VkPhysicalDeviceFeatures feats = {.shaderStorageImageExtendedFormats = VK_TRUE};
    VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &feats};
#if defined(DD_ZERO_REPLAY) && defined(ZSR_KNOT_BUFFER)
    const char *const shared[] = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
        VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME};
    if (live_import) {
        dci.enabledExtensionCount = sizeof(shared) / sizeof(*shared);
        dci.ppEnabledExtensionNames = shared;
    }
#endif
#if defined(DD_ZERO_REPLAY) && defined(VKP_KNOT_TIMELINE)
    VkPhysicalDeviceVulkan12Features v12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .timelineSemaphore = VK_TRUE};
    if (live_overlap) dci.pNext = &v12;
#endif
    VkDevice dev; OK(vkCreateDevice(pd, &dci, NULL, &dev));
#ifdef DD_ZERO_DRIVER
#define LOAD(n) NEED((vk##n = (PFN_vk##n)vkGetDeviceProcAddr(dev, "vk" #n)));
    REPLAY_DEVICE(LOAD)
#undef LOAD
#endif
    vkGetDeviceQueue(dev, qf, 0, &queue);
    VkCommandPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = qf};
    VkCommandPool pool; OK(vkCreateCommandPool(dev, &ci, NULL, &pool));
    replay_instance = inst;
    replay_pool = pool;
    VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .commandBufferCount = 1}; OK(vkAllocateCommandBuffers(dev, &ai, &cmdb));
    VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; OK(vkCreateFence(dev, &fi, NULL, &fence));
    VkQueryPoolCreateInfo qi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 + RP_MAX}; OK(vkCreateQueryPool(dev, &qi, NULL, &times));
#define LOAD(n) g_vk.n = (PFN_vk##n)vkGetInstanceProcAddr(inst, "vk" #n);
    VK_GLOBAL_FUNCS(LOAD) VK_INSTANCE_FUNCS(LOAD)
#undef LOAD
#define LOAD(n) g_vk.n = (PFN_vk##n)vkGetDeviceProcAddr(dev, "vk" #n);
    VK_DEVICE_FUNCS(LOAD)
#undef LOAD
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp); vkp_effects_bind_device(dev, pd, &mp);
#if defined(DD_ZERO_REPLAY) && defined(ZSR_KNOT_BUFFER)
    if (live_import) vkp_effects_knot_buffer(qf, (PFN_vkGetPhysicalDeviceExternalBufferProperties)
        vkGetInstanceProcAddr(inst, "vkGetPhysicalDeviceExternalBufferProperties"));
#endif
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .features = feats};
#if defined(DD_ZERO_REPLAY) && defined(VKP_KNOT_TIMELINE)
    if (live_overlap) {
        f2.pNext = &v12;
        live_queue.pool = pool;
        vkp_effects_knot_queue(&live_queue);
    }
#endif
    vkp_effects_device_features(&f2);
}

enum packet_layout { KNOTS, FEATURES, RESIDUALS };

#ifdef ZSR_FEATURES
/* The CPU worker cannot open a DSP session in this program. Wait for it
 * to release the input, then publish a precomputed answer using the exact
 * source ID and timestamp of the frame it belongs to. */
static void replay_predictions(FILE *answers, int w, int h, int ow, int oh, enum packet_layout layout, int matched) {
    const int side = jsr_npu_want_side(w,h,ow,oh);
    NEED(g_npu_thr_alive && g_npu_delay.pending.source);
    size_t bytes = 0;
    if (layout != KNOTS) {
        NEED(layout == FEATURES ? side == ZSR_FEATURES : (side == 3 || side == 4));
        bytes = zsr_raw_bytes(w,h,ow,oh);
    }
#ifdef ZSR_KNOTS
    else {
        NEED(side == ZSR_KNOTS);
        bytes = zsr_result_bytes(w,h,ow,oh,1);
    }
#endif
    pthread_mutex_lock(&g_npu_mu);
    while (g_npu_req_pending) pthread_cond_wait(&g_npu_done_cv, &g_npu_mu);
    g_npu_out_ready_idx = 1 - g_npu_out_ready_idx;
    uint8_t *dest = g_npu_out_ptr[g_npu_out_ready_idx];
    NEED(dest && bytes && fread(dest, 1, bytes, answers) == bytes);
    g_npu_out_iw = w; g_npu_out_ih = h;
    g_npu_out_ow = ow; g_npu_out_oh = oh;
    g_npu_out_side = side;
    // Leave the timestamp and shape correct. A wrong ID alone must
    // prevent this packet from being applied to the pending picture.
    g_npu_out_source = g_npu_delay.pending.source - !matched;
    g_npu_out_ns = g_npu_delay.pending.time;
    g_npu_out_valid = 1;
    pthread_mutex_unlock(&g_npu_mu);
}
#endif

static void release_mapped_buffer(VkBuffer buffer, VkDeviceMemory memory) {
    vkUnmapMemory(g_dev, memory);
    vkDestroyBuffer(g_dev, buffer, NULL);
    vkFreeMemory(g_dev, memory, NULL);
}
static void *replay_download(VkDeviceSize bytes, VkBuffer *buf, VkDeviceMemory *mem);
static float half(uint16_t v) { const int e = v >> 10 & 31, m = v & 1023; const float x = e ? ldexpf(1.0f + m / 1024.0f, e - 15) : ldexpf(m / 1024.0f, -14); return v >> 15 ? -x : x; }
int main(int argc, char **argv) {
    NEED(argc >= 4);
    int w = 1280, h = 720, ow = 1920, oh = 1080, pattern = 1, drop = 0, ms = 33, loops = 0, lead = 0, slip = 0, then = 0;
    FILE *answers = NULL, *history = NULL;
    const char *replies = NULL;
    uint64_t matched = 0;
    int acc_answers = 0, stock = 0;
    enum packet_layout layout = KNOTS;
    int evidence = 0;
    FILE *fstate = NULL;   /* state=FILE: what the accumulator believes: per frame the tiles' motion as smoothed, searched, picked and solved, then per 2 x 2 source pixels its motion, box and accumulated luma */
    FILE *fi = fopen(argv[1], "rb"), *fl = fopen(argv[2], "r"), *fo = fopen(argv[3], "wb"), *fc = fopen(JSR_CONF_PATH, "w"); NEED(fi && fl && fo && fc);
    /* The sharpness all scores of this bench were taken at. The app's default is 0.20 since 2026-12-22. */
    fputs("enable=1\nmode=1\ntemporal=1\ngrid=lite\ngrid_strength=1.0\nsharp=0.40\nshm=ledger.bin\n", fc);
#if ZERO_POST_MOTION
    /* Trial default for comparison builds. The last explicit key wins. */
    fputs("post_motion=1\n", fc);
#endif
    for (int i = 4; i < argc; i++) {
        if (sscanf(argv[i], "size=%dx%d", &w, &h) == 2 || sscanf(argv[i], "out=%dx%d", &ow, &oh) == 2 || sscanf(argv[i], "pattern=%d", &pattern) == 1 ||
            sscanf(argv[i], "drop=%d", &drop) == 1 || sscanf(argv[i], "ms=%d", &ms) == 1 ||
            sscanf(argv[i], "loops=%d", &loops) == 1 || sscanf(argv[i], "lead=%d", &lead) == 1 || sscanf(argv[i], "slip=%d:%d", &slip, &then) == 2 || sscanf(argv[i], "passes=%d", &passes) == 1) continue;
        if (!strcmp(argv[i], "evidence=1")) { evidence = 1; continue; }
        if (!strcmp(argv[i], "log=1")) { quiet = 0; continue; }
        if (!strncmp(argv[i], "replies=", 8)) {
            NEED(!replies);
            replies = argv[i] + 8;
            NEED(*replies && !replies[strspn(replies, "01")]);
            continue;
        }
        const char *key = argv[i];
        int accumulated = !strncmp(key, "acc_", 4);
        if (accumulated) key += 4;
        if (!strncmp(key, "knots=", 6) || !strncmp(key, "features=", 9) || !strncmp(key, "residuals=", 10)) {
            layout = !strncmp(key, "features=", 9) ? FEATURES :
                     !strncmp(key, "residuals=", 10) ? RESIDUALS : KNOTS;
#ifndef ZSR_FEATURES
            NEED(0 && "no worker replay available");
#elif !defined(ZSR_KNOTS)
            NEED(layout != KNOTS && "knots unsupported by this build");
#endif
            acc_answers = accumulated;
            NEED(!answers && (answers = fopen(strchr(key, '=') + 1, "rb")));
            continue;
        }
        int own, pct = 75;
        if (sscanf(argv[i], "stock=%d:%d", &own, &pct) >= 1) {
            stock = 1;
            vkp_effects_set_scaling(own);
            // An unpatched chain silently turns an unknown filter into a plain blit.
            NEED(g_set.scaling == own && pct >= 0 && pct <= 100);
            vkp_effects_set_upscale_sharpness(pct);
            fputs("mode=0\n", fc);
            continue;
        }
        if (!strncmp(argv[i], "state=", 6)) { NEED(fstate = fopen(argv[i] + 6, "wb")); continue; }
        if (!strncmp(argv[i], "history=", 8)) {
            NEED(!history && (history = fopen(argv[i] + 8, "wbx")));
            continue;
        }
        if (!strncmp(argv[i], "recenter=", 9))
            NEED(!strcmp(argv[i], "recenter=0") || !strcmp(argv[i], "recenter=1"));
        if (!strncmp(argv[i], "post_motion=", 12))
            NEED(!strcmp(argv[i], "post_motion=0") || !strcmp(argv[i], "post_motion=1"));
        fprintf(fc, "%s\n", argv[i]);
    }
    NEED(!evidence || (!answers && !loops && !drop));
#ifndef JSR_HAS_POST_EVIDENCE
    NEED(!evidence);
#endif
    NEED(!history || (pattern == 1 && !stock && !drop && !loops && !passes && (!answers || acc_answers)));
    NEED(!replies || (answers && layout == KNOTS));
    if (answers) {
        NEED(!drop && !lead && !slip && !loops && !fstate && !passes && ms > 0 && ms < 100);
        NEED(!stock && (!acc_answers || pattern == 1));
#ifdef ZSR_FEATURES
        const unsigned side = zsr_side(w,h,ow,oh);
        if (layout == FEATURES) NEED(side == ZSR_FEATURES);
        if (layout == RESIDUALS) NEED(side == 3 || side == 4);
#endif
        fprintf(fc, "mode=1\ngrid=npu\nnpu_knots=%d\ntemporal=%d\nnpu_sync=0\n", layout == KNOTS, acc_answers);
    }
#ifdef DD_ZERO_REPLAY
    NEED(!answers && !lead && !slip && !drop && !fstate && !history);
    live_open(loops);
#endif
    fclose(fc); start();
    bind_pipeline = g_vk.CmdBindPipeline; g_vk.CmdBindPipeline = observe_pipeline;
    end_pass = g_vk.CmdEndRenderPass; g_vk.CmdEndRenderPass = timed_end;
    g_jsr_last_poll_ns = 0; g_jsr_conf_size = -1; vkp_effects_sync();
#ifdef DD_ZERO_REPLAY
    if (live_indexed && live_worker)
        NEED(g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_jsr_cfg.npu_knots && (!!g_jsr_cfg.temporal == !!live_cycle));
    /* A simulated indexed run may also test the spatial GPU or the
     * actual NPU resize path. Without a worker fge_dsp_begin refuses
     * the lease. Preserve the ordinary one-frame delay when eligible. */
    const int simulated = live_cycle && !live_worker && !live_rate;
    const int resize_npu = simulated && g_jsr_cfg.grid_mode == JSR_GRID_NPU;
    if (live_cycle) {
        NEED(pattern == 1 && (simulated || g_jsr_cfg.temporal));
        NEED(live_worker || g_jsr_cfg.grid_mode == JSR_GRID_ANY ||
             (resize_npu && g_jsr_cfg.npu_knots && !g_jsr_cfg.npu_sync));
    }
#endif
    VkBuffer ub, rb; VkDeviceMemory um, rm; size_t in = (size_t)w * h * 4, out = (size_t)ow * oh * 4;
    VkBuffer hb = VK_NULL_HANDLE;
    VkDeviceMemory hm = VK_NULL_HANDLE;
    uint8_t *saved = history ? replay_download(out, &hb, &hm) : NULL;
    uint8_t *up = host_buffer(in, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &ub, &um), *down = replay_download(out, &rb, &rm);
    struct jsr_img scene;
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
#ifdef DD_ZERO_REPLAY
    live_inputs(w, h, usage);
    if (live_cycle) {
        const struct jsr_img *last = &live_scenes[live_count-1];
        const off_t expected = live_offsets[live_count-1] + (off_t)4 * last->w * last->h * live_cycle;
        NEED(!fseeko(fi, 0, SEEK_END) && ftello(fi) == expected);
    }
    if (!live_count)
#endif
    { NEED(jsr_img_create(&scene, w, h, FX_FORMAT, usage) == 0); }
    VkBuffer vb; VkDeviceMemory vm; uint16_t *vote = (uint16_t *)host_buffer(evidence ? 40 : 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &vb, &vm);
    const int hw = (w + 1) / 2, hh = (h + 1) / 2, tw = (hw + 7) / 8, th = (hh + 7) / 8; const size_t tl = (size_t)tw * th * 8, at[8] = {0, tl, 2 * tl, 3 * tl, 4 * tl, 4 * tl + (size_t)hw * hh * 4, 4 * tl + (size_t)hw * hh * 8, 4 * tl + (size_t)hw * hh * 12};
    VkBuffer sb; VkDeviceMemory sm; uint8_t *believe = host_buffer(at[7], VK_BUFFER_USAGE_TRANSFER_DST_BIT, &sb, &sm);
    static struct jitter_shm_state s; int f, pid; float jx, jy; int cnt = 0, n = 0;
    int sent = 0, drain = 0, owner = 0, owner_pid = 0;
    unsigned state_row = 0;
    while (!drain) {
        int fields = fscanf(fl, "%d %d %f %f", &f, &pid, &jx, &jy);
        if (fields != 4) {
            if (!answers) break;
            NEED(sent && fields == EOF && !ferror(fl) && getc(fi) == EOF && !ferror(fi));
            drain = 1;
            /* Repeat the pixels but advance the ledger from the last input.
             * f and pid currently describe the previous output. */
            f = owner + 1;
            if (acc_answers) {
                pid = (owner_pid + 1) & 3;
                const int8_t *st = jsr_phase_step((uint32_t)pattern, (uint32_t)pid);
                jx = st[0] / 16.0f; jy = st[1] / 16.0f;
            }
#ifdef DD_ZERO_REPLAY
        } else {
            NEED(f == sent);
            if (live_count) {
                int slot = live_indexed ? pid : f % live_count;
                NEED(slot >= 0 && slot < live_count);
                scene = live_scenes[slot];
                w = scene.w; h = scene.h;
                in = (size_t)w * h * 4;
                if (live_indexed) {
                    off_t offset = live_offsets[slot];
                    if (live_cycle) {
                        // In an indexed label the second column selects the
                        // size. The four offsets still follow the source ID.
                        pid = f & 3;
                        const int8_t *xy = jsr_phase_step(1, (uint32_t)pid);
                        NEED((!live_rate && !jx && !jy) ||
                             (g_jsr_cfg.temporal && jx == xy[0] / 16.f && jy == xy[1] / 16.f));
                        offset += (off_t)in * (f % live_cycle);
                    }
                    NEED(!fseeko(fi, offset, SEEK_SET));
                }
            }
            ++sent;
            size_t bytes = fread(up, 1, in, fi);
            if (!bytes && feof(fi) && !ferror(fi)) {
                NEED(!live_indexed && (!live_count || !(f % live_count)));
                rewind(fi);   // cycle a short set of complete input frames
                bytes = fread(up, 1, in, fi);
            }
            NEED(bytes == in);
#else
        } else if (fread(up, 1, in, fi) != in) {
            NEED(!answers);
            break;
#endif
        }
#ifdef ZSR_FEATURES
        if (answers && sent) {
            NEED(!replies || replies[sent-1]);
            int hit = !replies || replies[sent-1] == '1';
            replay_predictions(answers, w,h,ow,oh,layout,hit);
            matched += hit;
        }
#endif
        sim_ns += (uint64_t)ms * 1000000;
#ifdef DD_ZERO_REPLAY
        live_before(f);
#endif
        if (slip && n++ == slip) lead = then;
        if (lead) {    /* the ledger is this many frames ahead of the picture */
            const int8_t *st = jsr_phase_step((uint32_t)pattern, (uint32_t)(pid + lead));
            f += lead; pid = (pid + lead) & 3; jx = st[0] / 16.0f; jy = st[1] / 16.0f;
        }
        s.magic = JITTER_SHM_MAGIC; s.version = JITTER_SHM_VERSION; s.mode = 2; s.pattern = pattern; s.game_pid = 4242; s.target_w = w; s.target_h = h;
        s.flags = JITTER_SHM_FLAG_ACTIVE; s.head_frame_idx = 1000 + f; s.seq_begin += 2; s.seq_end = s.seq_begin;
        s.slots[(1000 + f) % JITTER_SHM_RING] = (struct jitter_shm_slot){1000 + f, sim_ns, pid, 4, (int)lroundf(jx * 16), (int)lroundf(jy * 16), 1, 204};
#ifdef DD_ZERO_REPLAY
        // Match the layer when it omits the shift after a resize. A
        // centred frame advances the counter but supplies no history.
        if (live_cycle && !live_rate && !jx && !jy) {
            s.flags = 0;
            s.target_w = s.target_h = 0;
            s.slots[s.head_frame_idx % JITTER_SHM_RING].applied_passes = 0;
            s.slots[s.head_frame_idx % JITTER_SHM_RING].applied_draws = 0;
        }
#endif
        FILE *fs = fopen("ledger.bin", "r+b"); if (!fs) fs = fopen("ledger.bin", "wb"); NEED(fs && fwrite(&s, 1, sizeof s, fs) == sizeof s); fclose(fs);
        if (drop && f && f % drop == 0) {
            if (fstate) {
                state_frame(state_row++, f, pid, 0, 0, 0, believe, at);
                NEED(fwrite(believe, 1, at[7], fstate) == at[7]);
            }
            NEED(fwrite(down, 1, out, fo) == out);
            continue;
        }
        OK(vkResetCommandBuffer(cmdb, 0)); VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; OK(vkBeginCommandBuffer(cmdb, &bi));
        vkp_effects_input_begin(cmdb, 0);
        const VkCommandBuffer first = cmdb;
        barrier(cmdb, scene.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy a = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {w, h, 1}}; vkCmdCopyBufferToImage(cmdb, ub, scene.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &a);
        pass_n = 0; vkCmdResetQueryPool(cmdb, times, 0, 2 + RP_MAX); vkCmdWriteTimestamp(cmdb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, times, 0);
#ifdef DD_ZERO_REPLAY
        uint64_t record_begin = live_count ? live_ns() : 0;
#endif
        recorded = (struct replay_passes){.active = 1};
        int rw = 0, rh = 0; VkImage res = vkp_effects_run(cmdb, scene.img, w, h, ow, oh, &rw, &rh); NEED(res && rw == ow && rh == oh);
        recorded.active = 0;
#ifdef DD_ZERO_REPLAY
#ifdef VKP_KNOT_TIMELINE
        cmdb = zsr_knot_tail(&live_queue, first);
#endif
        if (resize_npu) {
            NEED(!g_jsr_frames_grid && !g_npu_uploaded);
            fprintf(live_trace, "owner %d %llu %llu\n", f, (unsigned long long)g_npu_source,
                    (unsigned long long)g_npu_delay.display.source);
        }
        if (live_count) fprintf(live_trace, "record %d %d %d %llu\n", f, w, h, (live_ns() - record_begin) / 1000ull);
#endif
        vkCmdWriteTimestamp(cmdb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, times, 1);
        VkBufferImageCopy b = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {ow, oh, 1}}; vkCmdCopyImageToBuffer(cmdb, res, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &b);
        const int voted = recorded.phase && recorded.half && g_acc.state > 0 && g_acc.c.voted;
        const int motion = voted && recorded.coarse && g_acc.c.warm;
        if (voted) {   /* what the accumulator took the label for: see jsr_acc_phase.frag */
            VkImage im = g_acc.i.phase[g_acc.c.bank].img; VkBufferImageCopy v = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {2, 1, 1}};
            barrier(cmdb, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            vkCmdCopyImageToBuffer(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vb, 1, &v);
            barrier(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        }
#ifdef JSR_HAS_POST_EVIDENCE
        const int registered = evidence && motion && recorded.post && g_acc.post && g_acc.c.post_ready;
        if (registered) {
            VkImage im = g_acc.i.reg[g_acc.c.bank].img;
            VkBufferImageCopy v = {.bufferOffset = 16, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                   .imageOffset = {3, 0, 0}, .imageExtent = {1, 3, 1}};
            VkPipelineStageFlags read = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            barrier(cmdb, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    read, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            vkCmdCopyImageToBuffer(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vb, 1, &v);
            barrier(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, read,
                    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        }
#endif
        if (voted && history) {
            // The draw binds main_fb[bank]. Read the new history, not
            // the sampled previous bank or the display attachment.
            VkImage im = g_acc.i.hist[g_acc.c.bank].img;
            barrier(cmdb, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            vkCmdCopyImageToBuffer(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, hb, 1, &b);
            barrier(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        }
        if (voted && fstate) {
            const VkImage im[7] = {g_acc.i.tile[g_acc.c.bank].img, g_acc.i.coarse.img, g_acc.i.pick.img, g_acc.i.fine.img, g_acc.i.flow[g_acc.c.bank].img, g_acc.i.box[g_acc.c.bank].img, g_acc.i.base[g_acc.c.bank].img};
            for (int k = motion ? 0 : 4; k < 7; k++) {
                VkBufferImageCopy v = {.bufferOffset = at[k], .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {k > 3 ? hw : tw, k > 3 ? hh : th, 1}};
                barrier(cmdb, im[k], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                vkCmdCopyImageToBuffer(cmdb, im[k], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sb, 1, &v);
                barrier(cmdb, im[k], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            }
        }
        VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cmdb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL); OK(vkEndCommandBuffer(cmdb));
        VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmdb}; OK(vkResetFences(g_dev, 1, &fence));
#if defined(DD_ZERO_REPLAY) && defined(VKP_KNOT_TIMELINE)
        OK(zsr_knot_submit(queue, &live_queue, &si, fence));
#else
        OK(vkQueueSubmit(queue, 1, &si, fence));
#endif
        vkp_effects_input_submitted(cmdb);
#if defined(DD_ZERO_REPLAY) && defined(VKP_KNOT_TIMELINE)
        if (live_overlap) fprintf(live_trace, "overlap %d %llu %d\n", f, (unsigned long long)live_queue.issued,
                                  live_queue.busy && !g_npu_recorded);
#endif
        OK(vkWaitForFences(g_dev, 1, &fence, VK_TRUE, 5000000000ull)); vkp_effects_input_complete(cmdb);
        cmdb = first;
        for (int l = 0; l < loops; l++) { OK(vkResetFences(g_dev, 1, &fence)); OK(vkQueueSubmit(queue, 1, &si, fence)); OK(vkWaitForFences(g_dev, 1, &fence, VK_TRUE, 5000000000ull)); }
        uint64_t t[2 + RP_MAX]; OK(vkGetQueryPoolResults(g_dev, times, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        if (pass_n && f >= 12) {
            OK(vkGetQueryPoolResults(g_dev, times, 2, pass_n, sizeof t - 16, t + 2, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
            for (int p = 0; p < pass_n; p++) if (pass_cnt[p] < 512) pass_us[p][pass_cnt[p]++] = (t[2 + p] - (p ? t[1 + p] : t[0])) * tick / 1000;
        }
        double us = (t[1] - t[0]) * tick / 1000; if (f >= 8 && cnt < 512) pass_us[RP_MAX][cnt++] = us;
#ifdef JSR_HAS_POST_EVIDENCE
        if (registered) {
            fprintf(stderr, "post_evidence %d", f);
            for (int k = 8; k < 20; ++k) fprintf(stderr, " %.8g", half(vote[k]));
            fputc('\n', stderr);
        }
#endif
        if (voted && history) NEED(fwrite(saved, 1, out, history) == out);
        if (fstate) state_frame(state_row++, f, pid, 1, voted, motion, believe, at);
        if (fstate) fwrite(believe, 1, at[7], fstate);
        if (answers) {
            // Keep stdout in the same order as the written pictures.
            const int current = f, current_pid = pid;
            f = owner; pid = owner_pid;
            owner = current; owner_pid = current_pid;
            if (!sent++) continue;
            NEED(g_jsr_frames_grid == matched);
        }
        int write_frame = 1;
#ifdef DD_ZERO_REPLAY
        write_frame = live_after(f);
#endif
        if (write_frame) NEED(fwrite(down, 1, out, fo) == out);
        printf("%d %d %d %llu %.0f", f, pid, g_verify.verdict, (unsigned long long)g_jsr_frames_locked, us);
        if (voted) printf(" %d %.0f %.2f", g_acc_label[g_acc.c.head].rotation, half(vote[2]), half(vote[3]));
        putchar('\n');
    }
    if (answers) {
        NEED(getc(answers) == EOF && !ferror(answers));
        NEED(!replies || !replies[sent-1]);
        fclose(answers);
        jsr_npu_stop();
        if (replies)
            fprintf(stderr, "Matched %llu of %d knot replies. Timings exclude inference.\n",
                    (unsigned long long)matched, sent-1);
        else
            fprintf(stderr, "Replayed %d aligned %s frames. Timings exclude inference.\n",
                sent-1, layout == FEATURES ? "feature" : layout == RESIDUALS ? "residual" : "knot");
    }
#ifdef DD_ZERO_REPLAY
    live_close();
    NEED(sent && feof(fl) && !ferror(fl) && (live_last < 0 || sent == live_last + 1));
#endif
    fprintf(stderr, "Grid dispatches or matched responses: %llu\n", (unsigned long long)g_jsr_frames_grid);
#ifdef JSR_HAS_POST_MOTION
    if (g_jsr_cfg.post_motion)
        fprintf(stderr, "post_motion=1\npost_motion_sources=%llu\n", (unsigned long long)g_jsr_post_sources);
#elif ZERO_POST_MOTION
#error "The selected compositor has no post_motion support"
#endif
    for (int p = 0; p < RP_MAX && pass_cnt[p]; p++) {
        qsort(pass_us[p], pass_cnt[p], sizeof(double), by_size); fprintf(stderr, "pass %2d: %6.0f us\n", p, pass_us[p][pass_cnt[p] / 2]);
    }
    /* The median: a stream begins with a few frames that are resolved spatially, and a mean would count them. */
    qsort(pass_us[RP_MAX], cnt, sizeof(double), by_size);
    NEED(fclose(fo) == 0); fprintf(stderr, "%s: verdict %d, locked %llu, %.0f us a frame\n", argv[3], g_verify.verdict, (unsigned long long)g_jsr_frames_locked, cnt ? pass_us[RP_MAX][cnt / 2] : 0);
    NEED(!ferror(fi) && !ferror(fl));
    NEED(fclose(fi) == 0 && fclose(fl) == 0);
    if (history) NEED(ftell(history) > 0 && !ferror(history) && fclose(history) == 0);
    if (fstate) NEED(!ferror(fstate) && fclose(fstate) == 0);
    /* The host validation layers and driver can still own threads at
     * exit. Retire both the compositor and the harness before unloading
     * the loader. An indexed scene aliases an entry in live_scenes. */
    VkDevice dev = g_dev;
    OK(vkDeviceWaitIdle(dev));
#ifdef DD_ZERO_REPLAY
    if (live_count) {
        for (int i = 0; i < live_count; ++i) jsr_img_destroy(&live_scenes[i]);
    } else
#endif
    { jsr_img_destroy(&scene); }
    release_mapped_buffer(ub, um);
    release_mapped_buffer(rb, rm);
    if (history) release_mapped_buffer(hb, hm);
    release_mapped_buffer(vb, vm);
    release_mapped_buffer(sb, sm);
    vkp_effects_destroy();
    vkDestroyQueryPool(dev, times, NULL);
    vkDestroyFence(dev, fence, NULL);
    vkDestroyCommandPool(dev, replay_pool, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(replay_instance, NULL);
#ifdef DD_ZERO_DRIVER
    vk_loader_close();
#endif
    return 0;
}

/* Desktop file replay only. Prefer cached coherent pages for large GPU to
 * CPU copies. A cached, noncoherent heap would require explicit invalidation.
 * Leave uploads, shader inputs and the compositor allocator alone. */
static void *replay_download(VkDeviceSize bytes, VkBuffer *buf, VkDeviceMemory *mem) {
#if ZERO_REPLAY_CACHED
#if defined(__ANDROID__) || defined(DD_ZERO_DRIVER)
#error "ZERO_REPLAY_CACHED is a desktop replay option"
#endif
    const VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes,
        .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    OK(g_vk.CreateBuffer(g_dev, &info, NULL, buf));
    VkMemoryRequirements req;
    g_vk.GetBufferMemoryRequirements(g_dev, *buf, &req);
    const VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const int index = memtype(req.memoryTypeBits, visible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (index >= 0) {
        const VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = req.size, .memoryTypeIndex = (uint32_t)index};
        void *mapped = NULL;
        OK(g_vk.AllocateMemory(g_dev, &alloc, NULL, mem));
        OK(g_vk.BindBufferMemory(g_dev, *buf, *mem, 0));
        OK(g_vk.MapMemory(g_dev, *mem, 0, bytes, 0, &mapped));
        fprintf(stderr, "replay_download=cached type=%d bytes=%llu\n", index, (unsigned long long)bytes);
        return mapped;
    }
    g_vk.DestroyBuffer(g_dev, *buf, NULL);
    fprintf(stderr, "replay_download=default bytes=%llu\n", (unsigned long long)bytes);
#endif
    void *p = host_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, buf, mem);
#if ZERO_REPLAY_CACHED
    NEED(p);
#endif
    return p;
}
