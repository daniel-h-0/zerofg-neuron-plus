#pragma once
/* Each writer runs on its own compositor callback. No frame IDs, package names,
 * filenames or arbitrary strings cross into the UI. A sample is a command
 * recorded (SR), a completed accelerator job (Neuron+) or a complete output group
 * submitted by DD. None of these measure display scanout. */
#include "zero_app_config.h"
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static inline uint64_t zero_live_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_BOOTTIME, &now)) return 0;
    return (uint64_t)now.tv_sec * 1000u + (unsigned)now.tv_nsec / 1000000u;
}

static inline void zero_live_publish(const char *path, const char *temp, const char *msg) {
    int fd = open(temp, O_CREAT|O_TRUNC|O_WRONLY|O_CLOEXEC|O_NOFOLLOW, 0600);
    if (fd < 0) return;
    size_t size = strlen(msg);
    int ok = write(fd, msg, size) == (ssize_t)size;
    if (close(fd) == 0 && ok && rename(temp, path) == 0) return;
    unlink(temp);
}

struct zero_live_window {
    uint64_t from, last;
    unsigned total, a, b, c, hits;
};

static inline int zero_live_sample(struct zero_live_window *w, uint64_t now, int changed,
                                   unsigned a, unsigned b, unsigned c) {
    if (changed || !w->last || now < w->last || now - w->last > 1500u) {
        memset(w, 0, sizeof(*w));
        w->from = now;
    }
    w->last = now;
    ++w->total;
    w->a += a;
    w->b += b;
    w->hits += (b != 0);
    w->c += c;
    return now && now - w->from >= 500u;
}

static inline void zero_live_next(struct zero_live_window *w) {
    w->from = w->last;
    w->total = w->a = w->b = w->c = w->hits = 0;
}

static inline void zero_live_sr(unsigned iw, unsigned ih, unsigned ow, unsigned oh,
                                unsigned route, unsigned flags, int grid, int locked, int detail) {
    static struct zero_live_window w;
    static unsigned config[6];
    // Per-frame observations. Never reset the half-second window because a
    // split was unavailable or the timeline path yielded to a host wait.
    static unsigned split, current, timeline, resizes;
    static unsigned previous, switches, gap, longest;
    const unsigned schedule = flags >> 5;
    flags &= 31u;
    const unsigned next[6] = {iw, ih, ow, oh, route, flags};
    const int changed = memcmp(config, next, sizeof(next)) != 0;
    /* A changing spatial input can otherwise prevent publication indefinitely.
     * Keep the same target, model and flags. Exclude unsupported sizes, temporal
     * history and older routes whose model can change with the ratio. */
    const int resized = changed && (route == 4u || route == 5u) && (flags & 3u) == 1u &&
        memcmp(config + 2, next + 2, 4 * sizeof(unsigned)) == 0;
    if (changed) memcpy(config, next, sizeof(next));
    const int ready = zero_live_sample(&w, zero_live_ms(), changed && !resized, grid != 0, locked != 0, detail != 0);
    /* Never join observations across windows. The reader can miss a
     * publication and has no evidence about the intervening draws. */
    const int ordered = route == 5u && (flags & 5u) == 5u;
    if (w.total == 1) {
        split = current = timeline = resizes = switches = gap = longest = 0;
    } else {
        resizes += resized;
        if (ordered) switches += previous != (unsigned)(grid != 0);
    }
    if (ordered) {
        previous = grid != 0;
        gap = grid ? 0 : gap + 1;
        if (longest < gap) longest = gap;
    }
    split += schedule & 1u;
    current += (schedule >> 1) & 1u;
    timeline += (schedule >> 2) & 1u;
    if (!ready) return;
    char msg[192];
    /* A mixed-size S4 takes precedence over S5. Only steady ZeroSR
     * NPU windows report correction transitions and the longest miss run. */
    int n = snprintf(msg, sizeof(msg), "%s %llu %u %u %u %u %u %u %u %u %u %u %u %u %u",
                     resizes ? "S4" : ordered ? "S5" : "S3", (unsigned long long)w.last, iw, ih, ow, oh, route,
                     flags, w.total, w.a, w.b, w.c, split, current, timeline);
    if (n < 0 || (size_t)n >= sizeof(msg)) return;
    if (resizes || ordered) {
        int extra = resizes ? snprintf(msg + n, sizeof(msg) - (size_t)n, " %u", resizes)
                            : snprintf(msg + n, sizeof(msg) - (size_t)n, " %u %u", switches, longest);
        if (extra < 0 || (size_t)extra >= sizeof(msg) - (size_t)n) return;
    }
    zero_live_publish(ZERO_ROOT "sr.live", ZERO_ROOT "sr.live.tmp", msg);
    zero_live_next(&w);
}

