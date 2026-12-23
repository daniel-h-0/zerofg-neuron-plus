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

/* With Neuron the real image is held for one source interval. Never advance
 * this cursor on a repeated consume or substitute a merely recent result. */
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

/* In standalone SR a fold is submitted one source later. Give async inference one more real
 * input to finish. Invalidate outstanding work across a discontinuity. */
static inline int jsr_residual_valid(uint64_t frame, uint64_t source, uint64_t now,
                                     uint64_t timestamp) {
    return source && frame > source && frame - source <= 2 &&
           timestamp && now >= timestamp && now - timestamp < 100000000ull;
}
#endif
