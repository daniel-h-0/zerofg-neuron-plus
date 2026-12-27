// Compile the real CPU worker against a socket pair and host buffers.
// No Android process, accelerator runtime or Vulkan driver is involved.
#include <assert.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>
#include <pthread.h>
#include "jitter_sequence.h"
#include "framegen_neuron.h"
#include "zsr_npu_proto.h"
#include "grid_weights.h"

#define JSR_HIST_N 9
static int g_jsr_slots = JSR_HIST_N;
#define JSR_SHM_DEFAULT "/dev/null"
static struct jitter_queue_ack g_jsr_receipt;
static int g_jsr_reset_pending;
static int g_early_fold_logged;
static atomic_uint_fast64_t mock_now;
static uint64_t jsr_now_ns(void) {
    uint64_t value = atomic_load(&mock_now);
    if (value) return value;
    struct timespec now;
    assert(!clock_gettime(CLOCK_MONOTONIC, &now));
    return (uint64_t)now.tv_sec * 1000000000ull + now.tv_nsec;
}
static void droiddeck_log(const char *tag, const char *text, ...) {
    (void)tag; (void)text;
}

// Declarations needed by the uncalled Vulkan recording functions.
#define VKP_KNOT_TIMELINE 1
#define VK_FUNC(name) PFN_vk##name name
static struct {
    VK_FUNC(AllocateCommandBuffers); VK_FUNC(ResetCommandBuffer); VK_FUNC(BeginCommandBuffer);
    VK_FUNC(EndCommandBuffer); VK_FUNC(QueueSubmit);
    VK_FUNC(CreateSemaphore); VK_FUNC(DestroySemaphore);
    VK_FUNC(WaitForFences); VK_FUNC(UnmapMemory); VK_FUNC(DestroyBuffer); VK_FUNC(FreeMemory);
    VK_FUNC(CreateBuffer); VK_FUNC(GetBufferMemoryRequirements); VK_FUNC(AllocateMemory);
    VK_FUNC(BindBufferMemory); VK_FUNC(MapMemory); VK_FUNC(GetDeviceProcAddr);
    VK_FUNC(UpdateDescriptorSets); VK_FUNC(CmdBindPipeline); VK_FUNC(CmdBindDescriptorSets);
    VK_FUNC(CmdPushConstants); VK_FUNC(CmdPipelineBarrier); VK_FUNC(CmdCopyBufferToImage);
#if defined(ZERO_HTP_DIRECT_R8) && ZERO_HTP_DIRECT_R8
    VK_FUNC(GetPhysicalDeviceFormatProperties2); VK_FUNC(GetPhysicalDeviceProperties);
    VK_FUNC(CreateDescriptorSetLayout); VK_FUNC(DestroyDescriptorSetLayout);
    VK_FUNC(CreateDescriptorPool); VK_FUNC(DestroyDescriptorPool); VK_FUNC(AllocateDescriptorSets);
    VK_FUNC(CreatePipelineLayout); VK_FUNC(DestroyPipelineLayout);
    VK_FUNC(DestroyPipeline); VK_FUNC(DestroyShaderModule);
#endif
} g_vk;
static struct { int temporal, early_fold, same_source, async_source, npu_knots;
                int fold_priority, fold_budget_us; float sharp; } g_jsr_cfg;
static uint64_t g_jsr_frames_grid;
#if defined(ZERO_HTP_DIRECT_R8) && ZERO_HTP_DIRECT_R8
static VkPhysicalDevice g_pd;
static VkDescriptorSetLayout g_jsr_dsl;
static VkDescriptorSet g_jsr_ds[JSR_HIST_N];
static VkRenderPass g_rp;
static VkPipeline g_spatial_pipe, g_detail_pipe;
struct pc_jsr { int unused; };
static const uint32_t upscale_vert_code[1];
extern VkShaderModule shader(const uint32_t *, size_t);
extern VkPipeline post_pipeline_for_renderpass(VkShaderModule, const uint32_t *, size_t,
                                               VkRenderPass, const char *, VkPipelineLayout);
#endif
static PFN_vkCmdDispatch g_vk_cmd_dispatch;
static VkDevice g_dev;
static VkPhysicalDeviceMemoryProperties g_mp;
static VkSampler g_sampler;
static struct { int initialized; VkImage img; VkImageView view; } g_jsr_hist[JSR_HIST_N], g_res_img, g_q8_img;
struct pc_grid_head { int in_size[2], out_size[2]; };
static VkPipeline g_hd_q8_pipe;
static VkPipelineLayout g_hd_pl;
static VkDescriptorSet g_hd_ds[1], g_grid_ubo_head_ds;
extern int memtype(uint32_t mask, VkMemoryPropertyFlags flags);
extern void *host_buffer(VkDeviceSize, VkBufferUsageFlags, VkBuffer *, VkDeviceMemory *);
extern int vkp_pass_can_queue(void);
extern int vkp_framegen_queues(void);
extern int vkp_framegen_lsfg_npu(void);
extern void vkp_queue_settle(void);
extern int vkp_completion_unknown(void);
extern void barrier(VkCommandBuffer, VkImage, VkImageLayout, VkImageLayout, VkPipelineStageFlags,
                    VkAccessFlags, VkPipelineStageFlags, VkAccessFlags);

static atomic_int dsp_busy, allow_lease, invalidate_ok, invalidate_count;
int fge_dsp_begin(void) {
    if (!atomic_load(&allow_lease)) return 0;
    assert(!atomic_exchange(&dsp_busy, 1));
    return 1;
}
static atomic_int retired;
void fge_dsp_retire(int fd) {
    assert(fd >= 0 && atomic_load(&dsp_busy));
    assert(!close(fd));
    atomic_fetch_add(&retired, 1);
}
void fge_dsp_end(void) { assert(atomic_exchange(&dsp_busy, 0)); }

static VkResult check_readback(VkDevice device, uint32_t count, const VkMappedMemoryRange *ranges) {
    assert(device == g_dev && count == 1);
    assert(!ranges[0].offset && ranges[0].size == VK_WHOLE_SIZE);
    atomic_fetch_add(&invalidate_count, 1);
    return atomic_load(&invalidate_ok) ? VK_SUCCESS : VK_ERROR_MEMORY_MAP_FAILED;
}

static int sockets[2];
static struct zsr_npu_client *adopt(uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh) {
    assert(sockets[0] >= 0);
    int fd = sockets[0];
    sockets[0] = -1;
    return zsr_npu_adopt_cells(fd, iw, ih, ow, oh);
}
static struct zsr_npu_client *adopt_knots(uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh, int pct) {
    assert(sockets[0] >= 0);
    int fd = sockets[0];
    sockets[0] = -1;
    return zsr_npu_handshake(fd, iw, ih, ow, oh, 1, pct);
}
#define zsr_npu_open_knots adopt_knots
#define zsr_npu_open_cells adopt
/* Stand in for the presenter's submission bookkeeping. No producer
 * requests a receipt here. host_chain tests real receipts and rollback. */