/* What holds the temporal resolve back, for the one line the app shows then:
 *
 *     H1 <CLOCK_BOOTTIME ms> <hold> <verdict> <low> <game>
 *
 * Normal holds collect JSR_HOLD_* bits for one game over half a second.
 * The two draw classes have separate verdicts. Before frame identity is
 * established, report the ledger producer and code 64 alone. Old readers
 * ignore this code. Never attach a previous game's verdict to it.
 * Called once a frame that is new to the resolve. Written when a bit, a verdict
 * or the process is new, at most once in 100 ms, and at the end of each half
 * second, so that the reader's age limit holds while frames arrive. */
enum { ZERO_HOLD_UNMATCHED = 64 };
static inline void zero_live_hold(unsigned hold, unsigned verdict, unsigned low, unsigned game) {
    static uint64_t from, last, wrote;
    static unsigned owner, bits, sent[4];
    static int any;
    const uint64_t now = zero_live_ms();
    if (!now) return;
    const int unmatched = hold == ZERO_HOLD_UNMATCHED;
    if (unmatched) {
        if (!game) return;
        verdict = low = 0;
    }
    if (!any || now < last || now - last > 1500u) any = 0;
    if (!any) from = now;
    if (!any || owner != game || unmatched != (bits == ZERO_HOLD_UNMATCHED)) bits = 0;
    owner = game;
    last = now;
    bits |= unmatched ? ZERO_HOLD_UNMATCHED : hold & 63u;
    const int news = !any || (bits & ~sent[0]) || unmatched != (sent[0] == ZERO_HOLD_UNMATCHED) ||
                     verdict != sent[1] || low != sent[2] || game != sent[3];
    const int end = now - from >= 500u;
    if (!end && !(news && (!any || now - wrote >= 100u))) return;
    char msg[96];
    snprintf(msg, sizeof(msg), "H1 %llu %u %u %u %u", (unsigned long long)now, bits, verdict, low, game);
    zero_live_publish(ZERO_ROOT "hold.live", ZERO_ROOT "hold.live.tmp", msg);
    sent[0] = bits;
    sent[1] = verdict;
    sent[2] = low;
    sent[3] = game;
    any = 1;
    wrote = now;
    if (end) {
        from = now;
        bits = 0;
    }
}

static inline void zero_live_job(unsigned height, unsigned mode, unsigned requested, unsigned generated, double ms,
                                 unsigned width_in, unsigned height_in, unsigned method, unsigned pw, unsigned ph) {
    static struct zero_live_window w;
    static unsigned config[7];
    const unsigned next[7] = {height, mode, width_in, height_in, method, pw, ph};
    const int changed = memcmp(config, next, sizeof(next)) != 0;
    if (changed) memcpy(config, next, sizeof(next));
    /* Record the average successful pair time. Jobs with a failed reply
     * count towards the denominator for coverage, never for timing. */
    unsigned us = generated && ms > 0.0 && ms < 10000.0 ? (unsigned)(ms*1000.0 + 0.5) : 0;
    if (!zero_live_sample(&w, zero_live_ms(), changed, requested, generated, us)) return;
    /* Native planes keep the original N2 record. A fitted job also identifies the
     * actual game plane, fit method and valid picture inside the DSP canvas. */
    char msg[192];
    const int len = snprintf(msg, sizeof(msg), "%s %llu %u %u %u %u %u %u %u", method ? "N3" : "N2",
                             (unsigned long long)w.last, height, mode, w.total, w.hits, w.a, w.b,
                             w.hits ? w.c / w.hits : 0u);
    if (method && len > 0 && (size_t)len < sizeof(msg))
        snprintf(msg + len, sizeof(msg) - (size_t)len, " %u %u %u %u %u", width_in, height_in, method, pw, ph);
    zero_live_publish(ZERO_ROOT "fg.live", ZERO_ROOT "fg.live.tmp", msg);
    zero_live_next(&w);
}

/* P2 counts one real endpoint and its extra slots per complete group.
 * The presenter has applied all buffer transactions or received successful
 * or suboptimal results for every Vulkan present. The first group after a
 * reset starts the clock. Each later group closes one interval.
 * State is 0 for GPU, otherwise 1 + fge_neuron_session_state(). */
static inline void zero_live_output(int state, unsigned generated) {
    static struct zero_live_window w;
    static int last;
    uint64_t now = zero_live_ms();
    if (state != last || !w.last || now < w.last || now - w.last > 1500u) {
        last = state;
        memset(&w, 0, sizeof(w));
        w.from = w.last = now;
        return;
    }
    if (!zero_live_sample(&w, now, 0, generated, 0, 0)) return;
    char msg[160];
    snprintf(msg, sizeof(msg), "P2 %llu %d %llu %u %u",
             (unsigned long long)w.last, state, (unsigned long long)(w.last - w.from),
             w.total, w.a);
    zero_live_publish(ZERO_ROOT "output.live", ZERO_ROOT "output.live.tmp", msg);
    zero_live_next(&w);
}
