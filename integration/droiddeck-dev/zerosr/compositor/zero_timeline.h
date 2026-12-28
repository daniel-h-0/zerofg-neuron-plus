/* Optional same-source handoff. Included by jitter_npu_grid.h.
 *
 * The renderer owns queue submission and resource lifetime. The observer
 * may wait on the luma fence and signal one timeline value. Only the SR
 * thread may read the claimed input or issue HTP requests. The observer
 * never calls into the DSP and need not wait for a late RPC to return. */
#ifndef DD_ZERO_TIMELINE_H
#define DD_ZERO_TIMELINE_H

static int jsr_wait_current_claimed(uint64_t ticket, int wr, uint64_t deadline, int reserved);
static uint8_t *jsr_readback_buffer(VkBuffer *, VkDeviceMemory *, VkDeviceSize,
                                    VkBufferUsageFlags, int, int *, int *);

enum { JSR_SOURCE_OFFSET = 128, JSR_SOURCE_SLOTS = 2 };
struct jsr_source_buffer {
    VkBuffer buffer;
    VkDeviceMemory memory;
    uint8_t *map;
    uint64_t reader; /* full queue serial, independent of the number of flights */
    uint64_t source;
    int applied;
};
struct jsr_source_job {
    uint64_t source, deadline, value;
    VkFence ready;
    int input, output;
};
static struct {
    pthread_t thread;
    int alive, disabled;
    VkSemaphore semaphore;
    PFN_vkSignalSemaphore signal;
    PFN_vkGetSemaphoreCounterValue counter;
    PFN_vkCmdDrawIndirect draw;
    struct jsr_source_buffer slot[JSR_SOURCE_SLOTS];
    /* From here down, changes while running require g_npu_mu. */
    struct jsr_source_job job;
    int stop, active, open, writing, written;
    uint64_t loan;
    VkResult fault;
    uint64_t issued, applied, missed;
} g_async;
static pthread_cond_t g_async_done = PTHREAD_COND_INITIALIZER;
/* Renderer only. Accept the negotiated device feature, never just support. */
static int g_async_supported;
static VkBuffer g_async_draw;
static int g_async_slot;
static struct {
    uint64_t source;
    int slot;
#ifdef ZERO_LIVE_METRICS
    unsigned iw, ih, ow, oh, route, flags;
    int locked, detail, publish;
#endif
} g_async_pending;

/* Reserve the destination only after the DSP has already returned.
 * An expired loan must never spill into either ordinary upload buffer. */
static uint8_t *jsr_source_copy_locked(uint64_t ticket, uint8_t *ordinary) {
    if (g_async.loan != ticket) return ordinary;
    if (!g_async.active || !g_async.open || g_async.job.source != ticket) return NULL;
    /* The worker can reacquire the mutex before the observer wakes on
     * timeout. Do not start a multi-megabyte copy the draw cannot use. */
    if (jsr_now_ns() >= g_async.job.deadline) return NULL;
    g_async.writing = 1;
    return g_async.slot[g_async.job.output].map + JSR_SOURCE_OFFSET;
}

static int jsr_source_written_locked(uint64_t ticket, int ok) {
    if (g_async.loan != ticket) return 0;
    g_async.loan = 0;
    if (g_async.writing && g_async.job.source == ticket) {
        g_async.writing = 0;
        g_async.written = ok;
        pthread_cond_broadcast(&g_async_done);
    }
    return 1;
}

/* Stop before any unbounded device idle. A failed host signal cannot
 * strand the renderer in a Vulkan wait. DD already quarantines unknown
 * completion and owns device loss recovery. No DSP lock is taken here. */
VkResult vkp_effects_source_drain(void) {
    if (!g_async.alive) return g_async.fault;
    pthread_mutex_lock(&g_npu_mu);
    while (g_async.active) pthread_cond_wait(&g_async_done, &g_npu_mu);
    VkResult rc = g_async.fault;
    pthread_mutex_unlock(&g_npu_mu);
    return rc;
}

/* Only the renderer calls zero_live_sr. Reap actual decisions, never
 * count the optimistic first draw, and preserve the exact repeat result. */
