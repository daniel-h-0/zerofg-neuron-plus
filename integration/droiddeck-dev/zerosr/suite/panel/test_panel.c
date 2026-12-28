#include <assert.h>
#include <stdarg.h>
#include <sys/ioctl.h>

static int fake_ioctl(int, unsigned long, ...);
#define ioctl fake_ioctl
#define ZPANEL_IMPLEMENTATION
#include "zero_panel.h"

static int mode;
static int fake_ioctl(int fd, unsigned long request, ...) {
    assert(fd >= 0 && request == SYNC_IOC_FILE_INFO);
    va_list args;
    va_start(args, request);
    struct sync_file_info *info = va_arg(args, struct sync_file_info *);
    va_end(args);
    struct sync_fence_info *f = (void *)(uintptr_t)info->sync_fence_info;
    assert(info->num_fences >= 2);
    info->num_fences = 2;
    info->status = mode == 1 ? 0 : 1;
    f[0] = (struct sync_fence_info){.status = 1, .timestamp_ns = 71};
    f[1] = (struct sync_fence_info){.status = 1, .timestamp_ns = mode == 3 ? 0 : 96};
    return mode == 2 ? -1 : 0;
}

int main(void) {
    assert(zp_begin() == 1 && zpanel_current() == 1);
    uint64_t lines = zp_lines;
    zp_publish('U', 2, 1, 2, 3, 1, 1, 0);
    zp_publish('H', 2, 1, 2, 3, 4, 5, 6);
    assert(zp_lines == lines && zp_clocks[2].op == 'U' && zp_clocks[3].op == 'H');
    zp_collect();
    assert(zp_lines == lines + 2 && !atomic_load(&zp_clocks[2].state));
    zp_collect();
    assert(zp_lines == lines + 2);
    zpanel_select(0);
    assert(zpanel_current() == 0);
    uint64_t t = 0;
    assert(zp_signal(-1, &t) == 2 && !t);
    assert(zp_signal(20, &t) == 0 && t == 96);
    t = 0;
    mode = 2;
    assert(zp_signal(20, &t) == 3 && !t);
    mode = 3;
    assert(zp_signal(20, &t) == 5 && !t);
    mode = 1;
    int fd = open("/dev/null", O_RDONLY);
    assert(fd >= 0);
    struct zpanel_tx tag = zpanel_prepare(1, 0, 1);
    assert(tag.tx != 0);
    zpanel_complete(tag, 70, fd);
    zp_collect();
    assert(fcntl(fd, F_GETFD) >= 0);
    mode = 0;
    zp_collect();
    assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
    for (int k = 0; k < ZPANEL_CAP; k++) zpanel_complete(tag, 70, -1);
    int overflow = open("/dev/null", O_RDONLY);
    zpanel_complete(tag, 70, overflow);
    assert(fcntl(overflow, F_GETFD) == -1 && errno == EBADF);
    assert(atomic_load(&zp_drops) == 1);
    zp_collect();
    for (int i = 0; i <= ZPANEL_CAP; i++) zp_publish('H', 1, 1, 2, 3, 4, 5, 6);
    assert(atomic_load(&zp_drops) == 2);
    zp_collect();
}
