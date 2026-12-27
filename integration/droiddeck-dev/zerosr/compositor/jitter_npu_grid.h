/*
 * Asynchronous Hexagon HTP features or fixed ZeroSR15/ZeroSR20 cells
 * (`grid=npu`) feeding an R8 image or a direct R8 texel buffer.
 *
 * The GPU folds BT.709 luma into two host-visible buffers. The SR thread
 * reads a buffer after GPU completion and publishes features or a correction
 * through a staging VkBuffer or a private DMA-BUF. Missing and late jobs leave the correction
 * disabled. Qualcomm libraries are loaded only in the worker process.
 */
#ifndef THOR_JITTER_NPU_GRID_H
#define THOR_JITTER_NPU_GRID_H

#include <pthread.h>
#include "luma_fold_comp.h"
#include "zsr_npu_proto.h"
#include "zsr_unfold.h"
#include "zero_transport.h"
#include "framegen_neuron.h"
#ifdef VKP_KNOT_IMPORT
#include "zsr_knot_buffer.h"
#endif

struct pc_luma_fold {
    int32_t in_size[2];
    int32_t linear_luma;
};

static VkDescriptorSetLayout g_fold_dsl = VK_NULL_HANDLE;
static VkPipelineLayout g_fold_pl = VK_NULL_HANDLE;
static VkPipeline g_fold_pipe = VK_NULL_HANDLE;
static VkDescriptorSet g_fold_ds[JSR_HIST_N][2];