static int g_jsr_receipt_active;
static struct { VkCommandBuffer command, provisional; int unbound; } g_jsr_submit;
static void jsr_submit_begin(VkCommandBuffer cmd) {
    g_jsr_submit.command = cmd;
    g_jsr_submit.provisional = VK_NULL_HANDLE;
}
static void jsr_discard_recording(void) { assert(g_jsr_submit.provisional); }
static void jsr_write_ack(struct jitter_queue_ack a, int active, int feedback) {
    (void)a; (void)active; (void)feedback;
    abort();
}
static void submit_input(VkCommandBuffer cmd) {
    assert(cmd && cmd == g_jsr_submit.command && cmd == g_jsr_submit.provisional);
    jsr_submit_begin(VK_NULL_HANDLE);
}
#include "jitter_npu_grid.h"
static void jsr_same_motion(VkCommandBuffer cmd) { (void)cmd; abort(); }
VkFence vkp_pass_fold_now(VkCommandBuffer cmd, void (*motion)(VkCommandBuffer)) {
    (void)cmd; (void)motion; abort();
}

static struct zsr_npu_msg next_message(uint32_t type) {
    struct zsr_npu_msg m;
    struct pollfd p = {sockets[1], POLLIN, 0};
    assert(poll(&p, 1, 2000) == 1);
    assert(read(sockets[1], &m, sizeof(m)) == sizeof(m));
    assert(m.type == type && m.magic == ZSR_NPU_MAGIC && m.version == ZSR_NPU_VERSION);
    return m;
}

static void ready(struct zsr_npu_msg *m, int fd) {
    _Alignas(struct cmsghdr) char control[CMSG_SPACE(sizeof(fd))] = {0};
    struct iovec io = {m, sizeof(*m)};
    struct msghdr h = {.msg_iov=&io, .msg_iovlen=1, .msg_control=control, .msg_controllen=sizeof(control)};
    struct cmsghdr *cm = CMSG_FIRSTHDR(&h);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(sizeof(fd));
    memcpy(CMSG_DATA(cm), &fd, sizeof(fd));
    assert(sendmsg(sockets[1], &h, 0) == sizeof(*m));
}

static void wait_for_worker(void) {
    pthread_mutex_lock(&g_npu_mu);
    while (g_npu_req_pending) pthread_cond_wait(&g_npu_done_cv, &g_npu_mu);
    assert(!g_npu_claimed[0] && !g_npu_claimed[1]);
    pthread_mutex_unlock(&g_npu_mu);
    assert(!atomic_load(&dsp_busy));
}

static void reserve(uint64_t ticket) {
    const int slot = ticket & 1;
    pthread_mutex_lock(&g_npu_mu);
    assert(jsr_npu_reserve_slot_locked(ticket, slot));
    g_npu_fold_ns[slot] = jsr_now_ns();
    memset(g_npu_in_ptr[slot], (int)ticket, (size_t)g_npu_buf_iw * g_npu_buf_ih);
    assert(!jsr_npu_reserve_slot_locked(ticket+2, slot));
    jsr_npu_release_slot_locked(ticket-2, slot);
    assert(g_npu_claimed[slot] == ticket);
    pthread_mutex_unlock(&g_npu_mu);
}

static void *accept_current(void *arg) {
    uint64_t ticket = (uintptr_t)arg;
    assert(jsr_wait_current(ticket, ticket & 1, jsr_now_ns() + 1000000000ull));
    return NULL;
}

static void *complete_pair(void *arg) {
    jsr_pair_complete((uintptr_t)arg, 1, 16666667);
    return NULL;
}

static void record_input(VkCommandBuffer cmd, uint64_t ticket, int bytes, int generating) {
    vkp_effects_input_begin(cmd, generating);
    g_jsr_submit.provisional = cmd;
    const int slot = ticket & 1;
    memset(g_npu_in_ptr[slot], (int)ticket, bytes);
    g_npu_recorded = ticket;
    g_npu_command = cmd;
    g_npu_fold_ns[slot] = jsr_now_ns();
}

/* A claim is evidence of a committed decision only after the matching
 * submission. Failed invalidation exposes a dispatch without a RUN. */
static void delayed_decisions(VkCommandBuffer input, VkCommandBuffer other, int bytes) {
    const struct jsr_delay saved = g_npu_delay;
    const int reset = g_jsr_reset_pending;
    const uint64_t last_skip = g_npu_last_skip;
    enum { NORMAL, FIRST, GAP, WRONG_LOAN, ABANDON, DECLINE, BUSY, FAILED, STALE, UPLOADED };
    for (int mode = NORMAL; mode <= UPLOADED; ++mode) {
        /* Reuse the exact same source numbers and both input slots so a
         * stale marker cannot silently suppress the next loan. */
        const uint64_t prior = mode == WRONG_LOAN ? 199 : 201;
        reserve(prior);
        record_input(input, 202, bytes, 1);
        g_npu_delay.display.source = mode == FIRST ? 202 : mode == GAP ? 199 : 201;
        g_npu_delay.pending.source = mode == STALE ? 201 : 202;
        g_npu_uploaded = mode == UPLOADED ? 201 : 0;
        uint64_t displayed = 0;
        assert(!jsr_pair_claim(input, &displayed));
        if (mode == ABANDON) {
            vkp_effects_input_begin(other, 0);
            assert(!jsr_pair_claim(input, &displayed));
        } else {
            submit_input(input);
            assert(!jsr_pair_claim(other, &displayed));
            if (mode == DECLINE) {
                vkp_effects_input_complete(input);
                assert(!jsr_pair_claim(input, &displayed));
            } else if (mode == BUSY) {
                reserve(200);
                assert(!jsr_pair_claim(input, &displayed));
                jsr_pair_complete(200, 0, 25000000);
            } else {
                assert(jsr_pair_claim(input, &displayed) == 202);
                assert(displayed == g_npu_delay.display.source);
                assert(!jsr_pair_claim(input, &displayed));
            }
        }
        assert(g_npu_claimed[1] == prior); /* keep the loan through its own fence */
        const int before = atomic_load(&invalidate_count);
        const uint64_t skipped = g_npu_skips;
        /* Force a retry under the age rule. Only the committed successor
         * may suppress it. A failed fence has its own release path. */
        g_npu_last_skip = prior - 1;
        jsr_pair_complete(prior, mode != FAILED, 25000000);
        jsr_pair_complete(prior, 1, 25000000);
        jsr_pair_complete(202, 0, 25000000);
        wait_for_worker();
        assert(g_npu_last_skip == prior - 1);
        assert(g_npu_skips == skipped + (mode == NORMAL));
        assert(atomic_load(&invalidate_count) == before + (mode != NORMAL && mode != FAILED));
    }
    g_npu_delay = saved;
    g_npu_uploaded = 0;
    g_npu_last_skip = last_skip;
    g_jsr_reset_pending = reset;
}

