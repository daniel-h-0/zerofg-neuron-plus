/* Diagnostic build only. The compositor thread owns events and source IDs.
 * SurfaceControl callbacks transfer present fences, never release fences.
 * Nothing here waits on a fence, a renderer or a logging thread. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct zpanel_tx {
    uint64_t id, tx, start;
    int phase, extras;
};

#ifdef DD_ZERO_PRIVATE
/* Direct ZeroFG only. No handles, GPU time estimates or queued inference.
 * A source switch invalidates every observation, including partial plans. */
enum zp_reason {
    ZP_KEPT = 1, ZP_NO_PLAN, ZP_EMPTY, ZP_REFILL, ZP_NO_VIEW, ZP_PACED, ZP_INCOMPLETE, ZP_UNMAPPED
};
struct zp_gpu {
    uint64_t id, a, b, planned, target, desired;
    uint32_t bits[3], requested, reason;
    int active, copying;
};
__attribute__((visibility("hidden"))) struct zp_gpu *zpanel_gpu(void);
__attribute__((visibility("hidden"))) void zpanel_record(uint64_t, uint64_t, unsigned, float);
#endif
__attribute__((visibility("hidden"))) uint64_t zpanel_current(void);
__attribute__((visibility("hidden"))) void zpanel_select(uint64_t);
__attribute__((visibility("hidden"))) void zpanel_event(
    char, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
__attribute__((visibility("hidden"))) struct zpanel_tx zpanel_prepare(uint64_t, int, int);
__attribute__((visibility("hidden"))) void zpanel_complete(struct zpanel_tx, int64_t, int);
#ifdef __cplusplus
}
#endif

#ifdef ZPANEL_IMPLEMENTATION
#ifdef DD_ZERO_PRIVATE
#include "zero_app_config.h"
#include <string.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/sync_file.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

/* Do not reuse a file across launches or write to a caller-selected path. */
enum { ZPANEL_CAP = 64, ZPANEL_MAX_EVENTS = 2800000 };
static int zp_fd = -1;
static uint64_t zp_seq, zp_selected, zp_tx, zp_lines;
static _Atomic unsigned zp_drops;
static struct zp_report {
    _Atomic int state; /* 0 free, 1 callback writing, 2 ready for compositor */
    struct zpanel_tx tag;
    uint64_t latch, callback;
    int fd;
} zp_box[ZPANEL_CAP];

/* HTP and the timeline observer can return before an observation exists
 * or after another source was drawn. Only the compositor writes the log.
 * Each producer transfers an immutable row keyed by the SR ticket. */
static struct zp_clock {
    _Atomic int state;
    char op;
    uint64_t ticket, a, b, c, d, e, f;
} zp_clocks[ZPANEL_CAP];

static inline void zp_publish(char op, uint64_t ticket, uint64_t a, uint64_t b,
                              uint64_t c, uint64_t d, uint64_t e, uint64_t f) {
    for (unsigned i = 0; i < ZPANEL_CAP; ++i) {
        struct zp_clock *p = &zp_clocks[(ticket + i) % ZPANEL_CAP];
        int free_slot = 0;
        if (!atomic_compare_exchange_strong_explicit(&p->state, &free_slot, 1,
                                                      memory_order_acquire, memory_order_relaxed)) continue;
        p->op = op;
        p->ticket = ticket;
        p->a = a; p->b = b; p->c = c;
        p->d = d; p->e = e; p->f = f;
        atomic_store_explicit(&p->state, 2, memory_order_release);
        return;
    }
    atomic_fetch_add_explicit(&zp_drops, 1, memory_order_relaxed);
}

