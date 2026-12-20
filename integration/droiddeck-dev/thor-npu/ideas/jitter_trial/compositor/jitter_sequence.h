/* CPU-only temporal admission. Both spatial backends consume this decision. */
#ifndef THOR_JITTER_SEQUENCE_H
#define THOR_JITTER_SEQUENCE_H
#include <stddef.h>
#include "jitter_shm.h"

struct jsr_history {
    uint32_t game, mode, pattern, flags, width, height, count;
    uint64_t frame, timestamp;
};
enum { JSR_INACTIVE, JSR_RESTART, JSR_ADVANCE, JSR_REPEAT };

/* Spatial-only output needs just the current color. HTP adds one slot
 * because the worker folds the incoming color while we display its predecessor. */
static inline int jsr_history_slots(int temporal, int htp) {
    return (temporal ? JITTER_SHM_RING : 1) + !!htp;
}

static inline int jsr_history_slot(int slots, int head, int tap) {
    return (head + slots - tap % slots) % slots;
}

static inline int jsr_sequence(struct jsr_history *h, const struct jitter_shm_state *s,
                               uint64_t wanted, uint64_t now) {
    static const int8_t rgss[4][2] = {{-2,-6},{6,-2},{-6,2},{2,6}};
    static const int8_t grid[4][2] = {{-4,-4},{4,-4},{-4,4},{4,4}};
    const uint32_t phase = (uint32_t)(wanted & 3);
    const struct jitter_shm_slot *v = s ? &s->slots[wanted % JITTER_SHM_RING] : NULL;
    const int8_t *xy = s && s->pattern == 5 ? grid[phase] : rgss[phase];
    if (!s || !s->game_pid || !(s->flags & JITTER_SHM_FLAG_ACTIVE) ||
        !s->mode || s->mode > 3 || (s->pattern != 1 && s->pattern != 5) ||
        !s->target_w || !s->target_h || wanted > s->head_frame_idx ||
        s->head_frame_idx - wanted >= JITTER_SHM_RING ||
        v->frame_idx != wanted || !v->applied_passes || !v->applied_draws ||
        v->period != 4 || v->pid != phase || v->jx_q16 != xy[0] || v->jy_q16 != xy[1] ||
        !v->timestamp_ns || now < v->timestamp_ns || now - v->timestamp_ns >= 500000000ull) {
        h->count = 0;
        return JSR_INACTIVE;
    }
    int same = h->count && h->game == s->game_pid && h->mode == s->mode &&
               h->pattern == s->pattern && h->flags == s->flags &&
               h->width == s->target_w && h->height == s->target_h;
    if (same && h->frame == wanted && h->timestamp == v->timestamp_ns) return JSR_REPEAT;
    int next = same && wanted > h->frame && wanted - h->frame == 1 &&
               v->timestamp_ns > h->timestamp && v->timestamp_ns - h->timestamp < 500000000ull;
    h->game = s->game_pid; h->mode = s->mode; h->pattern = s->pattern; h->flags = s->flags;
    h->width = s->target_w; h->height = s->target_h;
    h->frame = wanted; h->timestamp = v->timestamp_ns;
    if (!next) h->count = 1;
    else if (h->count < JITTER_SHM_RING) ++h->count;
    return next ? JSR_ADVANCE : JSR_RESTART;
}

/* Routes without an NPU grid have no fold for the paired claim to
 * acknowledge. They offer the producer a receipt for each new active
 * source and write it only after that source's queue submission. The
 * period is the protocol's minimum: a fixed producer cap still wins. */
static inline int jsr_submit_offer(const struct jitter_shm_state *s, int step, uint64_t frame,
                                   uint64_t now, struct jitter_queue_ack *out) {
    if (!s || s->pad0 != JITTER_QUEUE_REQUEST || (step != JSR_RESTART && step != JSR_ADVANCE) ||
        !jitter_queue_request(s, 1, frame, now)) return 0;
    out->timestamp_ns = s->slots[frame % JITTER_SHM_RING].timestamp_ns;
    out->frame = frame;
    out->game_pid = s->game_pid;
    out->seq = s->seq_begin;
    out->interval_us = 16667;
    out->seq_end = s->seq_end;
    return 1;
}