/* A synthetic host semaphore drives the same observer, socket worker and
 * two destination loans used by the renderer. No real Vulkan call here. */
static uint64_t test_serial, test_retired, test_signaled;
static VkResult test_signal_error, test_fence_error;
static int test_failures;
static const VkSemaphore test_sem = (VkSemaphore)(uintptr_t)93;
static const VkFence test_fence = (VkFence)(uintptr_t)94;
static const VkCommandBuffer test_tail = (VkCommandBuffer)(uintptr_t)95;
int vkp_pass_wait_source(VkCommandBuffer cmd, VkSemaphore sem, uint64_t value, uint64_t *reader) {
    assert(cmd == test_tail && sem == test_sem && value == test_serial + 1);
    if (*reader > test_retired) return 0;
    *reader = ++test_serial;
    return 1;
}

static VkResult source_fence(VkDevice device, uint32_t count, const VkFence *fences,
                              VkBool32 all, uint64_t timeout) {
    assert(device == g_dev && count == 1 && *fences == test_fence && all && timeout);
    return test_fence_error;
}

static VkResult source_signal(VkDevice device, const VkSemaphoreSignalInfo *info) {
    assert(device == g_dev && info->semaphore == test_sem && info->value == test_signaled + 1);
    if (test_failures) { --test_failures; return test_signal_error; }
    ++test_signaled;
    return VK_SUCCESS;
}

static VkResult source_value(VkDevice device, VkSemaphore sem, uint64_t *value) {
    assert(device == g_dev && sem == test_sem);
    *value = test_signaled;
    return VK_SUCCESS;
}

static void source_mock_start(void) {
    test_serial = test_retired = test_signaled = test_failures = 0;
    test_fence_error = test_signal_error = VK_SUCCESS;
    g_vk.WaitForFences = source_fence;
    g_async.semaphore = test_sem;
    g_async.signal = source_signal;
    g_async.counter = source_value;
    for (int i = 0; i < 2; ++i) {
        g_async.slot[i].buffer = (VkBuffer)(uintptr_t)(i + 1);
        g_async.slot[i].map = calloc(JSR_SOURCE_OFFSET +
            zsr_raw_bytes(g_npu_buf_iw, g_npu_buf_ih, g_npu_buf_ow, g_npu_buf_oh), 1);
        assert(g_async.slot[i].map);
    }
    assert(!pthread_create(&g_async.thread, NULL, jsr_source_observer, NULL));
    g_async.alive = 1;
}

static void source_mock_finish(void) {
    jsr_source_stop();
    assert(!g_async.alive && !g_async.active && !g_async.writing && !g_async_pending.source);
    for (int i = 0; i < 2; ++i) {
        free(g_async.slot[i].map);
        g_async.slot[i] = (struct jsr_source_buffer){0};
    }
    g_async.semaphore = VK_NULL_HANDLE;
    jsr_source_destroy();
}

static int source_schedule(uint64_t ticket, uint64_t timeout) {
    struct jsr_sample draw = {.source = ticket, .time = jsr_now_ns()};
    g_npu_fold_ns[ticket & 1] = draw.time;
    g_npu_delay.display = draw;
    g_async_draw = VK_NULL_HANDLE;
    return jsr_source_schedule(test_tail, test_fence, draw, ticket & 1, draw.time + timeout);
}

static void check_draw(int used) {
    const struct jsr_source_buffer *s = &g_async.slot[g_async_slot];
    assert(s->source == g_async_pending.source && s->applied == used && g_async_draw == s->buffer);
    VkDrawIndirectCommand draws[2];
    memcpy(draws, s->map, sizeof(draws));
    for (int i = 0; i < 2; ++i)
        assert(draws[i].vertexCount == 4 && draws[i].instanceCount == (unsigned)(i != used) &&
               !draws[i].firstVertex && !draws[i].firstInstance);
    jsr_source_collect();
    assert(!g_async_pending.source);
}

static void exercise_timeline(uint8_t *cells, size_t bytes) {
    const uint64_t second = 1000000000ull;
    source_mock_start();
    const uint64_t before = g_jsr_frames_grid;
    for (uint64_t ticket = 26; ticket < 28; ++ticket) {
        if (ticket == 27) {
            test_signal_error = VK_ERROR_OUT_OF_HOST_MEMORY;
            test_failures = 1; /* the observer retries a transient rejection */
        }
        assert(source_schedule(ticket, second));
        struct zsr_npu_msg request = next_message(ZSR_MSG_RUN);
        memset(cells, (int)ticket, bytes);
        request.type = ZSR_MSG_DONE;
        assert(write(sockets[1], &request, sizeof(request)) == sizeof(request));
        assert(vkp_effects_source_drain() == VK_SUCCESS);
        assert(test_signaled == ticket - 25 && g_async.issued == test_signaled);
        check_draw(1);
        assert(!memcmp(g_async.slot[g_async_slot].map + JSR_SOURCE_OFFSET, cells, bytes));
        assert(g_npu_uploaded == ticket && g_npu_out_source == 22);
    }
    assert(g_jsr_frames_grid == before + 2);
    assert(!source_schedule(28, second) && !g_npu_claimed[0] && !g_async_draw);
    assert(g_async.issued == 2 && g_async.slot[0].reader == 1 && g_async.slot[1].reader == 2);
    test_retired = 1;
    test_fence_error = VK_TIMEOUT;
    assert(source_schedule(28, second));
    assert(vkp_effects_source_drain() == VK_SUCCESS && test_signaled == 3);
    check_draw(0);
    assert(g_npu_uploaded == 27 && g_async.slot[0].reader == 3 && !g_npu_claimed[0]);
    assert(g_async.applied == 2 && g_async.missed == 1);

    /* The DSP can return after expiry but before the observer wakes.
     * Expire only the copy reservation to force that order without
     * racing a timer. Slot 1 must retain its bytes from ticket 27. */
    test_retired = 2;
    test_fence_error = VK_SUCCESS;
    assert(source_schedule(29, second));
    struct zsr_npu_msg late = next_message(ZSR_MSG_RUN);
    pthread_mutex_lock(&g_npu_mu);
    assert(g_async.open && g_async.loan == 29 && g_async.job.output == 1);
    g_async.job.deadline = 1;
    pthread_mutex_unlock(&g_npu_mu);
    memset(cells, 29, bytes);
    late.type = ZSR_MSG_DONE;
    assert(write(sockets[1], &late, sizeof(late)) == sizeof(late));
    assert(vkp_effects_source_drain() == VK_SUCCESS && test_signaled == 4);
    assert(g_async.slot[1].map[JSR_SOURCE_OFFSET + bytes - 1] == 27);
    check_draw(0);
    assert(!g_async.loan && !g_npu_claimed[1] && g_npu_uploaded == 27 && g_npu_out_source == 22);
    source_mock_finish();

    for (int lost = 0; lost < 2; ++lost) {
        source_mock_start();
        test_fence_error = VK_TIMEOUT;
        test_signal_error = lost ? VK_ERROR_DEVICE_LOST : VK_ERROR_OUT_OF_DEVICE_MEMORY;
        test_failures = 2;
        assert(source_schedule(30, second));
        assert(vkp_effects_source_drain() == test_signal_error);
        assert(!test_signaled && test_failures == lost);
        check_draw(0);
        assert(!source_schedule(31, second));
        source_mock_finish();
    }
    source_mock_start();
    test_fence_error = VK_TIMEOUT;
    assert(source_schedule(32, second));
    jsr_source_stop(); /* A queued wait always gets a decision on teardown. */
    assert(test_signaled == 1 && g_async.missed == 1 && !g_npu_claimed[0]);
    source_mock_finish();
}

