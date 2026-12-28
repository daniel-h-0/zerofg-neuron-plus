#define _GNU_SOURCE
#include <drm/drm.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static long long tick(void) {
    struct timespec tv;
    if (clock_gettime(CLOCK_MONOTONIC, &tv)) exit(9);
    return (long long)tv.tv_sec * 1000000000 + tv.tv_nsec;
}

int main(int argc, char **argv) {
    char *end;
    if (argc != 2 || !*argv[1]) return 2;
    const long ms = strtol(argv[1], &end, 10);
    if (*end || ms < 30 || ms > 260000) return 2;
    int fd = open("/dev/dri/card0", O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd < 0) { perror("primary node"); return 3; }
    struct stat st;
    if (fstat(fd, &st) || !S_ISCHR(st.st_mode)) return 4;
    uint32_t ids[12];
    struct drm_mode_card_res res = {0};
    res.count_crtcs = 12;
    res.crtc_id_ptr = (uintptr_t)ids;
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) || !res.count_crtcs || res.count_crtcs > 12) {
        perror("CRTCs"); return 5;
    }
    unsigned enabled = 0;
    struct drm_crtc_get_sequence seq[12] = {{0}};
    for (unsigned i = 0; i < res.count_crtcs; ++i) {
        struct drm_mode_crtc view = { .crtc_id = ids[i] };
        if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &view)) { perror("mode"); return 6; }
        if (!view.mode_valid) continue;
        seq[enabled++].crtc_id = ids[i];
        printf("M,%u,%u,%u,%u,%u,%u,%u\n", ids[i], view.mode.hdisplay, view.mode.vdisplay,
               view.mode.vrefresh, view.mode.clock, view.mode.htotal, view.mode.vtotal);
    }
    if (!enabled) return 7;
    fflush(stdout);
    const long long begin = tick();
    const struct timespec wait = { .tv_nsec = 3200000 };
    while (tick() - begin < ms * 1000000LL) {
        for (unsigned i = 0; i < enabled; ++i) {
            const long long now = tick();
            const uint64_t old = seq[i].sequence;
            if (ioctl(fd, DRM_IOCTL_CRTC_GET_SEQUENCE, &seq[i])) { perror("sequence"); return 8; }
            const long long after = tick();
            if (old == seq[i].sequence && old && seq[i].active) continue;
            printf("R,%u,%u,%llu,%lld,%lld,%lld\n", seq[i].crtc_id, seq[i].active,
                   (unsigned long long)seq[i].sequence, (long long)seq[i].sequence_ns, now, after);
            if (!seq[i].active) return 10;
        }
        if (nanosleep(&wait, NULL) && errno != EINTR) return 11;
    }
    return close(fd) || fflush(stdout);
}
