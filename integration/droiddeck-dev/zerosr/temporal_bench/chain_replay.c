// Run the compositor's real effects chain over a stream of frames on the host GPU.
//
//   chain_replay IN.rgba LABELS.txt OUT.rgba [size=1280x720] [out=1920x1080] [pattern=1|5]
//                [drop=N] [ms=33] [loops=N] [passes=1] [conf key=value ...]
//
// LABELS is render.cpp's: frame, phase, jx, jy. drop=N withholds every Nth frame
// from the chain and repeats the previous picture, as a missed composition does.
// loops=N submits each frame's commands N more times and times the last, so that a phone's
// GPU clock is up; passes=1 also times every render pass. Times on stderr at the end are medians.
// Anything else is written to compositor.conf as it stands. One line a frame goes
// to stdout: frame, phase, verify verdict, frames locked so far, GPU microseconds, and
// once the accumulator runs the detector's rotation, the vote and the vote's share.
#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE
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
static int sim_clock(clockid_t id, struct timespec *ts) {
    if (id != CLOCK_MONOTONIC) return clock_gettime(id, ts);
    const uint64_t ns = sim_ns; *ts = (struct timespec){ns / 1000000000, ns % 1000000000}; return 0;
}
#define clock_gettime sim_clock
#include "effects_chain.c"
#ifdef __ANDROID__
int droiddeck_vsync_wake(void) { return 0; }   // the app defines it next to its Java side
#endif
#undef clock_gettime

struct vk_api g_vk;
static VkQueue queue; static VkCommandBuffer cmdb; static VkFence fence; static VkQueryPool times; static float tick;
static int quiet = 1, passes, pass_n;
enum { RP_MAX = 40 };
static double pass_us[RP_MAX + 1][512];   /* the last: whole frames */
static int pass_cnt[RP_MAX];
static PFN_vkCmdEndRenderPass end_pass;
static void VKAPI_CALL timed_end(VkCommandBuffer c) {
    end_pass(c);
    if (passes && pass_n < RP_MAX) vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, times, 2 + pass_n++);
}
static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
#define OK(c) do { VkResult r_ = (c); if (r_ != VK_SUCCESS) { fprintf(stderr, "Vulkan %d at line %d\n", r_, __LINE__); exit(1); } } while (0)
#define NEED(c) do { if (!(c)) { fprintf(stderr, "failed: %s (line %d)\n", #c, __LINE__); exit(1); } } while (0)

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
int fge_dsp_begin(void) { return 0; }
void fge_dsp_retire(int fd) { (void)fd; }
void fge_dsp_end(void) {}
int vkp_pass_wait_source(VkCommandBuffer c, VkSemaphore s, uint64_t v, uint64_t *r) { (void)c; (void)s; (void)v; (void)r; return 0; }
VkFence vkp_pass_fold_now(VkCommandBuffer c, void (*m)(VkCommandBuffer)) { (void)c; (void)m; return VK_NULL_HANDLE; }
VkCommandBuffer vkp_pass_fold(VkCommandBuffer c) { return c; }

static void start(void) {
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_2};
    VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    VkInstance inst; OK(vkCreateInstance(&ici, NULL, &inst));
    uint32_t n = 8; VkPhysicalDevice all[8]; vkEnumeratePhysicalDevices(inst, &n, all); NEED(n);
    VkPhysicalDevice pd = all[0]; VkPhysicalDeviceProperties p;
    for (uint32_t i = 0; i < n; i++) { vkGetPhysicalDeviceProperties(all[i], &p); if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) pd = all[i]; }
    vkGetPhysicalDeviceProperties(pd, &p); tick = p.limits.timestampPeriod;
    uint32_t qn = 8, qf = 0; VkQueueFamilyProperties qp[8]; vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qp);
    while (qf < qn && (qp[qf].queueFlags & 3) != 3) qf++;
    float prio = 1; VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = qf, .queueCount = 1, .pQueuePriorities = &prio};
    VkPhysicalDeviceFeatures feats = {.shaderStorageImageExtendedFormats = VK_TRUE};
    VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &feats};
    VkDevice dev; OK(vkCreateDevice(pd, &dci, NULL, &dev)); vkGetDeviceQueue(dev, qf, 0, &queue);
    VkCommandPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = qf};
    VkCommandPool pool; OK(vkCreateCommandPool(dev, &ci, NULL, &pool));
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
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .features = feats}; vkp_effects_device_features(&f2);
}