static void blocked_timeline(void) {
    source_mock_start();
    assert(source_schedule(34, 15000000ull));
    next_message(ZSR_MSG_RUN); /* Withhold the reply through shutdown. */
    assert(vkp_effects_source_drain() == VK_SUCCESS && test_signaled == 1);
    check_draw(0);
    assert(!g_async.writing && !g_async.open && !g_async.slot[g_async_slot].map[JSR_SOURCE_OFFSET]);
    jsr_npu_stop();
    assert(!g_npu_claimed[0] && !g_async.loan && !g_current_waiting);
    source_mock_finish();
}

/* Simulate a successful split submit. Only an accepted ticket can
 * touch the readback before the full fence. */
static atomic_uint knot_waits;
static VkResult knot_wait(VkDevice dev, const VkSemaphoreWaitInfo *wi, uint64_t timeout) {
    assert(dev == g_dev && wi->semaphoreCount == 1 && *wi->pSemaphores == test_sem);
    assert(*wi->pValues == 10 || *wi->pValues == 11);
    assert(timeout && timeout < 100000000ull);
    atomic_fetch_add(&knot_waits, 1);
    return *wi->pValues == 10 ? VK_TIMEOUT : VK_SUCCESS;
}

static void exercise(int side, int timeline) {
    const int features = zsr_linear_input(side);
    g_jsr_cfg.npu_knots = side == ZSR_KNOTS;
    g_npu_knot_pct = g_jsr_cfg.npu_knots ? 20 : -1;
    g_npu_buf_ow = features ? 1440 : 1920;
    g_npu_buf_oh = features ? 900 : 1080;
    g_npu_buf_iw = features ? 1079 : side == 3 ? 1280 : 960;
    g_npu_buf_ih = features ? 607 : side == 3 ? 720 : 540;
    const int bytes = g_npu_buf_iw * g_npu_buf_ih;
    const int total = side == ZSR_KNOTS ? 4 * bytes : features ? 8 * bytes : 1920 * 1080;
    for (int i = 0; i < 2; ++i) {
        g_npu_in_ptr[i] = malloc(bytes);
        g_npu_out_ptr[i] = malloc(total);
        assert(g_npu_in_ptr[i] && g_npu_out_ptr[i]);
        g_npu_in_invalidate[i] = 1;
    }
    g_npu_invalidate = check_readback;
    atomic_store(&allow_lease, 1);
    atomic_store(&invalidate_ok, 1);
    atomic_store(&invalidate_count, 0);
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets));
#if JSR_DIRECT_R8
    g_r8 = (struct jsr_r8_set){.active = 1};
#endif
    assert(jsr_npu_start() && jsr_npu_start());
    struct zsr_npu_msg m = next_message(ZSR_MSG_HELLO);
    assert(m.pad == ZSR_CELLS && m.side == (features ? (unsigned)side : 0));
    assert(m.seq == (side == ZSR_KNOTS ? 20u : 0u));
    assert(m.out_w == (uint32_t)g_npu_buf_ow && m.out_h == (uint32_t)g_npu_buf_oh);
    assert(m.in_w == (uint32_t)g_npu_buf_iw && m.in_h == (uint32_t)g_npu_buf_ih);

    // The service is still starting. Hand the first ticket back to FG
    // without waiting for a result or reading the GPU buffer.
    reserve(1);
    jsr_pair_complete(1, 1, 16666667);
    wait_for_worker();
    assert(!g_npu_out_valid && !atomic_load(&invalidate_count));

    // Another command's completion cannot authorize host access. Abandon
    // the old recording, then reuse that very same handle without a fold.
    VkCommandBuffer input = (VkCommandBuffer)(uintptr_t)11;
    VkCommandBuffer other = (VkCommandBuffer)(uintptr_t)12;
    g_npu_paired = 0;
    g_jsr_reset_pending = 0;
    record_input(input, 101, bytes, 0);
    vkp_effects_input_complete(other);
    assert(g_npu_command == input && g_npu_recorded == 101);
    vkp_effects_input_begin(input, 0);
    assert(g_jsr_reset_pending && !g_npu_recorded && !g_npu_command);
    vkp_effects_input_complete(input);
    wait_for_worker();
    assert(!atomic_load(&invalidate_count));

    // Paired passes have their own worker fence. Even a matching direct
    // callback must not start them. A failed fence retires the claim.
    g_npu_paired = 1;
    record_input(input, 102, bytes, 1);
    g_npu_delay.display.source = 101;
    vkp_effects_input_complete(input);
    uint64_t displayed = 0;
    assert(!jsr_pair_claim(input, &displayed));
    submit_input(input);
    assert(!jsr_pair_claim(other, &displayed));
    assert(jsr_pair_claim(input, &displayed) == 102 && displayed == 101);
    assert(!jsr_pair_claim(input, &displayed));
    jsr_pair_complete(102, 0, 16666667);
    wait_for_worker();
    assert(!atomic_load(&invalidate_count));

    m.type = ZSR_MSG_READY;
    m.side = side;
    m.raw_out_off = (bytes + 4095) & ~4095;
    if (side == 4) m.pad = 0; // A legacy daemon does not negotiate cells-only.
    m.lin_out_off = m.pad ? 0 : m.raw_out_off + total;
    m.mem_size = m.raw_out_off + (m.pad ? total : 2*total);
    FILE *f = tmpfile();
    assert(f && !ftruncate(fileno(f), m.mem_size));
    uint8_t *shared = mmap(NULL, m.mem_size, PROT_READ|PROT_WRITE, MAP_SHARED, fileno(f), 0);
    assert(shared != MAP_FAILED);
    ready(&m, fileno(f));
    fclose(f);

    // Failed fence, failed cache invalidation and an exclusive FG lease
    // must all retire their ticket without a RUN packet.
    reserve(2);
    jsr_pair_complete(2, 0, 16666667);
    wait_for_worker();
    assert(!atomic_load(&invalidate_count));
    atomic_store(&invalidate_ok, 0);
    reserve(3);
    jsr_pair_complete(3, 1, 16666667);
    wait_for_worker();
    assert(atomic_load(&invalidate_count) == 1 && !g_npu_out_valid);
    delayed_decisions(input, other, bytes);
    atomic_store(&invalidate_ok, 1);
    atomic_store(&allow_lease, 0);
    reserve(4);
    jsr_pair_complete(4, 1, 16666667);
    wait_for_worker();
    assert(!g_npu_out_valid);
    atomic_store(&allow_lease, 1);

