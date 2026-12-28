/* CPU replay for the 24-picture startup controls. The source interval
 * between inputs 7 and 8 is varied around the history reset boundary.
 * Keep detector approval separate from the temporal draw count. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "jitter_verify.h"

#ifdef NDEBUG
#error This evidence check requires assertions
#endif

enum { FRAMES = 192, PERIOD = 24 };
static uint8_t crop[PERIOD][JSR_PROBE_N * 4];
static float shift[FRAMES][2];

static void inputs(int w, int h, const char *clip, const char *labels) {
    FILE *in = fopen(clip, "rb"), *trace = fopen(labels, "r");
    assert(in && trace);
    assert(!fseek(in, 0, SEEK_END) && ftell(in) == 4L * PERIOD * w * h);
    for (int i = 0; i < PERIOD; ++i) {
        for (int y = 0; y < JSR_PROBE_H; ++y) {
            const long row = i * h + (h - JSR_PROBE_H) / 2 + y;
            const long offset = 4 * (row * w + (w - JSR_PROBE_W) / 2);
            assert(!fseek(in, offset, SEEK_SET));
            assert(fread(crop[i] + 4 * y * JSR_PROBE_W, 4, JSR_PROBE_W, in) == JSR_PROBE_W);
        }
    }
    for (int i = 0; i < FRAMES; ++i) {
        int f, p;
        assert(fscanf(trace, "%d%d%f%f", &f, &p, &shift[i][0], &shift[i][1]) == 4);
        assert(f == i && p == i % 4);
        const int8_t *expected = jsr_phase_step(1, p);
        for (int j = 0; j < 2; ++j) assert(shift[i][j] * 16.f == expected[j]);
    }
    int extra;
    assert(fscanf(trace, "%d", &extra) == EOF && feof(trace));
    assert(!fclose(in) && !fclose(trace));
}

static void replay(int w, int h, uint64_t interval) {
    static struct jsr_verify v;
    memset(&v, 0, sizeof(v));
    struct jsr_history history = {0};
    struct jitter_shm_state s = {
        .magic = JITTER_SHM_MAGIC, .version = JITTER_SHM_VERSION, .mode = 2, .pattern = 1,
        .game_pid = 4242, .target_w = w, .target_h = h, .flags = JITTER_SHM_FLAG_ACTIVE
    };
    uint64_t time = 1000000000;
    int pending = -1, first = -1, locks = 0, probe = -1;
    for (int i = 0; i < FRAMES; ++i) {
        time += i == 8 ? interval : 16666667;
        const uint64_t id = 1000 + i;
        s.head_frame_idx = id;
        s.seq_begin = s.seq_end = 2 * (i + 1);
        s.slots[id % JITTER_SHM_RING] = (struct jitter_shm_slot){
            id, time, i % 4, 4, lroundf(16 * shift[i][0]), lroundf(16 * shift[i][1]), 1, 204
        };
        const int step = jsr_source_sequence(&history, &s, id, time, NULL);
        assert(step == ((i == 0 || (i == 8 && interval >= 500000000)) ? JSR_RESTART : JSR_ADVANCE));
        if (step == JSR_RESTART) {
            v.ring_n = v.candidate = v.starts = v.recheck = 0;
            pending = probe = -1;
        }
        if (jsr_verify_bind(&v, s.game_pid, s.mode, s.pattern, jitter_phase_flags(&s))) pending = -1;
        jsr_verify_admit(&v, step, 204);
        v.auto_phase = 1;
        if (history.count == JITTER_SHM_RING) {
            if (probe < 0) probe = i;
            const int cls = jsr_verify_class(&v, 204, 1);
            if (jsr_verify_switch(&v, cls)) pending = -1;
            if (pending >= 0) {
                const int event = jsr_verify_push(&v, 1000 + pending, shift[pending][0],
                    shift[pending][1], 204, crop[pending % PERIOD], JSR_PROBE_RGBA8, 1., 1, 1, 1, NULL);
                assert(event != JSR_EVENT_PHASE && event != JSR_EVENT_FLIP);
                pending = -1;
            }
            if (jsr_verify_open(&v, cls)) pending = i;
        }
        v.need = 1;
        int hold;
        locks += jsr_verify_lock(&v, 1, 1, &hold);
        assert(locks == (i < 7 ? 0 : i - 6));
        if (v.verdict == JSR_VERIFY_PASS && first < 0) first = i;
        assert(v.verdict == (first < 0 ? JSR_VERIFY_NONE : JSR_VERIFY_PASS));
    }
    printf("%d %llu %d %d %d\n", h, (unsigned long long)interval, probe, first, locks);
}

int main(int argc, char **argv) {
    assert(argc == 4 && (!strcmp(argv[1], "540") || !strcmp(argv[1], "720")));
    const int h = atoi(argv[1]), w = 16 * h / 9;
    inputs(w, h, argv[2], argv[3]);
    const uint64_t intervals[] = {16666667, 437000000, 499999999, 500000000, 1101000000};
    for (unsigned i = 0; i < sizeof(intervals)/sizeof(*intervals); ++i)
        replay(w, h, intervals[i]);
    return 0;
}
