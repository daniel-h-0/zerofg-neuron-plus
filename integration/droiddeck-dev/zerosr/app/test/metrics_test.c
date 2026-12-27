/* cc -std=gnu11 -I<staged zero_app_config.h> metrics_test.c
 * Run in a private temporary directory with ZERO_ROOT set to "./". */
#include <assert.h>
#include <time.h>
#include <sys/stat.h>
#include <errno.h>

static long tick;
static int sample_clock(clockid_t id, struct timespec *t) {
    assert(id == CLOCK_BOOTTIME);
    t->tv_sec = tick / 1000;
    t->tv_nsec = (tick % 1000) * 1000000;
    return 0;
}
#define clock_gettime sample_clock
#include "../zero_metrics.h"

static void expect(const char *path, const char *expected) {
    struct stat st;
    char msg[200] = {0};
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    FILE *f = fopen(path, "r");
    assert(f);
    assert(fread(msg, 1, sizeof(msg), f) == strlen(expected));
    assert(!strcmp(msg, expected));
    assert(fclose(f) == 0);
}

int main(void) {
    assert(!strcmp(ZERO_ROOT, "./"));
    tick = 1000;
    zero_live_sr(960, 540, 1920, 1080, 1, 7, 1, 0, 0);
    zero_live_output(0, 2);
    tick += 100;
    for (int i = 0; i <= 5; ++i, tick += 100) {
        unsigned timing = (i >= 1 ? 32 : 0) | (i >= 2 ? 64 : 0) | (i >= 4 ? 128 : 0);
        zero_live_sr(1280, 720, 1920, 1080, 3, 23 | timing, i != 1, i >= 2, i >= 3);
        zero_live_output(2, i != 0);
        zero_live_job(1080, 70, 2, i == 0 ? 0 : 2, 4.0 + i, 1920, 1080, 0, 1920, 1080);
        if (i < 5) assert(access("sr.live", F_OK) < 0 && errno == ENOENT);
    }
    expect("sr.live", "S3 1600 1280 720 1920 1080 3 23 6 5 4 3 5 4 2");
    for (int i = 0; i < 5; ++i) {
        tick = 1700 + i * 100;
        zero_live_sr(1280, 720, 1920, 1080, 3, 23, 1, 0, 0);
    }
    expect("sr.live", "S3 2100 1280 720 1920 1080 3 23 5 5 0 0 0 0 0");
    /* Always resize. Each spatial route gets its own window and the
     * final size alone cannot identify which frames were corrected. */
    for (unsigned mode = 4; mode <= 5; ++mode) {
        for (int i = 0; i < 6; ++i) {
            tick += 100;
            zero_live_sr(1280 + (i % 2), 720, 1920, 1080, mode, 5, mode == 4, 0, 0);
        }
        expect("sr.live", mode == 4 ? "S4 2700 1281 720 1920 1080 4 5 6 6 0 0 0 0 0 5" :
                                     "S4 3300 1281 720 1920 1080 5 5 6 0 0 0 0 0 0 5");
    }
    /* A change between windows does not mix sizes within either window. */
    for (int i = 0; i < 5; ++i) {
        tick += 100;
        zero_live_sr(1280, 719, 1920, 1080, 5, 5, i >= 2, 0, 0);
    }
    expect("sr.live", "S5 3800 1280 719 1920 1080 5 5 5 3 0 0 0 0 0 1 2");
    /* A different target, temporal route, disabled support or a clock
     * gap still splits windows. No resize count leaks through the gap. */
    tick = 3900;
    zero_live_sr(1280, 719, 1920, 1080, 5, 5, 1, 0, 0);
    tick += 100;
    zero_live_sr(1280, 720, 1920, 1080, 5, 5, 1, 0, 0);
    tick += 400;
    zero_live_sr(1280, 720, 1920, 1082, 5, 5, 1, 0, 0);
    tick += 500;
    zero_live_sr(1280, 721, 1920, 1082, 5, 7, 1, 0, 0);
    tick += 500;
    zero_live_sr(1280, 722, 1920, 1082, 5, 7, 1, 0, 0);
    tick += 500;
    zero_live_sr(1920, 1082, 1920, 1082, 5, 4, 0, 0, 0);
    expect("sr.live", "S5 3800 1280 719 1920 1080 5 5 5 3 0 0 0 0 0 1 2");
    tick += 100;
    zero_live_sr(1280, 720, 1920, 1082, 5, 5, 1, 0, 0);
    tick += 100;
    zero_live_sr(1280, 721, 1920, 1082, 5, 5, 1, 0, 0);
    tick += 2000;
    zero_live_sr(1280, 722, 1920, 1082, 5, 5, 1, 0, 0);
    tick += 500;
    zero_live_sr(1280, 722, 1920, 1082, 5, 5, 1, 0, 0);
    expect("sr.live", "S5 8600 1280 722 1920 1082 5 5 2 2 0 0 0 0 0 0 0");
    /* Equal coverage, very different order. Include a missed trailing
     * run and prove the next batch starts a new run at the boundary. */
    for (int i = 0; i < 6; i++) {
        tick += 100;
        zero_live_sr(1280, 722, 1920, 1082, 5, 7, i & 1, 1, 0);
    }
    expect("sr.live", "S5 9200 1280 722 1920 1082 5 7 6 3 6 0 0 0 0 5 1");
    for (int i = 0; i < 6; i++) {
        tick += i == 5 ? 85 : 83;
        zero_live_sr(1280, 722, 1920, 1082, 5, 7, i < 3, 1, 0);
    }
    expect("sr.live", "S5 9700 1280 722 1920 1082 5 7 6 3 6 0 0 0 0 1 3");
    for (int i = 0; i < 5; i++) {
        tick += 100;
        zero_live_sr(1280, 722, 1920, 1082, 5, 7, 0, 0, 0);
    }
    expect("sr.live", "S5 10200 1280 722 1920 1082 5 7 5 0 0 0 0 0 0 0 5");
    tick += 500;
    zero_live_sr(1280, 722, 1920, 1082, 5, 7, 1, 1, 0);
    expect("sr.live", "S5 10700 1280 722 1920 1082 5 7 1 1 1 0 0 0 0 0 0");
    for (int i = 0; i < 2; i++) {
        tick += 500;
        zero_live_sr(1280, 722, 1920, 1082, 5, 1, 0, 0, 0);
    }
    expect("sr.live", "S3 11700 1280 722 1920 1082 5 1 2 0 0 0 0 0 0");
    tick = 1700;
    expect("output.live", "P2 1600 2 500 5 5");
    expect("fg.live", "N2 1600 1080 70 6 5 12 10 7000");
    zero_live_job(1080, 70, 1, 1, 1, 1920, 1080, 0, 1920, 1080);
    tick += 2000;
    zero_live_job(1080, 70, 1, 0, 0, 1920, 1080, 0, 1920, 1080);
    tick += 500;
    zero_live_job(1080, 70, 1, 0, 0, 1920, 1080, 0, 1920, 1080);
    expect("fg.live", "N2 4200 1080 70 2 0 2 0 0");
    assert(access("fg.live.tmp", F_OK) < 0 && errno == ENOENT);
    assert(!symlink("fg.live", "sr.live.tmp"));
    zero_live_sr(1280, 720, 1920, 1080, 3, 23, 0, 0, 0);
    tick += 500;
    zero_live_sr(1280, 720, 1920, 1080, 3, 23, 0, 0, 0);
    expect("fg.live", "N2 4200 1080 70 2 0 2 0 0");

    /* What holds the temporal resolve: hold bits, both verdicts and their process.
     * The first call writes. */
    tick = 10000;
    assert(access("hold.live", F_OK) < 0 && errno == ENOENT);
    zero_live_hold(0, 0, 0, 0);
    expect("hold.live", "H1 10000 0 0 0 0");
    /* Something new is written at once, but not within 100 ms of the last record. */
    tick = 10016;
    zero_live_hold(1, 0, 0, 4321);
    expect("hold.live", "H1 10000 0 0 0 0");
    tick = 10100;
    zero_live_hold(1, 0, 0, 4321);
    expect("hold.live", "H1 10100 1 0 0 4321");
    /* The bits add up within the half second. */
    tick = 10200;
    zero_live_hold(16, 0, 0, 4321);
    expect("hold.live", "H1 10200 17 0 0 4321");
    tick = 10300;
    zero_live_hold(1, 0, 0, 4321);
    expect("hold.live", "H1 10200 17 0 0 4321");
    /* The end of the half second writes, new or not, and the bits start again. */
    tick = 10500;
    zero_live_hold(1, 0, 0, 4321);
    expect("hold.live", "H1 10500 17 0 0 4321");
    tick = 10600;
    zero_live_hold(1, 0, 0, 4321);
    expect("hold.live", "H1 10500 17 0 0 4321");
    tick = 11000;
    zero_live_hold(1, 0, 0, 4321);
    expect("hold.live", "H1 11000 1 0 0 4321");
    /* A verdict is news as a bit is. After AUTO-SKIP no frame is held: the bits go, the verdict stays. */
    tick = 11100;
    zero_live_hold(8, 2, 0, 4321);
    expect("hold.live", "H1 11100 8 2 0 4321");
    tick = 11500;
    zero_live_hold(0, 2, 0, 4321);
    expect("hold.live", "H1 11500 8 2 0 4321");
    tick = 12000;
    zero_live_hold(0, 2, 0, 4321);
    expect("hold.live", "H1 12000 0 2 0 4321");
    /* Another process is news too. */
    tick = 12100;
    zero_live_hold(0, 0, 0, 77);
    expect("hold.live", "H1 12100 0 0 0 77");
    /* More than 1.5 s without a frame, or a clock that went back: the next call writes. */
    tick = 13700;
    zero_live_hold(0, 0, 0, 77);
    expect("hold.live", "H1 13700 0 0 0 77");
    tick = 13000;
    zero_live_hold(0, 0, 0, 77);
    expect("hold.live", "H1 13000 0 0 0 77");
    /* Bits that are no hold reason never leave. */
    tick = 13500;
    zero_live_hold(64 | 128 | 32, 1, 1, 77);
    expect("hold.live", "H1 13500 32 1 1 77");
    assert(access("hold.live.tmp", F_OK) < 0 && errno == ENOENT);
    /* A link in place of the temporary file is not followed. The record stays and the caller goes on. */
    assert(!symlink("fg.live", "hold.live.tmp"));
    tick = 14000;
    zero_live_hold(4, 1, 1, 77);
    tick = 14500;
    zero_live_hold(4, 1, 1, 77);
    expect("hold.live", "H1 13500 32 1 1 77");
    expect("fg.live", "N2 4200 1080 70 2 0 2 0 0");
    assert(!unlink("hold.live.tmp"));
    tick = 15000;
    zero_live_hold(4, 1, 1, 77);
    expect("hold.live", "H1 15000 4 1 1 77");
    /* A new plane on the same worker must begin a fresh window, including transitions to native. */
    tick = 15100;
    zero_live_job(720, 70, 1, 0, 0, 1280, 640, 1, 1280, 640);
    tick += 400;
    zero_live_job(720, 70, 1, 1, 3, 640, 480, 2, 960, 720);
    tick += 400;
    zero_live_job(720, 70, 1, 1, 5, 640, 480, 2, 960, 720);
    expect("fg.live", "N2 4200 1080 70 2 0 2 0 0");
    tick += 100;
    zero_live_job(720, 70, 1, 0, 0, 640, 480, 2, 960, 720);
    expect("fg.live", "N3 16000 720 70 3 2 3 2 4000 640 480 2 960 720");
    tick += 500;
    zero_live_job(720, 70, 1, 1, 3, 1280, 640, 1, 1280, 640);
    tick += 500;
    zero_live_job(720, 70, 1, 1, 3, 1280, 640, 1, 1280, 640);
    expect("fg.live", "N3 17000 720 70 2 2 2 2 3000 1280 640 1 1280 640");
    for (int i = 0; i < 2; ++i) {
        tick += 500;
        zero_live_job(720, 70, 3, 3, 6, 1280, 720, 0, 1280, 720);
    }
    expect("fg.live", "N2 18000 720 70 2 2 6 6 6000");
    /* P2 counts complete groups. The reset sample sets time zero and carries no slots. */
    tick = 19000;
    zero_live_output(0, 3);
    tick = 19499;
    zero_live_output(0, 2);
    expect("output.live", "P2 1600 2 500 5 5");
    tick = 19500;
    zero_live_output(0, 0);
    expect("output.live", "P2 19500 0 500 2 2");
    tick = 20000;
    zero_live_output(0, 1);
    expect("output.live", "P2 20000 0 500 1 1");
    tick = 20100;
    zero_live_output(0, 3);
    tick = 20200;
    zero_live_output(2, 3); /* Switching engines drops the partial window. */
    tick = 20700;
    zero_live_output(2, 2);
    expect("output.live", "P2 20700 2 500 1 2");
    tick = 22200;
    zero_live_output(2, 0);
    expect("output.live", "P2 22200 2 1500 1 0");
    tick = 23701;
    zero_live_output(2, 3); /* More than 1500 ms starts a new baseline. */
    tick += 500;
    zero_live_output(2, 1);
    expect("output.live", "P2 24201 2 500 1 1");
    tick = 23000;
    zero_live_output(2, 3); /* A clock rollback also clears the interval. */
    tick += 500;
    zero_live_output(2, 0);
    expect("output.live", "P2 23500 2 500 1 0");

    /* A producer may be waiting before the verifier binds its first frame.
     * Throttled updates must not combine two producers or two hold kinds. */
    tick = 24000;
    zero_live_hold(4, 1, 1, 44);
    expect("hold.live", "H1 24000 4 1 1 44");
    tick += 50;
    zero_live_hold(8, 2, 0, 45);
    tick += 50;
    zero_live_hold(2, 0, 0, 46);
    expect("hold.live", "H1 24100 2 0 0 46");
    tick += 100;
    zero_live_hold(ZERO_HOLD_UNMATCHED, 2, 1, 46);
    expect("hold.live", "H1 24200 64 0 0 46");
    tick += 100;
    zero_live_hold(0, 0, 0, 46);
    expect("hold.live", "H1 24300 0 0 0 46");
    tick += 100;
    zero_live_hold(ZERO_HOLD_UNMATCHED, 0, 0, 0);
    expect("hold.live", "H1 24300 0 0 0 46");

    puts("PASS Zero live counters, expiry, configuration changes and private publication");
    return 0;
}