static VkBuffer g_npu_in_buf[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static VkDeviceMemory g_npu_in_mem[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static uint8_t *g_npu_in_ptr[2] = { NULL, NULL };

static VkBuffer g_npu_out_buf[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static VkDeviceMemory g_npu_out_mem[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static uint8_t *g_npu_out_ptr[2] = { NULL, NULL };
/* On Android this experiment is available only in the offscreen
 * replay. The Linux host tests never link the Android transport. */
#if defined(ZERO_HTP_DIRECT_R8) && ZERO_HTP_DIRECT_R8 && !defined(DD_ZERO_PRIVATE) && \
    (!defined(__ANDROID__) || defined(DD_ZERO_REPLAY))
#define JSR_DIRECT_R8 1
#include "jsr_r8.h"
#else
#define JSR_DIRECT_R8 0
#endif

/* Owned by this set of buffers. The worker never reads mutable settings. */
static int g_npu_knot_pct = -1;
static int g_npu_buf_iw = 0, g_npu_buf_ih = 0, g_npu_buf_ow = 0, g_npu_buf_oh = 0;

/* Worker thread state */
static pthread_mutex_t g_npu_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_npu_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t g_npu_done_cv = PTHREAD_COND_INITIALIZER;
static pthread_t g_npu_thr;
static int g_npu_thr_alive = 0;
static int g_npu_thr_stop = 0;

static int g_npu_req_pending = 0;
static int g_npu_req_iw = 0, g_npu_req_ih = 0, g_npu_req_ow = 0, g_npu_req_oh = 0;

static int g_npu_out_ready_idx = 0;
static int g_npu_out_valid = 0;
static int g_npu_allow_import, g_npu_out_imported;
static int g_npu_out_iw = 0, g_npu_out_ih = 0, g_npu_out_ow = 0, g_npu_out_oh = 0;
static uint32_t g_npu_out_side = 0;
static uint32_t g_npu_last_exec_us = 0;
static uint64_t g_npu_frames_ok = 0;
static uint64_t g_npu_last_conn_ns = 0;
static uint64_t g_npu_source, g_npu_fold_ns[2];
static uint64_t g_npu_req_source, g_npu_req_ns, g_npu_out_source, g_npu_out_ns;
static uint64_t g_npu_uploaded;
static struct jsr_delay g_npu_delay;
static VkCommandBuffer g_npu_command;
static VkCommandBuffer g_npu_direct;
static int g_npu_direct_fg;
static uint64_t g_npu_recorded;
static int g_npu_paired;
/* Continuity of a guarded GPU resolve is independent of NPU fold
 * tickets. A high-bit token cannot lease a buffer or issue a receipt. */
static VkCommandBuffer g_commit_command;
static uint64_t g_commit_display = 1ull << 63;
static int g_npu_same, g_npu_same_logged;
/* Use a dedicated monotonic clock on all supported Android API levels.
 * Lifetime and locking match the other process-local condition variables. */
static pthread_cond_t g_current_done;
static int g_current_initialized, g_current_waiting;
static uint64_t g_current_ticket, g_current_finished_ns;
static void jsr_same_motion(VkCommandBuffer cmd);
/* Protected by g_npu_mu. An input slot cannot be recorded again while
 * a submitted Neuron job or an HTP reader still owns it. */
static uint64_t g_npu_claimed[2];
static uint64_t g_budget_ticket;
static uint32_t g_budget_pid, g_budget_us;
static uint64_t g_npu_dsp_returned;
static int g_npu_missed[2], g_npu_consumed[2];
static uint64_t g_npu_last_skip, g_npu_skips;
static int g_npu_req_slot = -1;
static int g_npu_in_cached[2], g_npu_in_invalidate[2];
static PFN_vkInvalidateMappedMemoryRanges g_npu_invalidate;

/* A paired generation call holds the DSP until the whole call returns.
 * Let a submitted current-source fold go first when the preceding
 * generation input becomes ready just before the fold. This is advisory:
 * no DSP work, command, buffer or source is owned by this notice. */
static struct jsr_priority {
    uint64_t ticket, start, deadline, interval;
    int pending, forecast;
} g_priority;
static pthread_cond_t g_priority_changed;
static int g_priority_initialized;

/* All notice state and the condition variable are protected by g_npu_mu. */
static void jsr_priority_clear_locked(void) {
    g_priority = (struct jsr_priority){0};
    if (g_priority_initialized) pthread_cond_broadcast(&g_priority_changed);
}

static void jsr_priority_note_locked(int mode, uint64_t ticket, uint64_t start, uint64_t deadline) {
    if (!mode || !ticket || start >= deadline || deadline - start > 14600000ull) {
        if (g_priority.ticket) jsr_priority_clear_locked();
        return;
    }
    if (!g_priority_initialized) {
        pthread_condattr_t attr;
        if (pthread_condattr_init(&attr)) return;
        g_priority_initialized = !pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) &&
                                 !pthread_cond_init(&g_priority_changed, &attr);
        pthread_condattr_destroy(&attr);
        if (!g_priority_initialized) return;
    }
    const uint64_t period = g_priority.ticket && g_priority.ticket + 1 == ticket && start > g_priority.start
                          ? start - g_priority.start : 0;
    g_priority = (struct jsr_priority){ticket, start, deadline, period, 1, mode == 2};
    pthread_cond_broadcast(&g_priority_changed);
}

static void jsr_priority_return_locked(uint64_t ticket) {
    if (g_priority.pending && ticket == g_priority.ticket) {
        g_priority.pending = 0;
        pthread_cond_broadcast(&g_priority_changed);
    }
}

/* Prefix failure / refused reservation. A dispatch already accepted by
 * the worker owns its own return notice, even when the presenter leaves. */
static int jsr_priority_result(uint64_t ticket, int accepted) {
    if (!accepted) {
        pthread_mutex_lock(&g_npu_mu);
        if (!g_npu_req_pending || g_npu_req_source != ticket)
            jsr_priority_return_locked(ticket);
        pthread_mutex_unlock(&g_npu_mu);
    }
    return accepted;
}

/* Forecast only at a regular, supported source cadence. Stop waiting
 * 0.65 ms past the expected arrival if no fold has actually been queued.
 * A late or missing source never grants itself an extra full budget. */
static uint64_t jsr_priority_until(struct jsr_priority q, uint64_t now, uint64_t period) {
    if (!q.ticket || now < q.start) return 0;
    if (q.pending && now < q.deadline) return q.deadline;
    if (!q.forecast || period < 15000000ull || period > 36000000ull ||
        q.interval < period - 1250000ull || q.interval > period + 1250000ull)
        return 0;
    const uint64_t age = now - q.start;
    if (age < period - 3200000ull || age >= period + 650000ull) return 0;
    return q.start + period + 650000ull;
}

/* Never wait with the generation queue or DSP mutex held. A wait can
 * follow at most one forecast into its submitted fold. The DSP mutex
 * still guards every complete generation and inference call. */
void jsr_before_generation(uint64_t period_ns) {
    pthread_mutex_lock(&g_npu_mu);
    const uint64_t initial = g_priority.ticket;
    uint64_t observed = 0;
    while (g_priority.ticket && !g_npu_thr_stop) {
        const uint64_t now = jsr_now_ns();
        if (observed && (observed != g_priority.ticket || !g_priority.pending)) break;
        if (g_priority.ticket != initial && g_priority.ticket != initial + 1) break;
        uint64_t until = jsr_priority_until(g_priority, now, g_priority.ticket == initial ? period_ns : 0);
        if (!until) break;
        if (until == g_priority.deadline) observed = g_priority.ticket;
        const struct timespec ts = {(time_t)(until / 1000000000ull), (long)(until % 1000000000ull)};
        if (pthread_cond_timedwait(&g_priority_changed, &g_npu_mu, &ts)) break;
    }
    pthread_mutex_unlock(&g_npu_mu);
}

/* All three helpers require g_npu_mu. Reserve at submission, submit a
 * matching ticket after its fence, release skipped and failed tickets.
 * On a successful handoff only the SR thread releases the input slot. */
static int jsr_npu_reserve_slot_locked(uint64_t ticket, int slot) {
    if (!ticket || (unsigned)slot >= 2 || !g_npu_thr_alive || g_npu_thr_stop || g_npu_claimed[slot])
        return 0;
    g_npu_claimed[slot] = ticket;
    g_npu_consumed[slot] = 0;
    return 1;
}

static void jsr_npu_release_slot_locked(uint64_t ticket, int slot) {
    if ((unsigned)slot < 2 && g_npu_claimed[slot] == ticket) g_npu_claimed[slot] = 0;
}

static int jsr_npu_submit_slot_locked(uint64_t ticket, int slot) {
    if (!ticket || (unsigned)slot >= 2 || !g_npu_thr_alive || g_npu_thr_stop ||
        g_npu_claimed[slot] != ticket || g_npu_req_pending) return 0;
    g_npu_req_slot = slot;
    g_npu_req_source = ticket;
    g_npu_req_ns = g_npu_fold_ns[slot];
    g_npu_req_iw = g_npu_buf_iw; g_npu_req_ih = g_npu_buf_ih;
    g_npu_req_ow = g_npu_buf_ow; g_npu_req_oh = g_npu_buf_oh;
    g_npu_req_pending = 1;
    pthread_cond_signal(&g_npu_cv);
    return 1;
}

#include "zero_timeline.h"

#ifdef VKP_KNOT_TIMELINE
#include "zsr_knot_submit.h"
static struct zsr_knot_queue *g_knot_port;
static uint64_t g_knot_wait_value; /* protected by g_npu_mu */
static int g_knot_wait_failed;

void vkp_effects_knot_queue(struct zsr_knot_queue *queue) {
    g_knot_port = queue;
    g_knot_wait_failed = 0;
}

static void jsr_knot_record(VkCommandBuffer *recording) {
#ifdef ZERO_START_HTP
    const VkCommandBuffer cmd = *recording;
    if (!g_async_supported || !g_jsr_cfg.npu_knots || g_npu_paired || g_npu_direct_fg ||
        !g_npu_recorded || cmd != g_npu_command || cmd != g_npu_direct ||
        cmd != g_jsr_submit.command || cmd != g_jsr_submit.provisional ||
        __atomic_load_n(&g_knot_wait_failed, __ATOMIC_ACQUIRE) ||
        !zsr_knot_split(g_dev, g_knot_port, cmd)) return;
    *recording = g_npu_command = g_npu_direct = g_jsr_submit.command = g_knot_port->tail;
#else
    (void)recording;
#endif
}

/* A busy worker gets another chance at the full fence. Never hand out
 * the same ticket twice, or a promise from an abandoned submission. */
static void jsr_knot_submitted(VkCommandBuffer cmd) {
    if (!g_knot_port || !g_knot_port->first || !g_knot_port->busy ||
        cmd != g_knot_port->tail || cmd != g_npu_command || cmd != g_npu_direct || !g_npu_recorded) return;
    const uint64_t ticket = g_npu_recorded;
    const int slot = (int)(ticket & 1);
    pthread_mutex_lock(&g_npu_mu);
    if (jsr_npu_reserve_slot_locked(ticket, slot)) {
        if (jsr_npu_submit_slot_locked(ticket, slot)) {
            g_knot_wait_value = g_knot_port->issued;
            g_npu_recorded = 0;
        } else jsr_npu_release_slot_locked(ticket, slot);
    }
    pthread_mutex_unlock(&g_npu_mu);
}
#endif

/* Render thread only. Advance past the entire eligibility window, even
 * for an in-flight request which may still complete after invalidation. */
static void jsr_npu_forget_draw(void) {
    g_npu_source += 3;
    g_npu_uploaded = 0;
#if JSR_DIRECT_R8
    g_r8_slot = -1;
#endif
    g_npu_delay = (struct jsr_delay){0};
    g_npu_command = VK_NULL_HANDLE;
    g_npu_recorded = 0;
}

static void jsr_npu_discontinuity(void) {
    pthread_mutex_lock(&g_npu_mu);
    jsr_priority_clear_locked();
    pthread_mutex_unlock(&g_npu_mu);
    jsr_npu_forget_draw();
}

/* Called under g_npu_mu. Each PID starts with the same conservative
 * interval. A disabled producer cannot inherit another game's advice. */
static void jsr_pair_budget_locked(int receipt, uint64_t ticket) {
    if (receipt) {
        if (g_budget_pid != g_jsr_receipt.game_pid) g_budget_us = 20833;
        g_budget_pid = g_jsr_receipt.game_pid;
        g_jsr_receipt.interval_us = g_budget_us;
        g_budget_ticket = ticket;
    } else {
        g_budget_pid = 0;
        g_budget_ticket = 0;
    }
}

uint64_t jsr_pair_claim(VkCommandBuffer cmd, uint64_t *display) {
    if (g_jsr_submit.provisional || !cmd) return 0;
    const int identified = cmd == g_commit_command;
    if (identified) {
        g_commit_command = VK_NULL_HANDLE;
        *display = g_commit_display;
    }
    if (!g_npu_paired || cmd != g_npu_command) return 0;
    g_npu_command = VK_NULL_HANDLE;
    if (!identified || g_npu_delay.display.source) *display = g_npu_delay.display.source;
    uint64_t ticket = g_npu_recorded;
    g_npu_recorded = 0;
    if (ticket) {
        /* Acknowledge the incoming fold, never the older display slot. The
         * producer may now submit more work even while the GPU fence is live. */
        int receipt = g_jsr_receipt.seq && g_npu_delay.pending.frame == g_jsr_receipt.frame &&
                      ticket == g_npu_delay.pending.source;
        pthread_mutex_lock(&g_npu_mu);
        if (!jsr_npu_reserve_slot_locked(ticket, (int)(ticket & 1))) {
            pthread_mutex_unlock(&g_npu_mu);
            return 0;
        }
        g_npu_missed[ticket & 1] = *display && *display != ticket && *display != g_npu_uploaded;
        /* A submitted successor has committed its choice for the delayed
         * source. A repeat keeps that choice. The first source can still
         * appear on the next draw, so require an adjacent successor and
         * the exact outstanding loan. Its own fence still retires it. */
        const uint64_t prior = g_npu_delay.display.source;
        if (g_npu_missed[ticket & 1] && prior && prior + 1 == ticket &&
            g_npu_delay.pending.source == ticket && g_npu_claimed[prior & 1] == prior &&
            !(g_npu_req_pending && g_npu_req_source == prior))
            g_npu_consumed[prior & 1] = 1;
        jsr_pair_budget_locked(receipt, ticket);
        pthread_mutex_unlock(&g_npu_mu);
        /* An accepted ticket on the tail proves that both submissions
         * succeeded. Report activation once, outside the worker lock. */
        if (g_jsr_cfg.early_fold && !g_early_fold_logged && g_npu_direct && cmd != g_npu_direct) {
            g_early_fold_logged = 1;
            droiddeck_log("effects", "ZeroSR early_fold active for paired submissions");
        }
        if (receipt) jsr_write_ack(g_jsr_receipt, g_jsr_receipt_active, 0);
    }
    return ticket;
}

/* Called outside the Neuron queue and DSP locks. The service thread owns
 * the connection. It reads this slot directly after the input fence, then
 * returns the VTCM loan before the same job can enter zfn_generate. */
void jsr_pair_complete(uint64_t ticket, int success, uint64_t period_ns) {
    if (!ticket) return;
    const int slot = (int)(ticket & 1);
    pthread_mutex_lock(&g_npu_mu);
    if (g_npu_claimed[slot] == ticket &&
        !(g_npu_req_pending && g_npu_req_source == ticket && g_npu_req_slot == slot)) {
        if (success && g_budget_ticket && ticket <= g_budget_ticket && g_budget_ticket - ticket <= 1)
            g_budget_us = jsr_queue_interval(g_budget_us, jsr_now_ns() - g_npu_fold_ns[slot]);
        if (success && jsr_pair_too_late(ticket, g_npu_last_skip, g_npu_missed[slot],
                                         jsr_now_ns()-g_npu_fold_ns[slot], period_ns)) {
            g_npu_last_skip = ticket;
            ++g_npu_skips;
        } else if (success && g_npu_consumed[slot]) {
            /* No future resolve can use this ticket. Leave the ordinary
             * retry cadence untouched for sources still in play. */
            ++g_npu_skips;
        } else if (success && jsr_npu_submit_slot_locked(ticket, slot)) {
            while (g_npu_req_pending && g_npu_req_source == ticket && g_npu_dsp_returned != ticket && !g_npu_thr_stop)
                pthread_cond_wait(&g_npu_done_cv, &g_npu_mu);
            pthread_mutex_unlock(&g_npu_mu);
            return;
        }
        jsr_npu_release_slot_locked(ticket, slot);
    }
    pthread_mutex_unlock(&g_npu_mu);
}

static int jsr_npu_want_side(int iw, int ih, int ow, int oh) {
    return (int)zsr_model(iw, ih, ow, oh, g_jsr_cfg.npu_knots);
}

/* Only the SR thread touches these timestamps while running. The presenter
 * may pass the geometry deadline after joining it for a resize. Keep
 * the launch budget across that join. A private graph can take hundreds of
 * milliseconds to prepare. A moving slider or dynamic resolution must
 * not launch one process per source. The first size starts immediately. */
#define JSR_KNOT_GAP_NS 1000000000ull
#define JSR_KNOT_STABLE_NS 100000000ull
#define JSR_KNOT_LAUNCH_NS 500000000ull
static uint64_t g_knot_active_ns, g_knot_launch_ns, g_knot_stable_ns;
/* Only this bit of the render thread's size tracker crosses to the
 * worker. A shader compilation or a slow frame can outlast the whole
 * time budget without providing evidence of a stable render size. */
static int g_knot_short_stay;

/* A resize invalidates all temporal taps. Rebuilding history for every
 * intermediate extent drains the queue for no usable output. During a
 * burst, skip as many frames as the longest recent short stay, bounded by the
 * graph timer. A stay long enough to fill the jitter ring resets the count.
 * Spatial NPU has no history to recover. Wait for both start conditions. */
static struct jsr_knot_extent {
    int w, h, ow, oh;
    uint64_t last, until;
    unsigned age, skip;
} g_knot_extent;

/* Render thread only. While the graph cannot start, the source must
 * not enter the one-frame delay. Otherwise a slow short stay repeats
 * its first buffered image and loses its last one at the next change. */
static int jsr_knot_waiting(void) {
    const struct jsr_knot_extent *p = &g_knot_extent;
    return p->last && p->until && (p->last < p->until || p->age < JITTER_SHM_RING);
}

static int jsr_knot_resizing(int eligible, int temporal, int w, int h, int ow, int oh) {
    struct jsr_knot_extent *p = &g_knot_extent;
    if (!eligible) {
        p->last = 0;
        __atomic_store_n(&g_knot_short_stay, 0, __ATOMIC_RELEASE);
        return 0;
    }
    const uint64_t now = jsr_now_ns();
    const int recent = p->last && now >= p->last && now - p->last < JSR_KNOT_GAP_NS;
    const int changed = recent && (w != p->w || h != p->h || ow != p->ow || oh != p->oh);
    unsigned age = 1;
    if (recent && !changed) age = p->age < JITTER_SHM_RING ? p->age + 1 : JITTER_SHM_RING;
    unsigned skip = recent ? p->skip : 0;
    if (changed) {
        if (p->age == JITTER_SHM_RING) skip = 1;
        else if (p->age > skip) skip = p->age;
    }
    const uint64_t until = !recent ? 0 : changed ? now + JSR_KNOT_STABLE_NS : p->until;
    *p = (struct jsr_knot_extent){w, h, ow, oh, now, until, age, skip};
    /* A size that has not filled a ring yet may still be transient, even
     * after 100 ms at low frame rates. Only delay a new graph. Keep the
     * initial launch, temporal history and open clients independent. */
    __atomic_store_n(&g_knot_short_stay, until && age < JITTER_SHM_RING, __ATOMIC_RELEASE);
    return temporal ? now < until && age <= skip : jsr_knot_waiting();
}

static uint64_t jsr_knot_open_after(uint64_t now) {
    if (g_npu_knot_pct < 0) return 0;
    const uint64_t previous = g_knot_active_ns;
    g_knot_active_ns = now;
    /* Require 100 ms on the new size and 500 ms between launches.
     * Recheck on the next input. No sleep or wait on a frame fence. */
    const int changing = previous && now >= previous && now - previous < JSR_KNOT_GAP_NS;
    const uint64_t stable = changing ? now + JSR_KNOT_STABLE_NS : g_knot_stable_ns;
    g_knot_stable_ns = 0;
    const int recent = g_knot_launch_ns && now >= g_knot_launch_ns && now - g_knot_launch_ns < JSR_KNOT_LAUNCH_NS;
    const uint64_t budget = recent ? g_knot_launch_ns + JSR_KNOT_LAUNCH_NS : 0;
    return stable > budget ? stable : budget;
}

/* The thread and its connection are scoped to one set of buffers. Geometry
 * changes join the thread before the old buffers can be unmapped. Start the
 * handshake during the first GPU fold and probe at most once per request. */
static struct zsr_npu_client *jsr_npu_connect(int *logged, uint64_t after) {
    uint64_t now = jsr_now_ns();
    if (now < after) return NULL;
    if (g_npu_knot_pct >= 0 && __atomic_load_n(&g_knot_short_stay, __ATOMIC_ACQUIRE)) return NULL;
    if (g_npu_last_conn_ns && now - g_npu_last_conn_ns < 1000000000ull) return NULL;
    if (!fge_dsp_begin()) return NULL;
    g_npu_last_conn_ns = now;
    if (g_npu_knot_pct >= 0) g_knot_launch_ns = now;
    const uint32_t iw = (uint32_t)g_npu_buf_iw, ih = (uint32_t)g_npu_buf_ih;
    const uint32_t ow = (uint32_t)g_npu_buf_ow, oh = (uint32_t)g_npu_buf_oh;
#ifdef ZERO_START_HTP
    struct zsr_npu_client *cli = zsr_npu_handshake(ZERO_START_HTP(), iw, ih, ow, oh, 1, g_npu_knot_pct);
#else
    struct zsr_npu_client *cli = g_npu_knot_pct >= 0
        ? zsr_npu_open_knots(iw, ih, ow, oh, g_npu_knot_pct)
        : zsr_npu_open_cells(iw, ih, ow, oh);
#endif
    fge_dsp_end();
    if (!cli && !*logged) {
        droiddeck_log("effects", "ZeroSR worker unavailable, retrying in one second");
        *logged = 1;
    }
    return cli;
}

static void *jsr_npu_worker_main(void *arg) {
    (void)arg;
    int logged_unavail = 0, imported = 0;
    const uint64_t after = jsr_knot_open_after(jsr_now_ns());
    struct zsr_npu_client *cli = jsr_npu_connect(&logged_unavail, after);

    for (;;) {
        pthread_mutex_lock(&g_npu_mu);
        while (!g_npu_thr_stop && !g_npu_req_pending) {
            pthread_cond_wait(&g_npu_cv, &g_npu_mu);
        }
        if (g_npu_thr_stop) {
            pthread_mutex_unlock(&g_npu_mu);
            break;
        }
        /* A resize after minutes at one resolution is still a change
         * during play. Measure the quiet gap from the last frame, not
         * from the time that resolution first appeared. */
        if (g_npu_knot_pct >= 0) g_knot_active_ns = jsr_now_ns();
        int iw = g_npu_req_iw, ih = g_npu_req_ih, ow = g_npu_req_ow, oh = g_npu_req_oh;
        int out_wr = 1 - g_npu_out_ready_idx;
        uint8_t *dst_out = g_npu_out_ptr[out_wr];
        size_t in_bytes = (size_t)iw * (size_t)ih;
        size_t out_bytes = zsr_result_bytes(iw, ih, ow, oh, g_npu_knot_pct >= 0);
        int slot = g_npu_req_slot;
        uint64_t ticket = g_npu_req_source, timestamp = g_npu_req_ns;
        const uint8_t *input = g_npu_in_ptr[slot];
#ifdef VKP_KNOT_TIMELINE
        const uint64_t wait_value = g_knot_wait_value;
        g_knot_wait_value = 0;
#endif
#if JSR_DIRECT_R8
        if (!jsr_r8_can_write_locked(out_wr, ticket)) input = NULL;
#endif
        pthread_mutex_unlock(&g_npu_mu);

#ifdef VKP_KNOT_TIMELINE
        if (wait_value && !zsr_knot_wait(g_dev, g_knot_port, wait_value)) {
            /* Never read an unconfirmed fold. Subsequent jobs wait for
             * their full submission to complete before being dispatched. */
            input = NULL;
            __atomic_store_n(&g_knot_wait_failed, 1, __ATOMIC_RELEASE);
            droiddeck_log("effects", "ZeroSR timeline wait failed, returning to full fences");
        }
#endif
        if (!cli) {
            imported = 0;
            cli = jsr_npu_connect(&logged_unavail, after);
        }
        int ready = 0;
        if (cli) {
#if defined(VKP_KNOT_IMPORT) && defined(ZERO_START_HTP)
            int fd;
            ready = zsr_npu_poll_ready_fd(cli, g_npu_allow_import ? &fd : NULL);
            if (g_npu_allow_import && fd >= 0) {
                imported = jsr_knot_import(fd, &cli->lay);
                droiddeck_log("effects", "ZeroSR imported packet=%d", imported);
            }
#else
            ready = zsr_npu_poll_ready(cli);
#endif
        }
        if (cli && (ready < 0 || (!ready && jsr_now_ns() - g_npu_last_conn_ns >= 5000000000ull))) {
            if (!logged_unavail) {
                droiddeck_log("effects", "ZeroSR handshake %s err=%u",
                              ready < 0 ? "failed" : "timed out", cli->last_err);
                logged_unavail = 1;
            }
            zsr_npu_close(cli);
            cli = NULL;
        }
        int ok = 0;
        uint32_t exec_us = 0, side = 0;
        if (ready == 1 && input && dst_out && zsr_npu_in_ptr(cli)) {
            if (g_npu_in_invalidate[slot]) {
                VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_npu_in_mem[slot], .offset = 0, .size = VK_WHOLE_SIZE};
                if (g_npu_invalidate(g_dev, 1, &range) != VK_SUCCESS) input = NULL;
            }
            if (input) {
                memcpy(zsr_npu_in_ptr(cli), input, in_bytes);
                // A profile change may already have leased VTCM for FG alone.
                if (fge_dsp_begin()) {
                    if (zsr_npu_submit_layout(cli, 1)) {
                        ok = zsr_npu_finish(cli, 45, &exec_us, NULL);
                        if (!ok) {
                            fge_dsp_retire(cli->fd);
                            cli->fd = -1;
                        }
                    }
                    fge_dsp_end();
                    if (!ok) {
                        droiddeck_log("effects", "ZeroSR execution failed err=%u", cli->last_err);
                        zsr_npu_close(cli);
                        cli = NULL;
                    }
                }
            }
        }

        if (ok) {
            side = cli->lay.side;
            // The DSP and input have finished. HVX may start while the
            // SR thread copies the result into coherent Vulkan memory.
            pthread_mutex_lock(&g_npu_mu);
            jsr_npu_release_slot_locked(ticket, slot);
            g_npu_dsp_returned = ticket;
            jsr_priority_return_locked(ticket);
            dst_out = imported ? NULL : jsr_source_copy_locked(ticket, dst_out);
            pthread_cond_broadcast(&g_npu_done_cv);
            pthread_mutex_unlock(&g_npu_mu);
            if (dst_out && cli->returned_cells) {
                const uint8_t *cells = cli->mem + cli->lay.raw_out_off;
#if JSR_DIRECT_R8
                if (g_r8.active) memcpy(dst_out, cells, out_bytes);
                else
#endif
                if (zsr_linear_input(side)) memcpy(dst_out, cells, out_bytes);
                else if (side == 3) unfold_zsr15(cells, ih/2, iw/2, dst_out);
                else unfold_zsr20(cells, ih/2, iw/2, dst_out);
            } else if (dst_out) {
                memcpy(dst_out, zsr_npu_out_ptr(cli), out_bytes);
            }
            if (logged_unavail) {
                droiddeck_log("effects", "ZeroSR connected %dx%d->%dx%d side=%u, HTP=%.2fms",
                              iw, ih, ow, oh, side, exec_us * 1e-3);
                logged_unavail = 0;
            }
        }

        pthread_mutex_lock(&g_npu_mu);
        const int timeline = jsr_source_written_locked(ticket, ok && !g_npu_thr_stop &&
            side == zsr_model(iw, ih, ow, oh, g_npu_knot_pct >= 0));
        if (ok && !g_npu_thr_stop) {
            if (!timeline) {
                g_npu_out_source = ticket;
                g_npu_out_ns = timestamp;
#if JSR_DIRECT_R8
                g_r8.cell[out_wr] = g_r8.active && cli->returned_cells;
#endif
                g_npu_out_ready_idx = out_wr;
                g_npu_out_imported = imported;
                g_npu_out_valid = 1;
                g_npu_out_iw = iw; g_npu_out_ih = ih; g_npu_out_ow = ow; g_npu_out_oh = oh;
                g_npu_out_side = side;
            }
            g_npu_last_exec_us = exec_us;
#if defined(DD_ZERO_REPLAY) && defined(ZERO_TRACE_PAIR)
            extern void zero_replay_htp(uint64_t ticket, uint32_t elapsed_us);
            zero_replay_htp(ticket, exec_us);
#endif
            g_npu_frames_ok++;
            if (g_current_ticket == ticket) {
                g_current_finished_ns = jsr_now_ns();
                if (ticket == g_budget_ticket)
                    g_budget_us = jsr_queue_interval(g_budget_us, g_current_finished_ns - timestamp);
            }
        } else {
            jsr_npu_release_slot_locked(ticket, slot);
            g_npu_out_valid = 0;
        }
        jsr_priority_return_locked(ticket);
        g_current_ticket = 0;
        g_npu_req_pending = 0;
        if (g_current_waiting) pthread_cond_signal(&g_current_done);
        pthread_cond_broadcast(&g_npu_done_cv);
        pthread_mutex_unlock(&g_npu_mu);
    }

    zsr_npu_close(cli);
    return NULL;
}

static int jsr_npu_start(void) {
    if (g_npu_thr_alive) return 1;
    pthread_mutex_lock(&g_npu_mu);
    g_npu_thr_stop = 0;
    g_npu_thr_alive = pthread_create(&g_npu_thr, NULL, jsr_npu_worker_main, NULL) == 0;
    pthread_mutex_unlock(&g_npu_mu);
    return g_npu_thr_alive;
}

static void jsr_npu_stop(void) {
    if (g_npu_thr_alive) {
        pthread_mutex_lock(&g_npu_mu);
        g_npu_thr_stop = 1;
        jsr_priority_clear_locked();
        if (g_current_waiting) pthread_cond_signal(&g_current_done);
        pthread_cond_broadcast(&g_npu_cv);
        pthread_cond_broadcast(&g_npu_done_cv);
        pthread_mutex_unlock(&g_npu_mu);
        pthread_join(g_npu_thr, NULL);
    }
    jsr_source_stop();
    pthread_mutex_lock(&g_npu_mu);
    g_npu_thr_alive = 0;
    jsr_priority_clear_locked();
    g_npu_thr_stop = 0;
    g_async.loan = g_current_ticket = g_current_finished_ns = 0;
    g_npu_same = g_npu_same_logged = 0;
    g_npu_claimed[0] = g_npu_claimed[1] = 0;
    g_npu_dsp_returned = 0;
    g_npu_last_conn_ns = 0;
    g_budget_ticket = g_budget_pid = g_budget_us = 0;
    g_npu_req_slot = -1;
#ifdef VKP_KNOT_TIMELINE
    g_knot_wait_value = 0;
#endif
    g_npu_req_pending = 0;
    pthread_cond_broadcast(&g_npu_done_cv);
    g_npu_out_valid = g_npu_out_imported = 0;
    jsr_npu_forget_draw();
    pthread_mutex_unlock(&g_npu_mu);
}

static void jsr_npu_buffers_destroy(void) {
    jsr_npu_stop();
#ifdef VKP_KNOT_IMPORT
    jsr_knot_buffer_destroy();
#endif
    jsr_source_destroy();
#if JSR_DIRECT_R8
    jsr_r8_destroy();
#endif
    for (int i = 0; i < 2; i++) {
        if (g_npu_in_ptr[i] && g_npu_in_mem[i]) g_vk.UnmapMemory(g_dev, g_npu_in_mem[i]);
        if (g_npu_in_buf[i]) g_vk.DestroyBuffer(g_dev, g_npu_in_buf[i], NULL);
        if (g_npu_in_mem[i]) g_vk.FreeMemory(g_dev, g_npu_in_mem[i], NULL);
        g_npu_in_buf[i] = VK_NULL_HANDLE; g_npu_in_mem[i] = VK_NULL_HANDLE; g_npu_in_ptr[i] = NULL;

        if (g_npu_out_ptr[i] && g_npu_out_mem[i]) g_vk.UnmapMemory(g_dev, g_npu_out_mem[i]);
        if (g_npu_out_buf[i]) g_vk.DestroyBuffer(g_dev, g_npu_out_buf[i], NULL);
        if (g_npu_out_mem[i]) g_vk.FreeMemory(g_dev, g_npu_out_mem[i], NULL);
        g_npu_out_buf[i] = VK_NULL_HANDLE; g_npu_out_mem[i] = VK_NULL_HANDLE; g_npu_out_ptr[i] = NULL;
    }
    g_npu_knot_pct = -1;
    g_npu_buf_iw = g_npu_buf_ih = g_npu_buf_ow = g_npu_buf_oh = 0;
}

/* Turnip may expose host coherent memory that is write-combined. Reading
 * 900 KiB of it on a small core can take longer than the inference. Only
 * the fence-qualified path can opt into non-coherent cached memory. */
static uint8_t *jsr_readback_buffer(VkBuffer *buf, VkDeviceMemory *mem, VkDeviceSize size,
                                    VkBufferUsageFlags usage, int fenced, int *is_cached, int *invalidate) {
    VkBufferCreateInfo bc = {.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size=size,
        .usage=usage, .sharingMode=VK_SHARING_MODE_EXCLUSIVE};
    VkBuffer buffer;
    if (g_vk.CreateBuffer(g_dev, &bc, NULL, &buffer) != VK_SUCCESS) return NULL;
    *buf = buffer;
    VkMemoryRequirements req;
    g_vk.GetBufferMemoryRequirements(g_dev, *buf, &req);
    const VkMemoryPropertyFlags cached = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    int idx = memtype(req.memoryTypeBits, cached | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (idx < 0 && fenced && g_npu_invalidate) idx = memtype(req.memoryTypeBits, cached);
    if (idx < 0) idx = memtype(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (idx < 0) return NULL;
    VkMemoryPropertyFlags flags = g_mp.memoryTypes[idx].propertyFlags;
    if (is_cached) *is_cached = !!(flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (invalidate) *invalidate = !(flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo ma = {.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize=req.size, .memoryTypeIndex=(uint32_t)idx};
    VkDeviceMemory memory;
    if (g_vk.AllocateMemory(g_dev, &ma, NULL, &memory) != VK_SUCCESS) return NULL;
    *mem = memory;
    if (g_vk.BindBufferMemory(g_dev, *buf, *mem, 0) != VK_SUCCESS) return NULL;
    void *ptr = NULL;
    return g_vk.MapMemory(g_dev, *mem, 0, VK_WHOLE_SIZE, 0, &ptr)==VK_SUCCESS ? ptr : NULL;
}

/* Both continuous models use the same spatial tuning. The temporal
 * profiles sharpen after accumulation. Keep their spatial input fixed
 * even while waiting for lock or recovering from a resize. */
static int jsr_spatial_sharpness(void) {
    return g_jsr_cfg.temporal ? 0 : (int)lroundf(100.f * fminf(1.f, fmaxf(0.f, g_jsr_cfg.sharp)));
}

static int jsr_knot_sharpness(void) {
    return g_jsr_cfg.npu_knots ? jsr_spatial_sharpness() : -1;
}

/* Both resolves sample the private image after the packet copy. Only a
 * direct presenter can retire the read before the worker reuses the packet. */
static inline int jsr_knot_import_allowed(int pct, int paired, uint32_t family) {
    return pct >= 0 && !paired && !g_npu_direct_fg && family != VK_QUEUE_FAMILY_IGNORED;
}

static int jsr_npu_buffers_ensure(int iw, int ih, int ow, int oh, int paired) {
    const int pct = jsr_knot_sharpness();
    int direct = 0;
#if defined(VKP_KNOT_IMPORT) && defined(ZERO_START_HTP)
    direct = jsr_knot_import_allowed(pct, paired, g_knot_family);
#endif
    /* A stopped private worker takes its import with it. Drain the old
     * commands before enabling the same size again with another client. */
    if (g_npu_allow_import == direct && (!direct || g_npu_thr_alive) && g_npu_knot_pct == pct &&
        g_npu_buf_iw == iw && g_npu_buf_ih == ih && g_npu_buf_ow == ow && g_npu_buf_oh == oh &&
        g_npu_in_buf[0] && g_npu_out_buf[0] && paired == g_npu_paired) return 0;
    if (g_npu_in_buf[0]) {
        vkp_queue_settle();
        if (vkp_completion_unknown()) return -1;
    }
    jsr_npu_buffers_destroy();
    g_npu_paired = paired;
    if (!paired) g_early_fold_logged = 0;
    g_npu_same = g_npu_same_logged = 0;
    g_npu_invalidate = g_vk.GetDeviceProcAddr
        ? (PFN_vkInvalidateMappedMemoryRanges)g_vk.GetDeviceProcAddr(g_dev, "vkInvalidateMappedMemoryRanges")
        : NULL;
    VkDeviceSize in_sz = (VkDeviceSize)iw * (VkDeviceSize)ih;
    const int features = zsr_linear_input(jsr_npu_want_side(iw,ih,ow,oh));
    VkDeviceSize out_sz = zsr_result_bytes(iw, ih, ow, oh, pct >= 0);
    if (features) in_sz = (in_sz + 3) & ~(VkDeviceSize)3;
#if JSR_DIRECT_R8
    int texel = !features && jsr_r8_supported(out_sz);
retry_output:
#endif
    for (int i = 0; i < 2; i++) {
        g_npu_in_ptr[i] = jsr_readback_buffer(&g_npu_in_buf[i], &g_npu_in_mem[i], in_sz,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 1, &g_npu_in_cached[i], &g_npu_in_invalidate[i]);
#if JSR_DIRECT_R8
        if (texel) {
            g_npu_out_ptr[i] = jsr_readback_buffer(&g_npu_out_buf[i], &g_npu_out_mem[i], out_sz,
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, 0, NULL, NULL);
            // Retry once with the original transfer-only allocation if a
            // device cannot expose the combined transfer and texel buffer.
            if (g_npu_in_ptr[i] && !g_npu_out_ptr[i]) {
                jsr_npu_buffers_destroy();
                texel = 0;
                goto retry_output;
            }
        } else
#endif
        {
            g_npu_out_ptr[i] = (uint8_t *)host_buffer(out_sz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                     &g_npu_out_buf[i], &g_npu_out_mem[i]);
        }
        if (!g_npu_in_ptr[i] || !g_npu_out_ptr[i]) { jsr_npu_buffers_destroy(); return -1; }
        memset(g_npu_out_ptr[i], 128, (size_t)out_sz);
    }
#if JSR_DIRECT_R8
    if (texel && !jsr_r8_init(out_sz)) jsr_r8_destroy();
    droiddeck_log("effects", "ZeroSR direct R8 active=%d", g_r8.active);
#endif
    droiddeck_log("effects", "ZeroSR paired=%d cached=%d invalidate=%d", paired,
                  g_npu_in_cached[0], g_npu_in_invalidate[0]);
    /* Update g_fold_ds[head][slot] */
    for (int head = 0; head < g_jsr_slots; head++) {
        for (int s = 0; s < 2; s++) {
            VkDescriptorImageInfo ii = {.sampler = g_sampler, .imageView = g_jsr_hist[head].view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkDescriptorBufferInfo bi = {.buffer = g_npu_in_buf[s], .offset = 0, .range = in_sz};
            VkWriteDescriptorSet wr[2] = {
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_fold_ds[head][s], .dstBinding = 0,
                 .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii},
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_fold_ds[head][s], .dstBinding = 1,
                 .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi}
            };
            g_vk.UpdateDescriptorSets(g_dev, 2, wr, 0, NULL);
        }
    }
    g_npu_allow_import = direct;
    g_npu_knot_pct = pct;
    g_npu_buf_iw = iw; g_npu_buf_ih = ih; g_npu_buf_ow = ow; g_npu_buf_oh = oh;
    return 0;
}

/* The two direct presenters wait for their own fence. A failed or aborted
 * recording must never launch a readback when its handle is reused. */
void vkp_effects_input_begin(VkCommandBuffer cmd, int generating) {
#ifdef VKP_KNOT_TIMELINE
    if (g_knot_port) g_knot_port->first = VK_NULL_HANDLE;
#endif
    if (g_jsr_submit.provisional) jsr_discard_recording();
    jsr_submit_begin(cmd);
    g_commit_command = VK_NULL_HANDLE;
    if (g_npu_command) {
        /* An early fold may already have written color or motion, even
         * when the resolve tail was abandoned. The presenter retires it.
         * Restart from the next source without sampling those writes. */
        jsr_npu_discontinuity();
        g_jsr_reset_pending = 1;
    }
    g_npu_direct = cmd;
    g_npu_direct_fg = generating;
    /* A null begin still records SR, without owning a direct receipt. */
    g_jsr_submit.unbound = !cmd;
}

void vkp_effects_input_complete(VkCommandBuffer cmd) {
    /* Ignore completions before the matching submission, including a
     * command handle recycled for the next input. */
    if (!cmd || g_jsr_submit.command || g_jsr_submit.provisional) return;
#ifdef VKP_KNOT_TIMELINE
    if (g_knot_port && cmd == g_knot_port->tail) {
        g_knot_port->busy = 0;
        g_knot_port->first = VK_NULL_HANDLE;
    }
#endif
    if (cmd != (g_npu_paired ? g_npu_command : g_npu_direct)) return;
    g_npu_direct = VK_NULL_HANDLE;
    if (cmd != g_npu_command) return;
    g_npu_command = VK_NULL_HANDLE;
    const uint64_t ticket = g_npu_recorded;
    g_npu_recorded = 0;
    /* When FG declines, the direct fence covers the real image (possibly
     * a split tail). Retire the unused fold without dispatching it or
     * changing the displayed source on a repeat. */
    if (g_npu_paired || !ticket) return;
    const int slot = (int)(ticket & 1);
    pthread_mutex_lock(&g_npu_mu);
    if (jsr_npu_reserve_slot_locked(ticket, slot) && !jsr_npu_submit_slot_locked(ticket, slot))
        jsr_npu_release_slot_locked(ticket, slot);
    pthread_mutex_unlock(&g_npu_mu);
}

/* Experimental paired mode. All waits share one deadline measured from
 * the incoming fold. The worker owns a submitted slot until it stops reading
 * it, even if the presenter has already given up this frame. */
static int jsr_wait_current_claimed(uint64_t ticket, int wr, uint64_t deadline, int reserved) {
    int ready = 0;
    pthread_mutex_lock(&g_npu_mu);
    if (g_current_waiting || (reserved && g_async.stop) || (!reserved && g_async.active)) goto out;
    if (!g_current_initialized) {
        pthread_condattr_t attr;
        if (pthread_condattr_init(&attr)) goto out;
        g_current_initialized = !pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) &&
                                !pthread_cond_init(&g_current_done, &attr);
        pthread_condattr_destroy(&attr);
        if (!g_current_initialized) goto out;
    }
    if (jsr_now_ns() >= deadline || (!reserved && !jsr_npu_reserve_slot_locked(ticket, wr))) goto out;
    if (!jsr_npu_submit_slot_locked(ticket, wr)) {
        jsr_npu_release_slot_locked(ticket, wr);
        goto out;
    }
    if (reserved) g_async.loan = ticket;
    g_current_ticket = ticket;
    g_current_finished_ns = 0;
    g_current_waiting = 1;
    const struct timespec ts = {(time_t)(deadline / 1000000000ull), (long)(deadline % 1000000000ull)};
    while (g_npu_req_pending && g_npu_req_source == ticket && !g_npu_thr_stop) {
        if (pthread_cond_timedwait(&g_current_done, &g_npu_mu, &ts)) break;
    }
    g_current_waiting = 0;
    ready = !g_npu_req_pending && g_current_finished_ns && g_current_finished_ns <= deadline &&
            (reserved ? g_async.written : (g_npu_out_valid && g_npu_out_source == ticket));
out:
    pthread_mutex_unlock(&g_npu_mu);
    return ready;
}

static int jsr_wait_current(uint64_t ticket, int wr, uint64_t deadline) {
    return jsr_wait_current_claimed(ticket, wr, deadline, 0);
}

static int jsr_fold_current(VkCommandBuffer tail, struct jsr_sample draw, int wr) {
    /* No second dispatch from the HVX queue, including on rejection. */
    g_npu_recorded = 0;
    if (tail == g_npu_direct) return 0;
    const int budget = g_jsr_cfg.fold_budget_us;
    const uint64_t deadline = draw.time + (budget >= 6200 && budget <= 14600 ? 1000ull * budget : 6200000ull);
    VkFence ready = vkp_pass_fold_now(tail, draw.locked ? jsr_same_motion : NULL);
    if (!ready) return 0;
    if (!g_npu_same_logged) {
        droiddeck_log("effects", "ZeroSR same_source active for paired submissions");
        g_npu_same_logged = 1;
    }
    /* Acknowledge the prefix promptly. Only a matching HTP completion
     * adjusts the next receipt, even if it missed this draw's deadline. */
    const int receipt = g_jsr_receipt.seq && g_jsr_receipt.frame == draw.frame;
    pthread_mutex_lock(&g_npu_mu);
    jsr_pair_budget_locked(receipt, draw.source);
    jsr_priority_note_locked(g_jsr_cfg.fold_priority, draw.source, draw.time, deadline);
    pthread_mutex_unlock(&g_npu_mu);
    if (receipt) jsr_write_ack(g_jsr_receipt, g_jsr_receipt_active, 0);
    if (g_jsr_cfg.async_source && g_async.alive) {
        const int accepted = jsr_source_schedule(tail, ready, draw, wr, deadline);
        return jsr_priority_result(draw.source, accepted);
    }
    const uint64_t now = jsr_now_ns();
    const int prefix = now < deadline &&
        g_vk.WaitForFences(g_dev, 1, &ready, VK_TRUE, deadline - now) == VK_SUCCESS;
    const int hit = prefix && jsr_wait_current(draw.source, wr, deadline);
    return jsr_priority_result(draw.source, hit);
}

/* The wire bits are independent. A stale file or partial update cannot
 * turn a direct, unpaired or non-Early input into a current-source job. */
static int jsr_source_mode(int paired, VkCommandBuffer cmd) {
    /* The experimental indirect timeline is for Grid's residual only. */
    if (g_jsr_cfg.npu_knots || !paired || !g_jsr_cfg.early_fold || !g_jsr_cfg.same_source ||
        !g_npu_direct_fg || !cmd || g_npu_direct != cmd) return 0;
    return g_jsr_cfg.async_source ? 2 : 1;
}

static int jsr_npu_step(VkCommandBuffer *recording, int head, int iw, int ih, int ow, int oh, int is_new, int npu_sync,
                        int real_only, struct jsr_sample *draw) {
    VkCommandBuffer cmd = *recording;
    if (g_npu_command) jsr_npu_discontinuity();
    const int want_side = jsr_npu_want_side(iw, ih, ow, oh);
    const int mode = fge_neuron_conf_mode();
    const int paired = mode == FGE_FG_NEURON && !real_only;
    if (!want_side || !g_fold_pipe || vkp_completion_unknown() ||
        (zsr_linear_input(want_side) && !g_q8_img.img) ||
        (want_side == ZSR_FEATURES && !g_hd_q8_pipe) ||
        (paired && !vkp_pass_can_queue()) ||
        (!paired && (g_npu_direct != cmd || (g_npu_direct_fg && mode == FGE_FG_UI &&
            (vkp_framegen_lsfg_npu() || vkp_framegen_queues()))))) {
        jsr_npu_discontinuity();
        return 0;
    }
    if (jsr_npu_buffers_ensure(iw, ih, ow, oh, paired) != 0) return 0;
    if (!jsr_npu_start()) return 0;
    /* Let HTP negotiate in parallel. Delay and fold only after Neuron+
     * can submit the command and hand its completion fence to the worker. */
    if (paired && !fge_neuron_can_pair()) {
        jsr_npu_discontinuity();
        return 0;
    }

    const int timing = jsr_source_mode(paired, cmd);
    const int same = timing != 0;
    if (timing == 2) jsr_source_ensure();
    if (same != g_npu_same) {
        /* Never generate a midpoint across a change of source age. Keep
         * outstanding loans valid and move the new IDs past their replies. */
        jsr_npu_discontinuity();
        g_npu_same = same;
        g_npu_same_logged = 0;
        pthread_mutex_lock(&g_npu_mu);
        g_budget_pid = 0;
        g_budget_ticket = 0;
        pthread_mutex_unlock(&g_npu_mu);
    }
    int missed = 0;
    if (is_new) {
        draw->time = jsr_now_ns();
        draw->source = ++g_npu_source;
        if (same) g_npu_delay.pending = g_npu_delay.display = *draw;
        else jsr_delay_push(&g_npu_delay, *draw);
        const int wr = (int)(g_npu_source & 1);
        pthread_mutex_lock(&g_npu_mu);
        const int busy = g_npu_claimed[wr] != 0;
        pthread_mutex_unlock(&g_npu_mu);
        if (busy) goto select_output;
        g_npu_recorded = g_npu_source;
        struct pc_luma_fold pcf = {{iw, ih}, zsr_linear_input(want_side)};
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_fold_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_fold_pl, 0, 1, &g_fold_ds[head][wr], 0, NULL);
        g_vk.CmdPushConstants(cmd, g_fold_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcf), &pcf);
        uint32_t gx = (uint32_t)(((pcf.linear_luma ? (iw+3)/4 : iw/2) + 7) / 8);
        uint32_t gy = (uint32_t)(((pcf.linear_luma ? ih : ih/2) + 7) / 8);
        g_vk_cmd_dispatch(cmd, gx, gy, 1);
        VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                0, 1, &host, 0, NULL, 0, NULL);
        g_npu_fold_ns[wr] = draw->time;
        /* The prefix can retire the luma fold before the final draw.
         * A refused split leaves this command buffer recording as usual. */
        if (paired && g_jsr_cfg.early_fold && g_npu_direct_fg && g_npu_direct == cmd)
            cmd = *recording = vkp_pass_fold(cmd);
        if (same) missed = !jsr_fold_current(cmd, *draw, wr);
    }

select_output:
    g_npu_command = cmd;
    if (g_npu_delay.display.source) *draw = g_npu_delay.display;
    if (missed) return 0;
    /* Repeat the exact first resolve, including a missed correction. A late
     * answer during a pause must not change the appearance of a still frame. */
    if (!is_new && g_async_pending.source == draw->source && draw->source) {
        /* A duplicate is the only draw that consumes its predecessor's
         * decision on the CPU. New sources need not wait for it. */
        if (vkp_effects_source_drain() != VK_SUCCESS) return 0;
        jsr_source_collect();
    }
    const int initialized = want_side == ZSR_KNOTS ? g_q8_img.initialized : g_res_img.initialized;
    if (!is_new)
        return draw->source && draw->source == g_npu_uploaded && initialized ? want_side : 0;
    int ready_idx = -1, valid_side = 0;
#ifdef VKP_KNOT_IMPORT
    int imported = 0;
#endif
    VkBuffer upload = g_async_draw;
    VkDeviceSize offset = JSR_SOURCE_OFFSET;
    uint64_t source = 0;
    if (g_async_draw) {
        valid_side = want_side;
        const VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_HOST_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
            0, 1, &host, 0, NULL, 0, NULL);
        goto upload;
    }
    pthread_mutex_lock(&g_npu_mu);
    if (!paired && npu_sync && g_npu_req_pending && g_npu_req_source == draw->source) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 12000000l;
        if (ts.tv_nsec >= 1000000000l) { ts.tv_sec++; ts.tv_nsec -= 1000000000l; }
        while (g_npu_req_pending && g_npu_req_source == draw->source) {
            if (pthread_cond_timedwait(&g_npu_done_cv, &g_npu_mu, &ts) != 0) break;
        }
    }
    if (g_npu_out_valid && g_npu_out_iw == iw && g_npu_out_ih == ih &&
        jsr_pair_valid(*draw, g_npu_out_source, jsr_now_ns(), g_npu_out_ns) &&
        g_npu_out_ow == ow && g_npu_out_oh == oh && g_npu_out_side == (uint32_t)want_side) {
        source = g_npu_out_source;
        ready_idx = g_npu_out_ready_idx;
#ifdef VKP_KNOT_IMPORT
        imported = g_npu_out_imported;
#endif
        valid_side = (int)g_npu_out_side;
#if JSR_DIRECT_R8
        jsr_r8_select_locked(ready_idx, g_npu_source);
#endif
    }
    pthread_mutex_unlock(&g_npu_mu);

    if (ready_idx < 0 || !g_npu_out_buf[ready_idx]) return 0;
    if (initialized && g_npu_uploaded == source) return valid_side;
    g_npu_uploaded = source;
