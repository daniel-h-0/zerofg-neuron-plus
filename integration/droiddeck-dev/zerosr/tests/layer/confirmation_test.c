/* Linux host. Real descriptor ownership, no driver, IPC service or GPU. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../layer/jitter_trial_layer.c"
#include "../../compositor/jitter_sequence.h"

int fork(void);
int waitpid(int, int *, int);

static struct dev d;
static VkSwapchainKHR sc = (VkSwapchainKHR)(uintptr_t)23;
static uint32_t image;
static VkPresentInfoKHR pi = {.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
    .swapchainCount=1, .pSwapchains=&sc, .pImageIndices=&image};
static struct jitter_queue_ack ticket;
static unsigned long owner;

static void begin(long frame) {
    const struct phase p = {.mode=2, .pattern=1, .period=4, .ix=-2, .iy=-6,
        .flags=JITTER_SHM_FLAG_FEEDBACK, .w=1280, .h=720};
    lock_take(&cfg.lock);
    owner = ++boundary_serial;
    publish_shm(&d, frame, &p, 1, 1, &ticket, &pi);
    lock_give(&cfg.lock);
    assert(owner && jitter_present_pending(&cfg.shm_buf));
}

static struct jitter_shm_state snapshot(void) {
    int fd = open(cfg.shm_path, JT_O_RDONLY | JT_O_CLOEXEC);
    struct jitter_shm_state s;
    assert(fd >= 0 && pread(fd, &s, sizeof(s), 0) == (long)sizeof(s));
    assert(!close(fd));
    return s;
}

static void child_publish(int busy) {
    int p = fork();
    assert(p >= 0);
    if (!p) {
        /* The inherited descriptor must not let a different producer
         * share, convert or drop a lock that belongs to the parent. */
        assert(!confirm_present(&d, &pi, owner));
        begin(12);
        assert((cfg.shm_fd < 0) == busy);
        if (!busy) assert(confirm_present(&d, &pi, owner));
        _Exit(0);
    }
    int status = -1;
    assert(waitpid(p, &status, 0) == p && status == 0);
}

int main(void) {
    strcpy(cfg.shm_path, "present.XXXXXX");
    int fd = mkstemp(cfg.shm_path);
    assert(fd >= 0);
    cfg.shm_fd = -1;
    at_set(&cfg.queue_us, 25000);
    at_set(&d.swap_w, 1280);
    at_set(&d.swap_h, 720);
    begin(4);
    struct jitter_shm_state before = snapshot();
    assert(jitter_present_pending(&before));
    assert(flock(cfg.shm_fd, JT_LOCK_EX | JT_LOCK_NB) == 0);
    child_publish(1);
    assert(flock(fd, JT_LOCK_EX | JT_LOCK_NB) != 0);
    assert(flock(cfg.shm_fd, JT_LOCK_UN) == 0);
    assert(flock(fd, JT_LOCK_EX | JT_LOCK_NB) == 0);
    assert(!confirm_present(&d, &pi, owner));
    struct jitter_shm_state after = snapshot();
    assert(!memcmp(&before, &after, sizeof(after)));
    assert(flock(fd, JT_LOCK_UN) == 0);
    begin(8);
    child_publish(0);
    before = snapshot();
    assert(before.game_pid != (uint32_t)getpid() && before.seq_begin == before.seq_end);
    assert(!confirm_present(&d, &pi, owner));
    after = snapshot();
    assert(!memcmp(&before, &after, sizeof(after)));
    begin(16);
    /* During the driver call a later local publisher supersedes us. */
    unsigned long old_owner = owner;
    begin(17);
    assert(!confirm_present(&d, &pi, old_owner));
    assert(confirm_present(&d, &pi, owner));
    assert(!confirm_present(&d, &pi, owner));
    after = snapshot();
    assert(!memcmp(&after, &cfg.shm_buf, sizeof(after)));
    assert(!jitter_image_slot(after.pad1, 16) && !after.slots[0].applied_draws);
    begin(18);
    image = 3;
    assert(!confirm_present(&d, &pi, owner));
    begin(19);
    char other[] = "replacement.XXXXXX";
    int replacement = mkstemp(other);
    assert(replacement >= 0 && !rename(other, cfg.shm_path));
    assert(!confirm_present(&d, &pi, owner));
    assert(pread(replacement, &after, sizeof(after), 0) == 0);
    assert(!close(replacement));
    begin(20);
    assert(confirm_present(&d, &pi, owner));
    after = snapshot();
    assert(after.head_frame_idx == 20 && !after.slots[17 % 8].timestamp_ns);
    assert(!close(fd) && !close(cfg.shm_fd) && !unlink(cfg.shm_path));
    puts("Adaptive writer contention, inherited descriptors and replacement passed");
}