#if JSR_DIRECT_R8
    // An older or equal fence must leave a visible slot undisturbed.
    // A layout change can use the slot again only after a newer fence.
    const int held = 1 - g_npu_out_ready_idx;
    g_npu_out_ptr[held][0] = 0xa5;
    pthread_mutex_lock(&g_npu_mu);
    g_r8.reader[held] = 4;
    pthread_mutex_unlock(&g_npu_mu);
    for (uint64_t t = 3; t <= 4; ++t) {
        reserve(t);
        const int before = atomic_load(&invalidate_count);
        jsr_pair_complete(t, 1, 16666667);
        wait_for_worker();
        assert(!g_npu_out_valid && atomic_load(&invalidate_count) == before);
        assert(g_r8.conflicts == t - 2 && g_npu_out_ptr[held][0] == 0xa5);
    }
    int previous = -1;
#endif

    struct zsr_knot_queue q = {.tail = input, .ready = test_sem, .wait = knot_wait, .issued = 10};
    if (side == ZSR_KNOTS) {
        int before = atomic_load(&invalidate_count);
        g_npu_paired = 0;
        vkp_effects_knot_queue(&q);
        record_input(input, 4, bytes, 0);
        q.first = other;
        jsr_knot_submitted(input);
        assert(g_npu_recorded == 4); /* not submitted */
        q.busy = 1;
        jsr_knot_submitted(other);
        assert(g_npu_recorded == 4); /* unrelated */
        jsr_knot_submitted(input);
        assert(!g_npu_recorded);
        submit_input(input);
        vkp_effects_input_complete(input);
        wait_for_worker();
        assert(g_knot_wait_failed && !q.busy && !q.first && !g_npu_out_valid);
        assert(atomic_load(&knot_waits) == 1 && atomic_load(&invalidate_count) == before);
        vkp_effects_knot_queue(NULL);
        /* Reset the port after the failed wait to test the success path. */
        vkp_effects_knot_queue(&q);
    }

    for (uint64_t ticket=5; ticket<18; ++ticket) {
        const int slot = ticket & 1;
        pthread_t fg;
        if (slot) {
            g_npu_paired = 1;
            reserve(ticket);
            assert(!pthread_create(&fg, NULL, complete_pair, (void*)(uintptr_t)ticket));
        } else {
            g_npu_paired = 0;
            record_input(input, ticket, bytes, (ticket >> 1) & 1);
            // The same handle was just used. An early callback must not
            // hand a fresh recording to the worker before submission.
            vkp_effects_input_complete(input);
            assert(g_npu_recorded == ticket && g_npu_command == input);
            if (side == ZSR_KNOTS && (ticket == 8 || ticket == 12)) {
                q.first = other;
                q.busy = 1;
                ++q.issued;
                if (ticket == 12) {
                    /* A busy slot leaves ownership with the full fence. */
                    pthread_mutex_lock(&g_npu_mu);
                    assert(jsr_npu_reserve_slot_locked(ticket, slot));
                    pthread_mutex_unlock(&g_npu_mu);
                }
                jsr_knot_submitted(input);
                jsr_knot_submitted(input);
                if (ticket == 12) {
                    assert(g_npu_recorded == ticket);
                    pthread_mutex_lock(&g_npu_mu);
                    jsr_npu_release_slot_locked(ticket, slot);
                    pthread_mutex_unlock(&g_npu_mu);
                } else {
                    assert(!g_npu_recorded);
                    /* The socket must receive RUN before the full fence. */
                    struct pollfd p = {sockets[1], POLLIN, 0};
                    assert(poll(&p, 1, 2000) == 1 && q.busy);
                }
            }
            submit_input(input);
            assert(!jsr_pair_claim(input, &displayed));
            vkp_effects_input_complete(input);
            assert(!g_npu_recorded && !g_npu_command);
        }
        struct zsr_npu_msg done = next_message(ZSR_MSG_RUN);
        assert(done.seq == ticket - 4 && done.pad == ZSR_CELLS);
        assert(shared[0] == ticket && shared[bytes-1] == ticket);
        if (features) assert(shared[bytes] == 0); // No luma word padding transferred.
        pthread_mutex_lock(&g_npu_mu);
        assert(!jsr_npu_reserve_slot_locked(ticket+2, slot));
        assert(jsr_npu_reserve_slot_locked(ticket+1, 1-slot));
        assert(!jsr_npu_submit_slot_locked(ticket+1, 1-slot));
        jsr_npu_release_slot_locked(ticket+1, 1-slot);
        pthread_mutex_unlock(&g_npu_mu);
        if (ticket == 5) {
            /* Once RUN has started, a later paired submit cannot cancel
             * the worker, steal its input or release its DSP lease. */
            const struct jsr_delay saved = g_npu_delay;
            record_input(input, 6, bytes, 1);
            g_npu_delay.display.source = 5;
            g_npu_delay.pending.source = 6;
            submit_input(input);
            assert(jsr_pair_claim(input, &displayed) == 6 && displayed == 5);
            jsr_pair_complete(5, 1, 25000000);
            jsr_pair_complete(6, 0, 25000000);
            pthread_mutex_lock(&g_npu_mu);
            assert(g_npu_req_pending && g_npu_req_source == 5 && g_npu_claimed[1] == 5);
            assert(!g_npu_consumed[1] && atomic_load(&dsp_busy));
            pthread_mutex_unlock(&g_npu_mu);
            g_npu_delay = saved;
        }
        // A legacy worker may answer a request for cells with linear output.
        done.type = ZSR_MSG_DONE;
        if (!m.pad && ticket % 3 == 0) done.pad = 0;
        uint8_t *payload = shared + (done.pad ? m.raw_out_off : m.lin_out_off);
        memset(payload, (int)ticket, total);
        payload[side] = 0xae;  // Row 1 of the first cell, or channel 5 for features.
        if (features) payload[total - 2] = 0x9f;
        assert(write(sockets[1], &done, sizeof(done)) == sizeof(done));
        if (slot) assert(!pthread_join(fg, NULL));
        wait_for_worker();
        assert(g_npu_out_valid && g_npu_out_source == ticket && g_npu_out_ns == g_npu_fold_ns[slot]);
        if (!slot) {
            // A duplicate completion must not publish a second RUN.
            vkp_effects_input_complete(input);
            wait_for_worker();
            assert(g_npu_out_valid && g_npu_out_source == ticket);
        }
        const uint8_t *out = g_npu_out_ptr[g_npu_out_ready_idx];
        assert(out[0] == ticket && out[total-1] == ticket);
#if JSR_DIRECT_R8
        const int active = g_npu_out_ready_idx;
        assert(g_r8.conflicts == 2 && g_r8.cell[active] == !!done.pad);
        // A new publication must preserve the previous draw during repeats.
        if (previous >= 0) {
            assert(g_r8_slot == previous && g_npu_out_ptr[previous][0] == ticket - 1);
        }
        pthread_mutex_lock(&g_npu_mu);
        jsr_r8_select_locked(active, ticket + 1);
        pthread_mutex_unlock(&g_npu_mu);
        assert(g_r8_slot == (done.pad ? active : -1));
        if (done.pad) assert(g_r8.reader[active] == ticket + 1);
        previous = g_r8_slot;
#endif
        assert(g_npu_out_side == (uint32_t)side && g_npu_out_iw == g_npu_buf_iw &&
               g_npu_out_ih == g_npu_buf_ih && g_npu_out_ow == g_npu_buf_ow && g_npu_out_oh == g_npu_buf_oh);
        if (features) assert(!memcmp(out, payload, total));
        else if (!JSR_DIRECT_R8 && done.pad) assert(out[side] == ticket && out[1920] == 0xae);
        else assert(out[side] == 0xae && out[1920] == ticket);
    }

    if (side == ZSR_KNOTS) {
        assert(!q.busy && !g_knot_wait_failed && atomic_load(&knot_waits) == 2);
        vkp_effects_knot_queue(NULL);
    }

    // The presenter can leave early. The HTP worker alone releases the
    // loan. No timeout, second dispatch, or discontinuity may steal it.
    g_npu_paired = 1;
    pthread_mutex_lock(&g_npu_mu);
    g_jsr_receipt.game_pid = 71;
    jsr_pair_budget_locked(1, 18);
    assert(g_jsr_receipt.interval_us == 20833 && g_budget_ticket == 18);
    pthread_mutex_unlock(&g_npu_mu);
    g_npu_fold_ns[0] = jsr_now_ns() - 30000000ull;
    assert(!jsr_wait_current(18, 0, g_npu_fold_ns[0]));
    assert(!jsr_wait_current(18, 0, jsr_now_ns() + 5000000ull));
    struct zsr_npu_msg late = next_message(ZSR_MSG_RUN);
    assert(late.seq == 14 && late.pad == ZSR_CELLS);
    pthread_mutex_lock(&g_npu_mu);
    assert(!g_current_waiting && g_npu_claimed[0] == 18 && g_npu_req_pending);
    uint64_t before = jsr_now_ns();
    jsr_priority_note_locked(1, 18, before, before + 6200000);
    pthread_mutex_unlock(&g_npu_mu);
    assert(!jsr_priority_result(18, 0));
    assert(g_priority.pending);
    g_npu_source = 18;
    jsr_npu_discontinuity();
    assert(!g_priority.ticket);
    pthread_mutex_lock(&g_npu_mu);
    jsr_priority_note_locked(2, 22, before, before + 12500000);
    pthread_mutex_unlock(&g_npu_mu);
    assert(!jsr_wait_current(22, 0, jsr_now_ns() + 100000000ull));
    assert(!jsr_wait_current(21, 1, jsr_now_ns() + 100000000ull));
    late.type = ZSR_MSG_DONE;
    assert(write(sockets[1], &late, sizeof(late)) == sizeof(late));
    wait_for_worker();
    assert(g_npu_out_source == 18 && g_npu_source == 21 && !g_npu_uploaded);
    assert(g_priority.pending && g_priority.ticket == 22);
    assert(!jsr_pair_valid(g_npu_delay.display, g_npu_out_source, jsr_now_ns(), g_npu_out_ns));

    // A delayed completion still feeds an adaptive receipt. Scene changes
    // cannot transfer the adjusted interval between games.
    pthread_mutex_lock(&g_npu_mu);
    jsr_pair_budget_locked(1, 20);
    assert(g_jsr_receipt.interval_us == 22083 && g_budget_ticket == 20);
    g_jsr_receipt.game_pid = 72;
    jsr_pair_budget_locked(1, 21);
    assert(g_jsr_receipt.interval_us == 20833 && g_budget_ticket == 21);
    jsr_pair_budget_locked(0, 22);
    assert(!g_budget_ticket && !g_budget_pid);
    pthread_mutex_unlock(&g_npu_mu);

    // A subsequent current-source ticket wakes on the published result.
    g_npu_fold_ns[0] = jsr_now_ns();
    pthread_t waiting;
    assert(!pthread_create(&waiting, NULL, accept_current, (void*)(uintptr_t)22));
    struct zsr_npu_msg current = next_message(ZSR_MSG_RUN);
    assert(current.seq == 15 && current.pad == ZSR_CELLS);
    current.type = ZSR_MSG_DONE;
    memset(shared + m.raw_out_off, 22, total);
    assert(write(sockets[1], &current, sizeof(current)) == sizeof(current));
    assert(!pthread_join(waiting, NULL));
    wait_for_worker();
    assert(g_npu_out_valid && g_npu_out_source == 22 && !g_current_waiting);
    assert(!g_priority.pending && g_priority.ticket == 22);
    assert(!g_current_ticket && g_current_finished_ns >= g_npu_fold_ns[0] && g_budget_us == 20833);
    assert(g_npu_out_ptr[g_npu_out_ready_idx][total - 1] == 22);

    // Shut down while a paired job still owns the buffer, withhold DONE
    // and restart immediately at another geometry.
    if (timeline) {
        exercise_timeline(shared + m.raw_out_off, total);
        blocked_timeline();
    } else {
        reserve(24);
        pthread_t pending;
        assert(!pthread_create(&pending, NULL, complete_pair, (void*)(uintptr_t)24));
        next_message(ZSR_MSG_RUN);
        jsr_npu_stop();
        assert(!pthread_join(pending, NULL));
    }
    wait_for_worker();
    assert(!g_npu_out_valid && !g_npu_thr_alive && !g_npu_last_conn_ns);
    assert(!g_priority.ticket);
    record_input(input, 25, bytes, 0);
    submit_input(input);
    g_npu_paired = 0;
    vkp_effects_input_complete(input);
    wait_for_worker();
    assert(!read(sockets[1], &m, sizeof(m)));
    close(sockets[1]);
    assert(!munmap(shared, m.mem_size));
    for (int i=0; i<2; ++i) {
        free(g_npu_in_ptr[i]); g_npu_in_ptr[i]=NULL;
        free(g_npu_out_ptr[i]); g_npu_out_ptr[i]=NULL;
    }
}

