/* CPU-only temporal admission. Both spatial backends consume this decision. */
#ifndef THOR_JITTER_SEQUENCE_H
#define THOR_JITTER_SEQUENCE_H
#include <stddef.h>
#include <string.h>
#include "jitter_shm.h"

/* One compositor dispatch thread owns these bindings. A Vulkan swapchain
 * image and a Wayland buffer have different namespaces. Learn their
 * correspondence from acknowledged frames or a strictly bracketed
 * attachment. Never train from a buffer-based match or a repeat.
 * Neither a receipt nor a buffer by itself certifies temporal history. */
struct jsr_binding {
    uint64_t buffer;
    unsigned hits;
};
struct jsr_identity {
    uint64_t surface, serial, frame, stamp, committed, buffer, recorded;
    uint32_t game, chain, uncertain, owner, resumed;
    struct jsr_binding image[JITTER_IMAGE_LIMIT + 1];
};

/* A draw while the driver is still in Present must not move the anchor.
 * Keep it only while the same producer and attachment stream still have
 * the last confirmed slot. The pending head never supplies a sample. */
static inline int jsr_keep_anchor(const struct jsr_identity *id,
        const struct jitter_attachment *a, const struct jitter_shm_state *s) {
    return jitter_present_pending(s) && id->serial && id->game == s->game_pid &&
        id->chain == (s->pad1 & JITTER_CHAIN_MASK) && id->surface == a->surface &&
        a->width == s->swap_w && a->height == s->swap_h && id->frame < s->head_frame_idx &&
        s->head_frame_idx - id->frame < JITTER_SHM_RING &&
        s->slots[id->frame % JITTER_SHM_RING].frame_idx == id->frame &&
        s->slots[id->frame % JITTER_SHM_RING].timestamp_ns == id->stamp;
}

enum jsr_match { JSR_NO_MATCH, JSR_LATEST, JSR_TIMED, JSR_BUFFER, JSR_SAME };

/* A first-use pipeline build may block the dispatch thread after it
 * identified an input. Keep that interval distinct from an idle game.
 * This is part of the provisional identity and rolls back with it. */
static inline void jsr_record_bound(struct jsr_identity *id, uint64_t frame, uint64_t now) {
    if (id->owner && id->serial && !id->uncertain && frame == id->frame &&
        now >= id->committed && now - id->committed >= 100000000ull)
        id->recorded = now;
}

static inline void jsr_learn(struct jsr_identity *id, unsigned index, uint64_t buffer) {
    for (unsigned i = 1; i <= JITTER_IMAGE_LIMIT; ++i)
        if (id->image[i].buffer == buffer && i != index)
            id->image[i].hits = 0;
    struct jsr_binding *b = &id->image[index];
    if (b->buffer != buffer) {
        b->buffer = buffer;
        b->hits = 1;
    } else if (b->hits < 2) ++b->hits;
}

static inline int jsr_valid_phase(const struct jitter_shm_state *, uint64_t, uint64_t);

/* The callback's stamp belongs to the original buffer-bearing commit,
 * even after merging pending states. Present publishes before entering
 * the driver. A later publication cannot describe an earlier commit.
 * If multiple publications precede the commit, require a unique learned
 * buffer match. Never turn a guessed frame into a new queue receipt. */