static void jsr_source_collect(void) {
    if (!g_async_pending.source) return;
    pthread_mutex_lock(&g_npu_mu);
    if (g_async.active) {
        pthread_mutex_unlock(&g_npu_mu);
        return;
    }
    const struct jsr_source_buffer *slot = &g_async.slot[g_async_pending.slot];
    const int used = !g_async.fault && slot->source == g_async_pending.source && slot->applied;
    pthread_mutex_unlock(&g_npu_mu);
    if (used) {
        ++g_jsr_frames_grid;
        if (g_npu_delay.display.source == g_async_pending.source) g_npu_uploaded = g_async_pending.source;
    }
#ifdef ZERO_LIVE_METRICS
    if (g_async_pending.publish)
        zero_live_sr(g_async_pending.iw, g_async_pending.ih, g_async_pending.ow, g_async_pending.oh,
                     g_async_pending.route, g_async_pending.flags, used,
                     g_async_pending.locked, g_async_pending.detail);
    g_async_pending.publish = 0;
#endif
    g_async_pending.source = 0;
}

static VkResult jsr_source_signal(uint64_t value) {
    const VkSemaphoreSignalInfo info = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO,
        .semaphore = g_async.semaphore, .value = value};
    VkResult rc = g_async.signal(g_dev, &info);
    if (rc == VK_ERROR_OUT_OF_HOST_MEMORY || rc == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        /* Only one writer. Never submit the same value twice if the driver
         * advanced it despite the failure. Allow one bounded retry. */
        uint64_t observed = 0;
        const VkResult read = g_async.counter(g_dev, g_async.semaphore, &observed);
        if (read != VK_SUCCESS) return read;
        rc = observed >= value ? VK_SUCCESS : g_async.signal(g_dev, &info);
    }
    return rc;
}

static void *jsr_source_observer(void *unused) {
    (void)unused;
    pthread_mutex_lock(&g_npu_mu);
    for (;;) {
        while (!g_async.active && !g_async.stop) pthread_cond_wait(&g_async_done, &g_npu_mu);
        if (!g_async.active) break;
        const struct jsr_source_job job = g_async.job;
        const int stopping = g_async.stop;
        pthread_mutex_unlock(&g_npu_mu);

        const uint64_t start = jsr_now_ns();
        int hit = !stopping && start < job.deadline &&
            g_vk.WaitForFences(g_dev, 1, &job.ready, VK_TRUE, job.deadline - start) == VK_SUCCESS &&
            jsr_wait_current_claimed(job.source, job.input, job.deadline, 1);

        pthread_mutex_lock(&g_npu_mu);
        g_async.open = 0;
        if (!(g_npu_req_pending && g_npu_req_source == job.source)) {
            jsr_priority_return_locked(job.source);
            jsr_npu_release_slot_locked(job.source, job.input);
        }
        /* A mapped CPU unpack may already have begun. This wait covers
         * only that copy. RPC and VTCM ownership were returned before it. */
        while (g_async.writing) pthread_cond_wait(&g_async_done, &g_npu_mu);
        hit = hit && g_async.written && !g_async.stop;
        struct jsr_source_buffer *dst = &g_async.slot[job.output];
        const VkDrawIndirectCommand draws[] = {{4, !!hit, 0, 0}, {4, !hit, 0, 0}};
        memcpy(dst->map, draws, sizeof(draws));
        dst->source = job.source;
        dst->applied = hit;
        pthread_mutex_unlock(&g_npu_mu);

        const VkResult rc = jsr_source_signal(job.value);
        pthread_mutex_lock(&g_npu_mu);
        if (rc != VK_SUCCESS) g_async.fault = rc;
        if (hit && rc == VK_SUCCESS) ++g_async.applied;
        else ++g_async.missed;
        g_async.active = 0;
        pthread_cond_broadcast(&g_async_done);
    }
    pthread_mutex_unlock(&g_npu_mu);
    return NULL;
}

/* Do not destroy readers on a live route switch. Their serials and
 * semaphore stay valid until the renderer retires all input buffers. */
static void jsr_source_stop(void) {
    if (!g_async.alive) return;
    pthread_mutex_lock(&g_npu_mu);
    g_async.stop = 1;
    pthread_cond_broadcast(&g_async_done);
    pthread_mutex_unlock(&g_npu_mu);
    pthread_join(g_async.thread, NULL);
    g_async.alive = 0;
    jsr_source_collect();
    if (g_async.fault != VK_SUCCESS)
        droiddeck_log("effects", "ZeroSR host signal failed (%d)", (int)g_async.fault);
}

static void jsr_source_destroy(void) {
    jsr_source_stop();
    for (int i = 0; i < JSR_SOURCE_SLOTS; ++i) {
        struct jsr_source_buffer *s = &g_async.slot[i];
        if (s->map) g_vk.UnmapMemory(g_dev, s->memory);
        if (s->buffer) g_vk.DestroyBuffer(g_dev, s->buffer, NULL);
        if (s->memory) g_vk.FreeMemory(g_dev, s->memory, NULL);
    }
    if (g_async.semaphore) g_vk.DestroySemaphore(g_dev, g_async.semaphore, NULL);
    pthread_mutex_lock(&g_npu_mu);
    memset(&g_async, 0, sizeof(g_async));
    pthread_mutex_unlock(&g_npu_mu);
    g_async_draw = VK_NULL_HANDLE;
}