#if JSR_DIRECT_R8
    if (g_r8_slot >= 0) return valid_side;
#endif

    upload = g_npu_out_buf[ready_idx];
    offset = 0;
#ifdef VKP_KNOT_IMPORT
    if (imported) {
        upload = g_knot_packet.buffer;
        offset = g_knot_packet.offset;
    }
#endif

upload:
    /* The timeline slot starts with the two indirect draw commands.
     * Ordinary staged results start at byte zero in either layout. */
    if (zsr_linear_input(want_side)) {
        const int knots = want_side == ZSR_KNOTS;
        const VkPipelineStageFlags read = knots ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        barrier(cmd, g_q8_img.img,
                g_q8_img.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                g_q8_img.initialized ? read : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                g_q8_img.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        const VkBufferImageCopy packed = {
            .bufferOffset = offset,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageExtent = {(uint32_t)iw * (knots ? 1u : 2u), (uint32_t)ih, 1}
        };
#ifdef VKP_KNOT_IMPORT
        if (imported) jsr_knot_ownership(cmd, 1);
#endif
        g_vk.CmdCopyBufferToImage(cmd, upload, g_q8_img.img,
                                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &packed);
#ifdef VKP_KNOT_IMPORT
        if (imported) jsr_knot_ownership(cmd, 0);
#endif
        barrier(cmd,g_q8_img.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
                read,VK_ACCESS_SHADER_READ_BIT);
        g_q8_img.initialized = 1;
        if (knots) return valid_side;
        barrier(cmd,g_res_img.img,
                g_res_img.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_GENERAL,
                g_res_img.initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                g_res_img.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT);
        const uint32_t off = GRID_UBO_TOTAL_BYTES; /* continuous Lite */
        const struct pc_grid_head pc = {{iw,ih},{ow,oh}};
        g_vk.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,g_hd_q8_pipe);
        g_vk.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,g_hd_pl,0,1,&g_hd_ds[0],0,NULL);
        g_vk.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,g_hd_pl,1,1,&g_grid_ubo_head_ds,1,&off);
        g_vk.CmdPushConstants(cmd,g_hd_pl,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);
        g_vk_cmd_dispatch(cmd,(ow+7)/8,(oh+7)/8,1);
        barrier(cmd,g_res_img.img,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
        g_res_img.initialized = 1;
        return valid_side;
    }
    /* Copy 1920x1080 R8_UNORM NPU residual (~0.08 ms) into unified g_res_img */
    barrier(cmd, g_res_img.img,
            g_res_img.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            g_res_img.initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            g_res_img.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy cp = {
        .bufferOffset = offset,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {(uint32_t)ow, (uint32_t)oh, 1}
    };
    g_vk.CmdCopyBufferToImage(cmd, upload, g_res_img.img,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier(cmd, g_res_img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    g_res_img.initialized = 1;
    return valid_side;
}

#endif
