/*
 * jitter_shm.h — Lock-free shared phase ledger between VK_LAYER_THOR_jitter_trial (game process)
 * and DroidDeck's Wayland/Vulkan compositor (libdroiddeckwayland.so).
 *
 * Present publishes a provisional head before entering the driver.
 * Readers require a matching, nonzero even sequence. Submit-only
 * producers publish after a successful submission.
 */
#ifndef THOR_JITTER_SHM_H
#define THOR_JITTER_SHM_H

#include <stdint.h>

#define JITTER_SHM_MAGIC   0x544A4954u /* 'TJIT' */
#define JITTER_SHM_VERSION 1u
#define JITTER_SHM_EXTENDED 2u
#define JITTER_SHM_RING    8u

#define JITTER_SHM_FLAG_ACTIVE (1u << 0)
#define JITTER_SHM_FLAG_FLIP_Y (1u << 1)
#define JITTER_SHM_FLAG_WGUARD (1u << 2)
/* Producer accepts a bounded extension on the ordinary queue receipt.
 * Older consumers ignore the bit and respond with the original period. */
#define JITTER_SHM_FLAG_FEEDBACK (1u << 3)
/* Some of this process's shift reached passes that only the wide rules accept
 * (jitter_trial_layer.c, "which passes show the scene"). The consumer can send
 * the process back to the classic rules with classic_pid in the skip file. */
#define JITTER_SHM_FLAG_WIDE (1u << 4)
/* The game draws nothing with a depth buffer, so nothing tells a scene from a
 * page. The consumer waits for a picture that follows before it uses a phase. */
#define JITTER_SHM_FLAG_FLAT (1u << 5)
/* The scene's passes also move vertices with w == 1 (an orthographic camera),
 * because the consumer named the process with ortho_pid in the skip file. */
#define JITTER_SHM_FLAG_ORTHO (1u << 6)
/* They do not yet, but would: the wide rules are in force and the game draws solid
 * geometry. Without this bit ortho_pid changes nothing. */
#define JITTER_SHM_FLAG_ORTHO_OFFER (1u << 7)
#define JITTER_FEEDBACK_MAX_US 26250u

struct jitter_shm_slot {
    uint64_t frame_idx;      /* game frame index that just completed & presented */
    uint64_t timestamp_ns;   /* CLOCK_MONOTONIC ns at present */
    uint32_t pid;            /* phase index in [0, period-1] */
    uint32_t period;         /* 1, 2, 4, or 8 */
    int32_t  jx_q16;         /* exact 1/16 px offset X in [-7, +7] */
    int32_t  jy_q16;         /* exact 1/16 px offset Y in [-7, +7] */
    uint32_t applied_passes; /* jittered passes in this frame */
    uint32_t applied_draws;  /* jittered draws in this frame */
};

struct jitter_shm_state {
    uint32_t seq_begin;      /* seqlock: must match seq_end and be even/non-zero */
    uint32_t magic;          /* JITTER_SHM_MAGIC */
    uint32_t version;        /* JITTER_SHM_VERSION or JITTER_SHM_EXTENDED */
    uint32_t flags;          /* JITTER_SHM_FLAG_* */
    uint32_t mode;           /* 0=off, 1=viewport, 2=spirv (3 was sampleloc) */
    uint32_t pattern;        /* 0=off, 1=rgss4, 2=halton8, 3=diag2, 4=fixed, 5=grid2x2 */
    uint32_t target_w;       /* jittered 3D render width */
    uint32_t target_h;       /* jittered 3D render height */
    uint32_t swap_w;         /* swapchain width */
    uint32_t swap_h;         /* swapchain height */
    uint32_t game_pid;       /* game process PID */
    uint32_t pad0;
    uint64_t head_frame_idx; /* latest frame_idx written into slots[head_frame_idx % RING] */
    struct jitter_shm_slot slots[JITTER_SHM_RING];
    uint32_t seq_end;        /* must equal seq_begin */
    uint32_t pad1;
};

/* Optional present identity in the former v1 padding word. Feedback
 * enables this automatically. The independent switch adds no pacing.
 * Bits 0..23 are eight 3-bit image indices plus one (zero = unknown).
 * The upper byte identifies the chain generation and reports whether
 * the preceding present received its own matching submission receipt.
 * Older layers leave the whole word zero. No size or offset changes. */
#define JITTER_IMAGES_PRESENT (1u << 31)
#define JITTER_PREVIOUS_ACK   (1u << 30)
#define JITTER_CHAIN_MASK     0x3f000000u
#define JITTER_IMAGES_MASK    0x00ffffffu

static inline uint32_t jitter_image_slot(uint32_t word, uint64_t frame) {
    return (word >> (3u * (frame % JITTER_SHM_RING))) & 7u;
}