/* Recheck the ledger just before writing an offered receipt. A newer,
 * older, inactive or foreign record leaves the producer to its deadline. */
static inline int jsr_submit_current(const struct jitter_shm_state *s, struct jitter_queue_ack a,
                                     uint64_t now) {
    return s->magic == JITTER_SHM_MAGIC && s->version == JITTER_SHM_VERSION &&
           (s->flags & JITTER_SHM_FLAG_ACTIVE) && a.seq && !(a.seq & 1u) &&
           s->seq_begin == a.seq && s->seq_end == a.seq && a.seq_end == a.seq &&
           s->game_pid == a.game_pid && jitter_queue_request(s, 1, a.frame, now) &&
           s->slots[a.frame % JITTER_SHM_RING].timestamp_ns == a.timestamp_ns;
}

/* One atomic sample. Pack the observation clock and elapsed microseconds
 * together so a consumer cannot combine two worker completions. */
static inline uint64_t jsr_feedback_pack(uint64_t start_ns, uint64_t ready_ns) {
    if (!start_ns || ready_ns < start_ns) return 0;
    uint64_t us = ready_ns / 1000;
    uint64_t delay = us - start_ns / 1000;
    if (delay > 65535) return 0;
    return (us << 16) | delay;
}

static inline uint32_t jsr_feedback_period(uint64_t sample, uint64_t since_ns, uint64_t now_ns) {
    uint64_t us = sample >> 16, now = now_ns / 1000;
    uint32_t wait = sample & 65535u;
    if (!us || us > now || now - us > 50000 || us < wait ||
        us - wait < since_ns / 1000 || wait <= 9000) return 25000;
    uint32_t period = 25000 + (wait - 9000) / 4;
    return period > JITTER_FEEDBACK_MAX_US ? JITTER_FEEDBACK_MAX_US : period;
}

/* All HTP paths hold one source interval. A repeat must keep the same
 * image, phase and residual even after the next worker completion. */
struct jsr_sample {
    uint64_t source, frame, time;
    int head, locked;
    uint32_t phase;
};
struct jsr_delay { struct jsr_sample pending, display; };

/* Paired x2 on 120 Hz. Reserve HTP + unpack before the next resolve.
 * Back off quickly when the queue fills. The dead band avoids chasing
 * individual fence variations. Leave the normal lane entirely uncapped. */
static inline uint32_t jsr_queue_interval(uint32_t us, uint64_t age_ns) {
    uint64_t age_us = age_ns / 1000;
    if (age_us + 8000 > us)
        return us > 23750 ? 25000 : us + 1250;
    if (age_us + 10000 < us)
        return us < 16792 ? 16667 : us - 125;
    return us;
}

static inline void jsr_delay_push(struct jsr_delay *d, struct jsr_sample current) {
    const struct jsr_sample p = d->pending;
    const int next = p.source && current.source == p.source + 1 &&
        current.time >= p.time && current.time - p.time < 100000000ull;
    d->display = next ? p : current;
    d->pending = current;
}
static inline int jsr_pair_valid(struct jsr_sample display, uint64_t source,
                                 uint64_t now, uint64_t timestamp) {
    return source && source == display.source && timestamp && display.time == timestamp &&
           now >= timestamp && now - timestamp < 100000000ull;
}

/* Under sustained load a late HTP request can delay FG enough to miss every
 * following resolve. After an actual miss, reserve the last 7 ms of the
 * next input period for HTP + unpack. Retry after at most one skipped run. */
static inline int jsr_pair_too_late(uint64_t source, uint64_t last_skip, int missed,
                                    uint64_t age_ns, uint64_t period_ns) {
    return missed && source > last_skip + 1 && period_ns >= 12000000ull &&
           age_ns >= period_ns - 7000000ull;
}

#endif