/* Exercise actual joins and submissions with a simulated render clock.
 * Every held request releases its slot without opening the HTP socket. */
static void knot_input(uint64_t now, int w, int start, int hello) {
    atomic_store(&mock_now, now);
    if (start) {
        g_npu_buf_iw = w;
        assert(jsr_npu_start());
    }
    pthread_mutex_lock(&g_npu_mu);
    assert(jsr_npu_reserve_slot_locked(84, 0));
    assert(jsr_npu_submit_slot_locked(84, 0));
    pthread_mutex_unlock(&g_npu_mu);
    wait_for_worker();
    assert(!g_npu_out_valid && !g_npu_uploaded);
    if (hello) {
        struct zsr_npu_msg m = next_message(ZSR_MSG_HELLO);
        assert(m.side == ZSR_KNOTS && m.in_w == (unsigned)w && m.seq == (unsigned)g_npu_knot_pct);
    } else {
        struct pollfd p = {sockets[1], POLLIN, 0};
        assert(poll(&p, 1, 0) == 0);
    }
}

static void history_after_resize(void) {
    const uint64_t start = 2000000000ull, ms = 1000000ull;
    atomic_store(&mock_now, start);
    for (unsigned stay = 1; stay < JITTER_SHM_RING; ++stay) {
        assert(!jsr_knot_resizing(0, 1, 1280, 720, 1920, 1080));
        for (unsigned i = 0; i < stay; ++i)
            assert(!jsr_knot_resizing(1, 1, 1280, 720, 1920, 1080));
        /* The burst lasts one to seven frames per extent. Cover a change
         * to the input and then one to just the output surface. */
        for (int ow = 1920; ow >= 1919; --ow) {
            for (unsigned i = 0; i < stay; ++i)
                assert(jsr_knot_resizing(1, 1, 1281, 720, ow, 1080));
        }
        for (unsigned i = stay; i < JITTER_SHM_RING; ++i)
            assert(!jsr_knot_resizing(1, 1, 1281, 720, 1919, 1080));
        assert(jsr_knot_resizing(1, 1, 1281, 721, 1919, 1080));
        assert(!jsr_knot_resizing(1, 1, 1281, 721, 1919, 1080));
    }
    /* History can start on the second frame while HTP is still waiting. */
    g_npu_knot_pct = 0;
    g_knot_active_ns = g_knot_launch_ns = 0;
    g_knot_stable_ns = g_knot_extent.until;
    assert(jsr_knot_open_after(start+16*ms) == start+100*ms);
    assert(!g_knot_stable_ns);
    assert(jsr_knot_resizing(1, 0, 1281, 721, 1919, 1080));
    atomic_store(&mock_now, start+100*ms);
    /* Three draws so far. At low rates the timer can expire long
     * before the replacement graph has enough matching draws. */
    for (unsigned draw = 4; draw < JITTER_SHM_RING; ++draw)
        assert(jsr_knot_resizing(1, 0, 1281, 721, 1919, 1080) && jsr_knot_waiting());
    assert(!jsr_knot_resizing(1, 0, 1281, 721, 1919, 1080));
    assert(!jsr_knot_waiting());
    atomic_store(&mock_now, start+1100*ms);
    assert(!jsr_knot_resizing(1, 1, 1280, 720, 1920, 1080));
    atomic_store(&mock_now, start);
    assert(!jsr_knot_resizing(1, 1, 1280, 720, 1920, 1079));
    atomic_store(&mock_now, 0);
    g_knot_active_ns = 0;
    g_npu_knot_pct = -1;
}