/* Each of the eight tags has a second three-bit field in flags[31:8].
 * Exactly one field may be nonzero. Codes 1..7 stay in pad1. Codes
 * 8..14 leave a zero there. Mark the whole snapshot v2 until the last
 * extended slot ages out. A v1 reader must also reject a narrow head
 * after a wide slot: an apparent hole can look like the beginning of
 * an unacknowledged run and bind the wrong image on a cold start.
 * Per-slot data must never count as a change of jitter convention. */
#define JITTER_IMAGE_LIMIT 14u
#define JITTER_PHASE_MASK 0xffu
static inline int jitter_ledger_format(const struct jitter_shm_state *s) {
    const uint32_t high = s->flags >> 8;
    if (s->version == JITTER_SHM_VERSION) return !high;
    if (s->version != JITTER_SHM_EXTENDED || !high ||
        !(s->flags & JITTER_SHM_FLAG_ACTIVE) || !(s->pad1 & JITTER_IMAGES_PRESENT) ||
        !(s->pad1 & JITTER_CHAIN_MASK)) return 0;
    /* Reject conflicting tags in older slots too, before any reader
     * uses an apparent gap to delimit a run. */
    for (unsigned k = 0; k < JITTER_SHM_RING; ++k)
        if (jitter_image_slot(high, k) && jitter_image_slot(s->pad1, k)) return 0;
    return 1;
}
static inline uint32_t jitter_phase_flags(const struct jitter_shm_state *s) {
    return s->pad1 & JITTER_IMAGES_PRESENT ? s->flags & JITTER_PHASE_MASK : s->flags;
}
static inline uint32_t jitter_image_key(const struct jitter_shm_state *s, uint64_t frame) {
    if (!(s->pad1 & JITTER_IMAGES_PRESENT)) return 0;
    uint32_t low = jitter_image_slot(s->pad1, frame);
    uint32_t high = s->version == JITTER_SHM_EXTENDED ? jitter_image_slot(s->flags >> 8, frame) : 0;
    if (low && high) return 0;
    return high ? 7u + high : low;
}

/* Existing v1 readers reject mismatched sequence words. Set the low
 * bit on provisional writes and invert the last byte as well. A short
 * seal cannot make the two words equal on the little-endian targets. */
#define JITTER_PRESENT_PENDING 0x80000001u
static inline int jitter_present_pending(const struct jitter_shm_state *s) {
    return s->seq_end && !(s->seq_end & 1u) &&
           (s->seq_begin ^ s->seq_end) == JITTER_PRESENT_PENDING;
}

/* Compositor-local metadata. Never part of the shared file. */
struct jitter_attachment {
    uint64_t surface, serial, commit_ns, buffer;
    uint32_t width, height;
};

/* Optional return channel immediately after the v1 ledger. Only the game
 * writes the ledger. Only the compositor writes this receipt, after queue
 * submission. Neither writer truncates the other record. */
#define JITTER_QUEUE_REQUEST 0x5141434bu
struct jitter_queue_ack {
    uint64_t timestamp_ns, frame;
    uint32_t game_pid, seq, interval_us, seq_end;
};

/* Admission for the optional pacing hint only. Never feed this predicate
 * into the temporal history or spatial residual selection. */
static inline int jitter_queue_request(const struct jitter_shm_state *s, int active,
                                        uint64_t frame, uint64_t now) {
    if (!s || s->seq_begin != s->seq_end || s->pad0 != JITTER_QUEUE_REQUEST || !s->game_pid) return 0;
    const struct jitter_shm_slot *slot = &s->slots[s->head_frame_idx % JITTER_SHM_RING];
    if (slot->frame_idx != s->head_frame_idx || !slot->timestamp_ns ||
        now < slot->timestamp_ns || now - slot->timestamp_ns >= 100000000ull) return 0;
    return active ? frame == s->head_frame_idx : !(s->flags & JITTER_SHM_FLAG_ACTIVE);
}

static inline int jitter_queue_state(struct jitter_queue_ack want, struct jitter_queue_ack got) {
    if (!want.timestamp_ns || !got.timestamp_ns || !want.game_pid ||
        got.game_pid != want.game_pid || !got.seq || (got.seq & 1u) ||
        got.seq != got.seq_end || got.interval_us < 16667 || got.interval_us > 25000) return -1;
    if (got.frame == want.frame && got.timestamp_ns == want.timestamp_ns &&
        got.seq == want.seq) return 1;
    /* No consumer, stale consumer or another producer. Never block for it. */
    if (got.frame >= want.frame || got.timestamp_ns >= want.timestamp_ns ||
        want.timestamp_ns - got.timestamp_ns >= 100000000ull) return -1;
    return 0;
}

#endif