static uint64_t zp_time(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

#ifdef DD_ZERO_PRIVATE
static _Thread_local struct zp_gpu zp_batch;
struct zp_gpu *zpanel_gpu(void) { return &zp_batch; }
void zpanel_record(uint64_t a, uint64_t b, unsigned index, float phase) {
    _Static_assert(sizeof(phase) == sizeof(uint32_t), "need 32-bit float");
    if (!zp_batch.id || index >= 3 || !(phase > 0 && phase < 1)) return;
    zp_batch.a = a;
    zp_batch.b = b;
    memcpy(&zp_batch.bits[index], &phase, sizeof(phase));
}
#endif

uint64_t zpanel_current(void) { return zp_selected; }
void zpanel_select(uint64_t id) {
    zp_selected = id;
#ifdef DD_ZERO_PRIVATE
    /* The standalone GPU checker includes the SR hook but has no trace. */
    zp_batch = (struct zp_gpu){0};
#endif
}

void zpanel_event(char op, uint64_t id, uint64_t a, uint64_t b, uint64_t c,
                  uint64_t d, uint64_t e, uint64_t f) {
    if (zp_fd < 0 || !id) return;
    char text[256];
    int n = snprintf(text, sizeof(text),
                     "%c,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
                     ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u\n",
                     op, ++zp_lines, zp_time(), id, a, b, c, d, e, f,
                     atomic_load_explicit(&zp_drops, memory_order_relaxed));
    if (zp_lines >= ZPANEL_MAX_EVENTS || n <= 0 || (size_t)n >= sizeof(text) ||
        write(zp_fd, text, (size_t)n) != n) {
        close(zp_fd);
        zp_fd = -2; /* a truncated stream never silently resumes */
    }
}

struct zpanel_tx zpanel_prepare(uint64_t id, int phase, int extras) {
    struct zpanel_tx tag = {0};
    if (id && zp_fd >= 0) {
        tag = (struct zpanel_tx){id, ++zp_tx, zp_time(), phase, extras};
#ifdef DD_ZERO_PRIVATE
        const int direct = zp_batch.active && zp_batch.id == id;
        const uint32_t bits = direct && phase >= 0 && phase < extras && phase < 3
            ? zp_batch.bits[phase] : 0;
        zpanel_event('T', id, tag.tx, tag.start, phase, extras, bits, direct ? zp_batch.planned : 0);
#else
        zpanel_event('T', id, tag.tx, tag.start, phase, extras, 0, 0);
#endif
    }
    return tag;
}

/* Binder may call this concurrently, including during a surface replacement. */
void zpanel_complete(struct zpanel_tx tag, int64_t latch, int fd) {
    if (tag.tx) {
        for (unsigned i = 0; i < ZPANEL_CAP; ++i) {
            struct zp_report *r = &zp_box[(tag.tx + i) % ZPANEL_CAP];
            int empty = 0;
            if (!atomic_compare_exchange_strong_explicit(&r->state, &empty, 1,
                                                          memory_order_acquire, memory_order_relaxed)) continue;
            r->tag = tag;
            r->latch = latch > 0 ? (uint64_t)latch : 0;
            r->callback = zp_time();
            r->fd = fd;
            atomic_store_explicit(&r->state, 2, memory_order_release);
            return;
        }
        atomic_fetch_add_explicit(&zp_drops, 1, memory_order_relaxed);
    }
    if (fd >= 0) close(fd);
}

/* The latest point in a composite fence is the observed signal. Missing,
 * pending, error and zero timestamps are distinct from actual presentation. */
static int zp_signal(int fd, uint64_t *when) {
    if (fd < 0) return 2;
    struct sync_fence_info points[8];
    struct sync_file_info info = {.num_fences = 8, .sync_fence_info = (uintptr_t)points};
    if (ioctl(fd, SYNC_IOC_FILE_INFO, &info) != 0 || info.num_fences > 8) return 3;
    if (info.status == 0) return 1;
    if (info.status < 0 || !info.num_fences) return 4;
    uint64_t t = 0;
    for (unsigned i = 0; i < info.num_fences; ++i) {
        if (points[i].status <= 0 || !points[i].timestamp_ns) return 5;
        if (t < points[i].timestamp_ns) t = points[i].timestamp_ns;
    }
    *when = t;
    return 0;
}

static void zp_collect(void) {
    uint64_t now = zp_time();
    for (unsigned i = 0; i < ZPANEL_CAP; ++i) {
        struct zp_clock *p = &zp_clocks[i];
        if (atomic_load_explicit(&p->state, memory_order_acquire) != 2) continue;
        zpanel_event(p->op, p->ticket, p->a, p->b, p->c, p->d, p->e, p->f);
        atomic_store_explicit(&p->state, 0, memory_order_release);
    }
    for (unsigned i = 0; i < ZPANEL_CAP; ++i) {
        struct zp_report *r = &zp_box[i];
        if (atomic_load_explicit(&r->state, memory_order_acquire) != 2) continue;
        uint64_t signal = 0;
        int result = zp_signal(r->fd, &signal);
        if (result == 1 && now >= r->callback && now - r->callback < 250000000) continue;
        if (r->fd >= 0) close(r->fd);
        zpanel_event('P', r->tag.id, r->tag.tx, r->latch, r->callback, signal, result, 0);
        atomic_store_explicit(&r->state, 0, memory_order_release);
    }
}

static uint64_t zp_begin(void) {
#ifdef DD_ZERO_PRIVATE
    if (zp_fd == -1) {
        char name[256];
        int n = snprintf(name, sizeof(name), ZERO_ROOT "panel-%" PRIu64 ".csv", zp_time());
        if (n > 0 && (size_t)n < sizeof(name))
            zp_fd = open(name, O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600);
    }
#endif
    zp_collect();
#ifdef DD_ZERO_PRIVATE
    zpanel_select(zp_fd < 0 ? 0 : ++zp_seq);
    zp_batch.id = zp_selected;
#else
    zp_selected = zp_fd < 0 ? 0 : ++zp_seq;
#endif
    return zp_selected;
}
#endif
