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
        zero_live_job(1080, 70, 2, i == 0 ? 0 : 2, 4.0 + i);
        if (i < 5) assert(access("sr.live", F_OK) < 0 && errno == ENOENT);
    }
    expect("sr.live", "S3 1600 1280 720 1920 1080 3 23 6 5 4 3 5 4 2");
    for (int i = 0; i < 5; ++i) {
        tick = 1700 + i * 100;
        zero_live_sr(1280, 720, 1920, 1080, 3, 23, 1, 0, 0);
    }
    expect("sr.live", "S3 2100 1280 720 1920 1080 3 23 5 5 0 0 0 0 0");
    tick = 1700;
    expect("output.live", "P2 1600 2 500 5 5");
    expect("fg.live", "N2 1600 1080 70 6 5 12 10 7000");
    zero_live_job(1080, 70, 1, 1, 1);
    tick += 2000;
    zero_live_job(1080, 70, 1, 0, 0);
    tick += 500;
    zero_live_job(1080, 70, 1, 0, 0);
    expect("fg.live", "N2 4200 1080 70 2 0 2 0 0");
    assert(access("fg.live.tmp", F_OK) < 0 && errno == ENOENT);
    assert(!symlink("fg.live", "sr.live.tmp"));
    zero_live_sr(1280, 720, 1920, 1080, 3, 23, 0, 0, 0);
    tick += 500;
    zero_live_sr(1280, 720, 1920, 1080, 3, 23, 0, 0, 0);
    expect("fg.live", "N2 4200 1080 70 2 0 2 0 0");
    puts("PASS Zero live counters, expiry, configuration changes and private publication");
    return 0;
}