static int jsr_source_ensure(void) {
    if (g_async.alive) return 1;
    if (g_async.disabled || g_async.fault) return 0;
    if (!g_async_supported || JSR_DIRECT_R8 || !g_vk.GetDeviceProcAddr) goto disable;
    if (!g_async.semaphore) {
        g_async.signal = (PFN_vkSignalSemaphore)g_vk.GetDeviceProcAddr(g_dev, "vkSignalSemaphore");
        g_async.counter = (PFN_vkGetSemaphoreCounterValue)g_vk.GetDeviceProcAddr(g_dev, "vkGetSemaphoreCounterValue");
        g_async.draw = (PFN_vkCmdDrawIndirect)g_vk.GetDeviceProcAddr(g_dev, "vkCmdDrawIndirect");
        if (!g_async.signal || !g_async.counter || !g_async.draw) goto disable;
        const VkSemaphoreTypeCreateInfo type = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE};
        const VkSemaphoreCreateInfo info = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
        VkSemaphore timeline;
        if (g_vk.CreateSemaphore(g_dev, &info, NULL, &timeline) != VK_SUCCESS) goto disable;
        g_async.semaphore = timeline;
        /* These slots share the worker geometry. A resize retires their GPU
         * readers and joins the worker before jsr_npu_buffers_destroy frees
         * them. Features occupy eight bytes per source pixel, including on
         * panels where a fixed model would return a smaller R8 plane. */
        const VkDeviceSize bytes = JSR_SOURCE_OFFSET +
            zsr_raw_bytes(g_npu_buf_iw, g_npu_buf_ih, g_npu_buf_ow, g_npu_buf_oh);
        for (int i = 0; i < JSR_SOURCE_SLOTS; ++i) {
            struct jsr_source_buffer *s = &g_async.slot[i];
            s->map = jsr_readback_buffer(&s->buffer, &s->memory, bytes,
                VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0, NULL, NULL);
            if (!s->map) goto disable;
            memset(s->map, 128, bytes);
        }
    }
    g_async.stop = 0;
    if (pthread_create(&g_async.thread, NULL, jsr_source_observer, NULL)) {
        /* A restarted observer may still have old GPU readers. */
        if (g_async.issued) {
            g_async.disabled = 1;
            return 0;
        }
        goto disable;
    }
    g_async.alive = 1;
    return 1;
disable:
    jsr_source_destroy();
    g_async.disabled = 1;
    droiddeck_log("effects", "ZeroSR async_source unavailable, using current-source host wait");
    return 0;
}

/* The prefix was successfully submitted. Add a wait only after a live
 * observer has reserved the input and an idle upload destination. A
 * rejected reservation never installs a wait on the tail. */
static int jsr_source_schedule(VkCommandBuffer tail, VkFence ready, struct jsr_sample draw,
                               int wr, uint64_t deadline) {
    if (!g_async.alive || jsr_now_ns() >= deadline) return 0;
    jsr_source_collect();
    if (g_async_pending.source) return 0;
    int result = 0;
    pthread_mutex_lock(&g_npu_mu);
    if (g_async.stop || g_async.active || g_async.fault || g_npu_req_pending ||
        g_current_waiting || g_async.issued == UINT64_MAX ||
        !jsr_npu_reserve_slot_locked(draw.source, wr)) goto out;
    const uint64_t next = g_async.issued + 1;
    for (int n = 0; n < JSR_SOURCE_SLOTS; ++n) {
        const int i = (int)((g_async.issued + n) % JSR_SOURCE_SLOTS);
        struct jsr_source_buffer *slot = &g_async.slot[i];
        if (!vkp_pass_wait_source(tail, g_async.semaphore, next, &slot->reader)) continue;
        g_async_draw = slot->buffer;
        g_async_slot = i;
        g_async_pending.source = draw.source;
        g_async_pending.slot = i;
        g_async.open = g_async.active = 1;
        g_async.written = 0;
        g_async.issued = next;
        g_async.job = (struct jsr_source_job){draw.source, deadline, next, ready, wr, i};
        pthread_cond_signal(&g_async_done);
        result = 1;
        break;
    }
    if (!result) jsr_npu_release_slot_locked(draw.source, wr);
out:
    pthread_mutex_unlock(&g_npu_mu);
    if (result && g_async.issued == 1)
        droiddeck_log("effects", "ZeroSR async_source active for paired submissions");
    return result;
}

#endif