static inline enum jsr_match jsr_identify(struct jsr_identity *id,
        const struct jitter_attachment *a, const struct jitter_shm_state *s,
        uint64_t now, uint64_t *selected) {
    const uint64_t head = s->head_frame_idx;
    const uint32_t chain = s->pad1 & JITTER_CHAIN_MASK;
    const struct jitter_shm_slot *top = &s->slots[head % JITTER_SHM_RING];
    if (s->seq_begin != s->seq_end || !a->surface || !a->buffer || !a->serial || !a->commit_ns || now < a->commit_ns ||
        now - a->commit_ns >= 100000000ull || a->width != s->swap_w || a->height != s->swap_h ||
        !chain || !(s->pad1 & JITTER_IMAGES_PRESENT) || !s->game_pid ||
        top->frame_idx != head || !top->timestamp_ns || top->timestamp_ns > now ||
        now - top->timestamp_ns >= 100000000ull || !jitter_image_key(s, head))
        return JSR_NO_MATCH;

    const int same = id->serial && id->surface == a->surface &&
        id->game == s->game_pid && id->chain == chain;
    if (same && (a->serial < id->serial || a->commit_ns < id->committed))
        return JSR_NO_MATCH;
    const int gap = same && a->commit_ns - id->committed >= 100000000ull;
    const int guarded_gap = gap && id->owner;
    const int resume = guarded_gap && !(s->pad1 & JITTER_PREVIOUS_ACK);
    if (resume) {
        /* A cap change can take longer than a fresh commit is allowed
         * to sit in the queue. A full unacknowledged ring cannot start
         * cold. Use the old binding only as a lower bound. Require a
         * previously proven owner and no conflicting image evidence.
         * The usual range, timestamp and slot checks below must still
         * establish a unique selection. */
        unsigned index = jitter_image_key(s, head);
        const int recent_recording = id->recorded >= id->committed &&
            id->recorded - id->committed >= 100000000ull &&
            now >= id->recorded && now - id->recorded < 100000000ull;
        if (s->magic != JITTER_SHM_MAGIC || !jitter_ledger_format(s) ||
            !s->seq_begin || (s->seq_begin & 1u) || !(s->flags & JITTER_SHM_FLAG_ACTIVE) ||
            id->uncertain || !id->stamp || id->stamp > id->committed ||
            (now - id->stamp >= 500000000ull && !recent_recording) ||
            !jitter_image_key(s, id->frame) ||
            a->serial <= id->serial || head <= id->frame ||
            head - id->frame >= JITTER_SHM_RING)
            return JSR_NO_MATCH;
        const uint64_t publications = head - id->frame, commits = a->serial - id->serial;
        if (commits != publications) {
            /* After a long recording the callback can be one publication
             * behind. There are exactly two possible slots. Require two
             * confirmations of both bindings, and the older one must
             * be fresh, postdate the recording and match this attachment.
             * A delayed match cannot acknowledge the head. */
            const unsigned older = jitter_image_key(s, head - 1);
            const uint64_t when = s->slots[(head - 1) % JITTER_SHM_RING].timestamp_ns;
            if (!recent_recording || commits != publications - 1 ||
                !older || older == index || when <= id->recorded || when > a->commit_ns ||
                id->image[older].hits < 2 || id->image[older].buffer != a->buffer ||
                id->image[index].hits < 2 || id->image[index].buffer == a->buffer)
                return JSR_NO_MATCH;
            index = older;
        }
        if (id->image[index].hits >= 2 && id->image[index].buffer != a->buffer)
            return JSR_NO_MATCH;
        for (unsigned i = 1; i <= JITTER_IMAGE_LIMIT; ++i)
            if (i != index && id->image[i].hits >= 2 && id->image[i].buffer == a->buffer)
                return JSR_NO_MATCH;
    } else if (!same || gap) {
        memset(id, 0, sizeof(*id));
        id->surface = a->surface;
        id->game = s->game_pid;
        id->chain = chain;
    }
    uint64_t pick = head;
    enum jsr_match match = JSR_LATEST;
    if (!id->serial) {
        /* Until the first receipt, the head can hide an older attachment.
         * Only consider an unacknowledged run if its beginning is still
         * in the ring. Preserve a lower bound on ambiguity so the next
         * serial can disambiguate when the producer stops running ahead. */
        if (s->pad1 & JITTER_PREVIOUS_ACK) {
            if (top->timestamp_ns > a->commit_ns) return JSR_NO_MATCH;
        } else {
            while (jitter_image_key(s, pick - 1)) {
                if (!pick || head - pick + 1 >= JITTER_SHM_RING) return JSR_NO_MATCH;
                const struct jitter_shm_slot *v = &s->slots[(pick - 1) % JITTER_SHM_RING];
                if (v->frame_idx != pick - 1 || !v->timestamp_ns ||
                    v->timestamp_ns >= s->slots[pick % JITTER_SHM_RING].timestamp_ns ||
                    now - v->timestamp_ns >= 100000000ull) return JSR_NO_MATCH;
                --pick;
            }
            /* The producer clears the whole index map on a new chain.
             * A hole inside another run does not mark its beginning. */
            for (uint64_t age = head - pick + 2; age < JITTER_SHM_RING; ++age)
                if (jitter_image_key(s, head - age)) return JSR_NO_MATCH;
            if (s->slots[pick % JITTER_SHM_RING].timestamp_ns > a->commit_ns)
                return JSR_NO_MATCH;
            if (pick != head)
                match = s->slots[(pick + 1) % JITTER_SHM_RING].timestamp_ns <= a->commit_ns
                            ? JSR_NO_MATCH : JSR_TIMED;
        }
    } else if (a->serial == id->serial) {
        if (id->uncertain || a->buffer != id->buffer || a->commit_ns != id->committed ||
            head < id->frame || head - id->frame >= JITTER_SHM_RING ||
            s->slots[id->frame % JITTER_SHM_RING].frame_idx != id->frame ||
            s->slots[id->frame % JITTER_SHM_RING].timestamp_ns != id->stamp)
            return JSR_NO_MATCH;
        pick = id->frame;
        match = JSR_SAME;
    } else {
        if (head <= id->frame || head - id->frame >= JITTER_SHM_RING ||
            a->serial - id->serial > head - id->frame ||
            s->slots[id->frame % JITTER_SHM_RING].frame_idx != id->frame ||
            s->slots[id->frame % JITTER_SHM_RING].timestamp_ns != id->stamp)
            return JSR_NO_MATCH;
        const uint64_t first = id->frame + (a->serial - id->serial);
        uint64_t eligible = 0, hits = 0, stamp = id->stamp;
        for (uint64_t i = id->frame + 1; ; ++i) {
            const struct jitter_shm_slot *slot = &s->slots[i % JITTER_SHM_RING];
            const unsigned index = jitter_image_key(s, i);
            if (!index || slot->frame_idx != i || slot->timestamp_ns <= stamp) return JSR_NO_MATCH;
            stamp = slot->timestamp_ns;
            if (i >= first && stamp <= a->commit_ns) {
                if (!eligible++) pick = i;
                const struct jsr_binding *b = &id->image[index];
                if (b->hits >= 2 && b->buffer == a->buffer) {
                    pick = i;
                    ++hits;
                }
            }
            if (i == head) break;
        }
        if (!eligible) return JSR_NO_MATCH;
        if (eligible > 1) {
            /* Keep a lower bound even when we cannot identify the frame.
             * A cold restart on the next commit could incorrectly accept a
             * newer publication for the rest of the backlog. The bound is
             * never rendered, repeated, learned from or acknowledged. */
            if (hits == 1) match = JSR_BUFFER;
            else {
                pick = first;
                match = JSR_NO_MATCH;
            }
        } else if (pick != head) {
            match = JSR_TIMED;
            /* The producer may stay one image ahead indefinitely, leaving
             * no opportunity for a head receipt. Serial distance is a
             * lower bound even after an ambiguous commit. When exactly
             * one new commit fits strictly between these publications,
             * the earlier image is proven independently of any buffer
             * association. Rebuild the map two confirmations at a time. */
            if (id->owner && !guarded_gap && a->serial - id->serial == 1 &&
                head - pick == 1 && jitter_image_key(s, id->frame) &&
                s->magic == JITTER_SHM_MAGIC && s->seq_begin && !(s->seq_begin & 1u) &&
                jitter_ledger_format(s) && jsr_valid_phase(s, pick, now)) {
                const uint64_t start = s->slots[pick % JITTER_SHM_RING].timestamp_ns;
                if (start < a->commit_ns && a->commit_ns < top->timestamp_ns &&
                    now - start < 100000000ull)
                    jsr_learn(id, jitter_image_key(s, pick), a->buffer);
            }
        } else if (!id->uncertain && head == id->frame + 1 && (s->pad1 & JITTER_PREVIOUS_ACK)) {
            jsr_learn(id, jitter_image_key(s, head), a->buffer);
        }
    }
    if (resume) memset(id->image, 0, sizeof(id->image));
    id->resumed = guarded_gap;
    id->serial = a->serial;
    id->buffer = a->buffer;
    id->committed = a->commit_ns;
    id->recorded = 0;
    id->frame = pick;
    id->stamp = s->slots[pick % JITTER_SHM_RING].timestamp_ns;
    id->uncertain = match == JSR_NO_MATCH;
    if (!id->uncertain) *selected = pick;
    return match;
}