/* A load stall can consume the 100 ms timer on the second draw.
 * Check both gates. History can advance while the worker waits.
 * Even a request forced through the worker must not open a graph. */
static void slow_resize(void) {
    const uint64_t start = 2000000000ull, ms = 1000000ull;
    for (int temporal = 0; temporal <= 1; ++temporal) {
        g_knot_launch_ns = g_knot_active_ns = 0;
        g_npu_knot_pct = 0;
        g_npu_buf_ih = 720;
        g_npu_buf_ow = 1920;
        g_npu_buf_oh = 1080;
        atomic_store(&allow_lease, 1);
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets));
        atomic_store(&mock_now, start);
        assert(!jsr_knot_resizing(0, temporal, 1280, 720, 1920, 1080));
        assert(!jsr_knot_resizing(1, temporal, 1280, 720, 1920, 1080));
        assert(jsr_knot_resizing(1, temporal, 1281, 720, 1920, 1080));
        g_knot_stable_ns = g_knot_extent.until;
        for (unsigned draw = 2; draw <= JITTER_SHM_RING; ++draw) {
            const uint64_t now = start + (130 + 42 * (draw - 2)) * ms;
            atomic_store(&mock_now, now);
            assert(jsr_knot_resizing(1, temporal, 1281, 720, 1920, 1080) ==
                   (!temporal && draw < JITTER_SHM_RING));
            assert(jsr_knot_waiting() == (draw < JITTER_SHM_RING));
            knot_input(now, 1281, draw == 2, draw == JITTER_SHM_RING);
            assert(g_knot_launch_ns == (draw == JITTER_SHM_RING ? now : 0));
        }
        jsr_npu_stop();
        close(sockets[1]);
    }
    assert(!jsr_knot_resizing(0, 0, 1280, 720, 1920, 1080));
    assert(!jsr_knot_waiting());
    g_npu_knot_pct = -1;
}