static float half(uint16_t v) { const int e = v >> 10 & 31, m = v & 1023; const float x = e ? ldexpf(1.0f + m / 1024.0f, e - 15) : ldexpf(m / 1024.0f, -14); return v >> 15 ? -x : x; }
int main(int argc, char **argv) {
    NEED(argc >= 4);
    int w = 1280, h = 720, ow = 1920, oh = 1080, pattern = 1, drop = 0, ms = 33, loops = 0, lead = 0, slip = 0, then = 0;
    FILE *fstate = NULL;   /* state=FILE: what the accumulator believes: per frame the tiles' motion as smoothed, searched, picked and solved, then per 2 x 2 source pixels its motion, box and accumulated luma */
    FILE *fi = fopen(argv[1], "rb"), *fl = fopen(argv[2], "r"), *fo = fopen(argv[3], "wb"), *fc = fopen(JSR_CONF_PATH, "w"); NEED(fi && fl && fo && fc);
    /* The sharpness all scores of this bench were taken at. The app's default is 0.20 since 2026-12-22. */
    fputs("enable=1\nmode=1\ntemporal=1\ngrid=lite\ngrid_strength=1.0\nsharp=0.40\nshm=ledger.bin\n", fc);
    for (int i = 4; i < argc; i++) {
        if (sscanf(argv[i], "size=%dx%d", &w, &h) == 2 || sscanf(argv[i], "out=%dx%d", &ow, &oh) == 2 || sscanf(argv[i], "pattern=%d", &pattern) == 1 ||
            sscanf(argv[i], "drop=%d", &drop) == 1 || sscanf(argv[i], "ms=%d", &ms) == 1 ||
            sscanf(argv[i], "loops=%d", &loops) == 1 || sscanf(argv[i], "lead=%d", &lead) == 1 || sscanf(argv[i], "slip=%d:%d", &slip, &then) == 2 || sscanf(argv[i], "passes=%d", &passes) == 1) continue;
        if (!strcmp(argv[i], "log=1")) { quiet = 0; continue; }
        if (!strncmp(argv[i], "state=", 6)) { NEED(fstate = fopen(argv[i] + 6, "wb")); continue; }
        fprintf(fc, "%s\n", argv[i]);
    }
    fclose(fc); start(); end_pass = g_vk.CmdEndRenderPass; g_vk.CmdEndRenderPass = timed_end; g_jsr_last_poll_ns = 0; g_jsr_conf_size = -1; vkp_effects_sync();
    VkBuffer ub, rb; VkDeviceMemory um, rm; const size_t in = (size_t)w * h * 4, out = (size_t)ow * oh * 4;
    uint8_t *up = host_buffer(in, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &ub, &um), *down = host_buffer(out, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &rb, &rm);
    struct jsr_img scene; NEED(jsr_img_create(&scene, w, h, FX_FORMAT, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) == 0);
    VkBuffer vb; VkDeviceMemory vm; uint16_t *vote = (uint16_t *)host_buffer(16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &vb, &vm);
    const int hw = (w + 1) / 2, hh = (h + 1) / 2, tw = (hw + 7) / 8, th = (hh + 7) / 8; const size_t tl = (size_t)tw * th * 8, at[8] = {0, tl, 2 * tl, 3 * tl, 4 * tl, 4 * tl + (size_t)hw * hh * 4, 4 * tl + (size_t)hw * hh * 8, 4 * tl + (size_t)hw * hh * 12};
    VkBuffer sb; VkDeviceMemory sm; uint8_t *believe = host_buffer(at[7], VK_BUFFER_USAGE_TRANSFER_DST_BIT, &sb, &sm);
    static struct jitter_shm_state s; int f, pid; float jx, jy; int cnt = 0, n = 0;
    while (fscanf(fl, "%d %d %f %f", &f, &pid, &jx, &jy) == 4 && fread(up, 1, in, fi) == in) {
        sim_ns += (uint64_t)ms * 1000000;
        if (slip && n++ == slip) lead = then;
        if (lead) {    /* the ledger is this many frames ahead of the picture */
            const int8_t *st = jsr_phase_step((uint32_t)pattern, (uint32_t)(pid + lead));
            f += lead; pid = (pid + lead) & 3; jx = st[0] / 16.0f; jy = st[1] / 16.0f;
        }
        s.magic = JITTER_SHM_MAGIC; s.version = JITTER_SHM_VERSION; s.mode = 2; s.pattern = pattern; s.game_pid = 4242; s.target_w = w; s.target_h = h;
        s.flags = JITTER_SHM_FLAG_ACTIVE; s.head_frame_idx = 1000 + f; s.seq_begin += 2; s.seq_end = s.seq_begin;
        s.slots[(1000 + f) % JITTER_SHM_RING] = (struct jitter_shm_slot){1000 + f, sim_ns, pid, 4, (int)lroundf(jx * 16), (int)lroundf(jy * 16), 1, 204};
        FILE *fs = fopen("ledger.bin", "r+b"); if (!fs) fs = fopen("ledger.bin", "wb"); NEED(fs && fwrite(&s, 1, sizeof s, fs) == sizeof s); fclose(fs);
        if (drop && f && f % drop == 0) { fwrite(down, 1, out, fo); continue; }
        OK(vkResetCommandBuffer(cmdb, 0)); VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; OK(vkBeginCommandBuffer(cmdb, &bi));
        vkp_effects_input_begin(cmdb, 0);
        barrier(cmdb, scene.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy a = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {w, h, 1}}; vkCmdCopyBufferToImage(cmdb, ub, scene.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &a);
        pass_n = 0; vkCmdResetQueryPool(cmdb, times, 0, 2 + RP_MAX); vkCmdWriteTimestamp(cmdb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, times, 0);
        int rw = 0, rh = 0; VkImage res = vkp_effects_run(cmdb, scene.img, w, h, ow, oh, &rw, &rh); NEED(res && rw == ow && rh == oh);
        vkCmdWriteTimestamp(cmdb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, times, 1);
        VkBufferImageCopy b = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {ow, oh, 1}}; vkCmdCopyImageToBuffer(cmdb, res, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &b);
        const int voted = g_acc.state > 0 && g_acc.c.voted;
        if (voted) {   /* what the accumulator took the label for: see jsr_acc_phase.frag */
            VkImage im = g_acc.i.phase[g_acc.c.bank].img; VkBufferImageCopy v = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {2, 1, 1}};
            barrier(cmdb, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            vkCmdCopyImageToBuffer(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vb, 1, &v);
            barrier(cmdb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        }
        if (voted && fstate) {
            const VkImage im[7] = {g_acc.i.tile[g_acc.c.bank].img, g_acc.i.coarse.img, g_acc.i.pick.img, g_acc.i.fine.img, g_acc.i.flow[g_acc.c.bank].img, g_acc.i.box[g_acc.c.bank].img, g_acc.i.base[g_acc.c.bank].img};
            for (int k = 0; k < 7; k++) {
                VkBufferImageCopy v = {.bufferOffset = at[k], .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {k > 3 ? hw : tw, k > 3 ? hh : th, 1}};
                barrier(cmdb, im[k], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                vkCmdCopyImageToBuffer(cmdb, im[k], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sb, 1, &v);
                barrier(cmdb, im[k], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            }
        }
        VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cmdb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL); OK(vkEndCommandBuffer(cmdb));
        VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmdb}; OK(vkResetFences(g_dev, 1, &fence)); OK(vkQueueSubmit(queue, 1, &si, fence)); vkp_effects_input_submitted(cmdb); // without this the hook takes the recording for a discarded one and never locks
        OK(vkWaitForFences(g_dev, 1, &fence, VK_TRUE, 5000000000ull)); vkp_effects_input_complete(cmdb);
        for (int l = 0; l < loops; l++) { OK(vkResetFences(g_dev, 1, &fence)); OK(vkQueueSubmit(queue, 1, &si, fence)); OK(vkWaitForFences(g_dev, 1, &fence, VK_TRUE, 5000000000ull)); }
        uint64_t t[2 + RP_MAX]; OK(vkGetQueryPoolResults(g_dev, times, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        if (pass_n && f >= 12) {
            OK(vkGetQueryPoolResults(g_dev, times, 2, pass_n, sizeof t - 16, t + 2, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
            for (int p = 0; p < pass_n; p++) if (pass_cnt[p] < 512) pass_us[p][pass_cnt[p]++] = (t[2 + p] - (p ? t[1 + p] : t[0])) * tick / 1000;
        }
        double us = (t[1] - t[0]) * tick / 1000; if (f >= 8 && cnt < 512) pass_us[RP_MAX][cnt++] = us;
        if (fstate) fwrite(believe, 1, at[7], fstate);
        fwrite(down, 1, out, fo); printf("%d %d %d %llu %.0f", f, pid, g_verify.verdict, (unsigned long long)g_jsr_frames_locked, us);
        if (voted) printf(" %d %.0f %.2f", g_acc_label[g_acc.c.head].rotation, half(vote[2]), half(vote[3]));
        putchar('\n');
    }
    for (int p = 0; p < RP_MAX && pass_cnt[p]; p++) {
        qsort(pass_us[p], pass_cnt[p], sizeof(double), by_size); fprintf(stderr, "pass %2d: %6.0f us\n", p, pass_us[p][pass_cnt[p] / 2]);
    }
    /* The median: a stream begins with a few frames that are resolved spatially, and a mean would count them. */
    qsort(pass_us[RP_MAX], cnt, sizeof(double), by_size);
    fclose(fo); fprintf(stderr, "%s: verdict %d, locked %llu, %.0f us a frame\n", argv[3], g_verify.verdict, (unsigned long long)g_jsr_frames_locked, cnt ? pass_us[RP_MAX][cnt / 2] : 0);
    return 0;
}