struct jsr_history {
    uint32_t game, mode, pattern, flags, width, height, count;
    uint64_t frame, timestamp, surface;
    uint32_t chain;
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

/* The CPU may have applied a phase correction or flipped Y before
 * recording the image. A cycle must use a single projection. */
struct jsr_acc_label { uint32_t pattern, pid; int yflip, rotation; };

static inline int jsr_same_projection(const struct jsr_acc_label *a,
                                      const struct jsr_acc_label *b, unsigned steps) {
    return a->pattern == b->pattern && a->yflip == b->yflip && a->rotation == b->rotation &&
           ((b->pid + steps) & 3u) == (a->pid & 3u);
}

/* A delayed worker resolves an older slot. Count the incoming frame
 * against capacity, without letting it stand in for a previous sample. */
static inline int jsr_has_sources(int slots, int newest, int head, unsigned available, int needed) {
    if (needed < 1 || slots < needed || newest < 0 || newest >= slots || head < 0 || head >= slots) return 0;
    int lag = (newest + slots - head) % slots;
    return lag + needed <= slots && (unsigned)(lag + needed) <= available;
}

static inline int jsr_source_cycle(const struct jsr_acc_label *labels, int slots,
                                   int newest, int head, unsigned available, int depth) {
    if (depth < 4 || !jsr_has_sources(slots, newest, head, available, 4)) return 0;
    const struct jsr_acc_label *now = &labels[head];
    if (now->pattern != 1 && now->pattern != 5) return 0;
    for (int i = 1; i < 4; ++i) {
        if (!jsr_same_projection(now, &labels[jsr_history_slot(slots, head, i)], (unsigned)i)) return 0;
    }
    return 1;
}

/* The offset of a phase, in sixteenths of a source pixel (jitter_trial_layer.c). */
static inline const int8_t *jsr_phase_step(uint32_t pattern, uint32_t phase) {
    static const int8_t rgss[4][2] = {{-2,-6},{6,-2},{-6,2},{2,6}};
    static const int8_t grid[4][2] = {{-4,-4},{4,-4},{-4,4},{4,4}};
    return pattern == 5 ? grid[phase & 3u] : rgss[phase & 3u];
}

static inline int jsr_valid_phase(const struct jitter_shm_state *s, uint64_t wanted, uint64_t now) {
    const uint32_t phase = (uint32_t)(wanted & 3);
    const struct jitter_shm_slot *v = s ? &s->slots[wanted % JITTER_SHM_RING] : NULL;
    const int8_t *xy = jsr_phase_step(s ? s->pattern : 1, phase);
    if (!s || s->seq_begin != s->seq_end || !s->game_pid || !(s->flags & JITTER_SHM_FLAG_ACTIVE) ||
        !s->mode || s->mode > 3 || (s->pattern != 1 && s->pattern != 5) ||
        !s->target_w || !s->target_h || wanted > s->head_frame_idx ||
        s->head_frame_idx - wanted >= JITTER_SHM_RING ||
        v->frame_idx != wanted || !v->applied_passes || !v->applied_draws ||
        v->period != 4 || v->pid != phase || v->jx_q16 != xy[0] || v->jy_q16 != xy[1] ||
        !v->timestamp_ns || now < v->timestamp_ns || now - v->timestamp_ns >= 500000000ull) return 0;
    return 1;
}

static inline int jsr_source_sequence(struct jsr_history *h, const struct jitter_shm_state *s,
                                      uint64_t wanted, uint64_t now, const struct jsr_identity *id) {
    const uint64_t surface = id ? id->surface : 0;
    const uint32_t chain = id ? id->chain : 0;
    if (!jsr_valid_phase(s, wanted, now)) {
        h->count = 0;
        return JSR_INACTIVE;
    }
    const struct jitter_shm_slot *v = &s->slots[wanted % JITTER_SHM_RING];
    int same = h->count && h->surface == surface && h->chain == chain &&
               h->game == s->game_pid && h->mode == s->mode &&
               h->pattern == s->pattern && h->flags == jitter_phase_flags(s) &&
               h->width == s->target_w && h->height == s->target_h;
    if (same && h->frame == wanted && h->timestamp == v->timestamp_ns) return JSR_REPEAT;
    int next = same && (!id || !id->resumed) && wanted > h->frame && wanted - h->frame == 1 &&
               v->timestamp_ns > h->timestamp && v->timestamp_ns - h->timestamp < 500000000ull;
    h->game = s->game_pid; h->mode = s->mode; h->pattern = s->pattern; h->flags = jitter_phase_flags(s);
    h->surface = surface; h->chain = chain;
    h->width = s->target_w; h->height = s->target_h;
    h->frame = wanted; h->timestamp = v->timestamp_ns;
    if (!next) h->count = 1;
    else if (h->count < JITTER_SHM_RING) ++h->count;
    return next ? JSR_ADVANCE : JSR_RESTART;
}

static inline int jsr_sequence(struct jsr_history *h, const struct jitter_shm_state *s,
                               uint64_t wanted, uint64_t now) {
    return jsr_source_sequence(h, s, wanted, now, NULL);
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

/* A paired fold may legitimately start with no active jitter. Its
 * receipt still needs the same phase state, process, frame and sequence. */
static inline int jsr_ack_current(const struct jitter_shm_state *s, struct jitter_queue_ack a,
                                  uint64_t now, int active) {
    return s->magic == JITTER_SHM_MAGIC && jitter_ledger_format(s) &&
           !!(s->flags & JITTER_SHM_FLAG_ACTIVE) == !!active &&
           s->head_frame_idx == a.frame && a.seq && !(a.seq & 1u) &&
           s->seq_begin == a.seq && s->seq_end == a.seq && a.seq_end == a.seq &&
           s->game_pid == a.game_pid && jitter_queue_request(s, active, a.frame, now) &&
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