static void rapid_resize(void) {
    const uint64_t start = 2000000000ull, ms = 1000000ull;
    g_knot_launch_ns = g_knot_active_ns = 0;
    g_npu_knot_pct = 0;
    g_npu_buf_ih = 720;
    g_npu_buf_ow = 1920;
    g_npu_buf_oh = 1080;
    atomic_store(&allow_lease, 1);
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets));
    knot_input(start, 1280, 1, 1);
    jsr_npu_stop();
    close(sockets[1]);
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets));
    for (int i = 1; i <= 70; i++) {
        knot_input(start+17*ms*i, 1280+(i&1), 1, 0);
        jsr_npu_stop();
    }
    knot_input(start+1200*ms, 1279, 1, 0);
    knot_input(start+1299*ms, 1279, 0, 0);
    knot_input(start+1300*ms, 1279, 0, 1);
    jsr_npu_stop();
    close(sockets[1]);
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets));
    g_npu_knot_pct = 35;
    knot_input(start+1310*ms, 1279, 1, 0);
    knot_input(start+1799*ms, 1279, 0, 0);
    knot_input(start+1800*ms, 1279, 0, 1);
    /* The first transient size after a long steady stretch must not
     * start a graph. The last input was only one frame ago. */
    knot_input(start+2880*ms, 1279, 0, 0);
    jsr_npu_stop();
    close(sockets[1]);
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets));
    knot_input(start+2897*ms, 1280, 1, 0);
    knot_input(start+2996*ms, 1280, 0, 0);
    knot_input(start+2997*ms, 1280, 0, 1);
    jsr_npu_stop();
    close(sockets[1]);
    g_npu_knot_pct = -1;
    assert(!jsr_knot_open_after(start+3010*ms));
    g_npu_knot_pct = 10;
    assert(!jsr_knot_open_after(start+4000*ms));
    /* A late launch after a long gap still owns its launch budget. */
    g_knot_launch_ns = start+4100*ms;
    assert(jsr_knot_open_after(start+4200*ms) == start+4600*ms);
}

static void private_transfer(void) {
    for (int temporal = 0; temporal <= 1; ++temporal) {
        g_jsr_cfg.temporal = temporal;
        g_jsr_cfg.sharp = .4f;
        g_jsr_cfg.npu_knots = 1;
        const int pct = jsr_knot_sharpness();
        assert(pct == (temporal ? 0 : 40));
        assert(jsr_knot_import_allowed(pct, 0, 0));
        assert(!jsr_knot_import_allowed(pct, 0, VK_QUEUE_FAMILY_IGNORED));
        assert(!jsr_knot_import_allowed(pct, 1, 0));
        g_npu_direct_fg = 1;
        assert(!jsr_knot_import_allowed(pct, 0, 0));
        g_npu_direct_fg = 0;
        g_jsr_cfg.npu_knots = 0;
        assert(jsr_knot_sharpness() == -1);
        assert(!jsr_knot_import_allowed(jsr_knot_sharpness(), 0, 0));
    }
    g_jsr_cfg.temporal = 0;
    g_jsr_cfg.sharp = 0.f;
}

static void fold_admission(void) {
    const uint64_t start = 2000000000ull, period = 25000000, budget = 6200000;
    jsr_before_generation(period);
    pthread_mutex_lock(&g_npu_mu);
    jsr_priority_note_locked(0, 9, start, start + budget);
    assert(!g_priority.ticket);
    jsr_priority_note_locked(2, 10, start, start + 14600001);
    assert(!g_priority.ticket);
    jsr_priority_note_locked(2, 11, start, start + budget);
    assert(!jsr_priority_until(g_priority, start - 1, period));
    assert(jsr_priority_until(g_priority, start, period) == start + budget);
    assert(!jsr_priority_until(g_priority, start + budget, period));
    assert(!jsr_priority_until(g_priority, start + period, period));
    jsr_priority_return_locked(11);
    assert(!jsr_priority_until(g_priority, start + 1, period));
    uint64_t second = start + period;
    jsr_priority_note_locked(2, 12, second, second + budget);
    jsr_priority_return_locked(11);
    assert(g_priority.pending);
    jsr_priority_return_locked(12);
    uint64_t expected = second + period;
    assert(!jsr_priority_until(g_priority, expected - 3200001, period));
    assert(jsr_priority_until(g_priority, expected - 3200000, period) == expected + 650000);
    assert(!jsr_priority_until(g_priority, expected + 650000, period));
    assert(!jsr_priority_until(g_priority, expected, period + 1250001));
    assert(!jsr_priority_until(g_priority, expected, 0));
    jsr_priority_note_locked(1, 13, expected, expected + budget);
    assert(!jsr_priority_until(g_priority, expected + period, period));
    jsr_priority_note_locked(2, 17, expected + period, expected + period + budget);
    assert(!g_priority.interval);
    pthread_mutex_unlock(&g_npu_mu);
    assert(!jsr_priority_result(17, 0) && !g_priority.pending);
    uint64_t now = jsr_now_ns();
    pthread_mutex_lock(&g_npu_mu);
    jsr_priority_note_locked(1, 18, now, now + 1000000);
    pthread_mutex_unlock(&g_npu_mu);
    jsr_before_generation(period);
    assert(jsr_now_ns() >= now + 1000000 && g_priority.pending);
    jsr_npu_discontinuity();
    assert(!g_priority.ticket);
}

int main(void) {
    fold_admission();
    history_after_resize();
    private_transfer();
    for (unsigned bits = 0; bits < 64; ++bits) {
        g_jsr_cfg.early_fold = !!(bits & 1);
        g_jsr_cfg.same_source = !!(bits & 2);
        g_jsr_cfg.async_source = !!(bits & 32);
        g_npu_direct_fg = !!(bits & 4);
        g_npu_direct = bits & 8 ? test_tail : VK_NULL_HANDLE;
        const int timing = (bits & 31) == 31 ? (bits & 32 ? 2 : 1) : 0;
        assert(jsr_source_mode(!!(bits & 16), test_tail) == timing);
        assert(!jsr_source_mode(1, VK_NULL_HANDLE));
    }
    g_jsr_cfg.early_fold = g_jsr_cfg.same_source = g_jsr_cfg.async_source = g_npu_direct_fg = 0;
    g_npu_direct = VK_NULL_HANDLE;
    exercise(3, 0);
    assert(atomic_load(&retired) == 1);
    if (!JSR_DIRECT_R8) exercise(ZSR_FEATURES, 1);
    exercise(4, 0);
    assert(atomic_load(&retired) == (JSR_DIRECT_R8 ? 2 : 3));
    if (!JSR_DIRECT_R8) {
        exercise(3, 1);
        exercise(4, 1);
        assert(atomic_load(&retired) == 5);
        exercise(ZSR_KNOTS, 0);
        assert(atomic_load(&retired) == 6);
        slow_resize();
        rapid_resize();
    }
}
