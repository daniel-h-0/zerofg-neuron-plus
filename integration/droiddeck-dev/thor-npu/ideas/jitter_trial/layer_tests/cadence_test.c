/* Linux host test. Exercise the present hook and its actual polling loop
 * without sleeping, opening the ledger or requiring a Vulkan device. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define clock_gettime mock_clock
#define nanosleep mock_sleep
#define pwrite mock_write
#define pread mock_read
#define open mock_open
#define close mock_close
#include "../jitter_trial_layer.c"

static struct dev device;
static char dispatch;
static dkey handle = &dispatch;
static uint64_t clock_ns = 2000000000ull;
static struct jitter_queue_ack published, receipt;
static int reply_us, interval_us, unavailable;
static VkResult driver_result;

int mock_clock(int id, struct jt_timespec *ts) {
    assert(id == JT_CLOCK_MONOTONIC);
    ts->tv_sec = clock_ns / 1000000000ull;
    ts->tv_nsec = clock_ns % 1000000000ull;
    return 0;
}

int mock_sleep(const struct jt_timespec *ts, struct jt_timespec *left) {
    assert(!ts->tv_sec && ts->tv_nsec > 0 && ts->tv_nsec <= 34000000 && !left);
    clock_ns += ts->tv_nsec;
    return 0;
}

int mock_open(const char *path, int flags, ...) {
    assert(!strcmp(path, "ledger") && flags == (JT_O_RDONLY | JT_O_CLOEXEC));
    return unavailable ? -1 : 43;
}

int mock_close(int fd) {
    assert(fd == 43);
    return 0;
}

long mock_write(int fd, const void *data, size_t size, long offset) {
    const struct jitter_shm_state *s = data;
    assert(fd == 42 && offset == 0 && size == sizeof(*s));
    const struct jitter_shm_slot *slot = &s->slots[s->head_frame_idx % JITTER_SHM_RING];
    published = (struct jitter_queue_ack){slot->timestamp_ns, slot->frame_idx, s->game_pid,
                                          s->seq_begin, interval_us, s->seq_end};
    return (long)size;
}

long mock_read(int fd, void *data, size_t size, long offset) {
    assert(fd == 43 && offset == sizeof(struct jitter_shm_state) && size == sizeof(receipt));
    if (reply_us >= 0 && clock_ns >= published.timestamp_ns + reply_us * 1000ull)
        receipt = published;
    memcpy(data, &receipt, size);
    return (long)size;
}

static VkResult VKAPI_CALL present(VkQueue queue, const VkPresentInfoKHR *info) {
    assert(queue == (VkQueue)&handle && info->swapchainCount == 1);
    clock_ns += 300000; /* The driver's 300 µs count against the receipt deadline. */
    return driver_result;
}

/* Return the full interval in microseconds, including 4 ms of game work. */
static int frame(int after_us) {
    const uint64_t before = clock_ns;
    const VkPresentInfoKHR info = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1};
    clock_ns += 4000000;
    reply_us = after_us; /* Negative leaves the preceding receipt in place. */
    assert(jt_QueuePresentKHR((VkQueue)&handle, &info) == driver_result);
    return (int)((clock_ns - before) / 1000);
}

static void start(int budget_us) {
    memset(&cfg, 0, sizeof(cfg));
    memset(&device, 0, sizeof(device));
    device.key = &dispatch;
    device.present = present;
    set_device_slot(0, &device);
    cfg.shm_fd = 42;
    strcpy(cfg.shm_path, "ledger");
    at_set(&cfg.step_on, STEP_PRESENT);
    at_set(&cfg.pid_autoskipped, 1);
    at_set(&cfg.queue_us, budget_us);
    cfg.last_reload = cfg.last_log = now_ms();
    driver_result = VK_SUCCESS;
    unavailable = 0;
    interval_us = 20833;
    assert(frame(0) == 4300); /* No previous release. */
    assert(frame(400) == interval_us && cfg.queue_hits == 2);
}

int main(void) {
    const int budgets[] = {2000, 8000, 25000};
    for (unsigned i = 0; i < sizeof(budgets) / sizeof(budgets[0]); ++i) {
        start(budgets[i]);
        assert(frame(-1) == 4000 + budgets[i]);
        assert(cfg.queue_hits == 2 && cfg.queue_late == 1);
        assert(frame(400) == 20833);
        assert(cfg.queue_hits == 3 && cfg.queue_late == 1);
    }

    start(8000);
    assert(frame(-1) == 12000 && frame(-1) == 12000);
    driver_result = VK_SUBOPTIMAL_KHR;
    interval_us = 18000;
    assert(frame(400) == interval_us && cfg.queue_hits == 3 && cfg.queue_late == 2);
    assert(frame(8000) == interval_us && cfg.queue_late == 2); /* Just in time. */

    /* A fixed rate still takes precedence, even on a timeout. */
    start(8000);
    at_set(&cfg.pace_fps, 60);
    assert(frame(-1) == 16666);
    at_set(&cfg.queue_us, 25000);
    assert(frame(-1) == 29000 && frame(400) == 16666);
    at_set(&cfg.pace_fps, 0);
    assert(frame(400) == interval_us);

    /* An invalid receipt, a rejected present and disabled pacing issue
     * neither a period nor a new release reference. */
    start(8000);
    const long anchor = at_get(&device.pace_last_ns);
    ++receipt.game_pid;
    assert(frame(-1) == 4300);
    --receipt.game_pid;
    ++receipt.seq_end;
    assert(frame(-1) == 4300);
    unavailable = 1;
    assert(frame(-1) == 4300);
    unavailable = 0;
    driver_result = VK_ERROR_OUT_OF_DATE_KHR;
    assert(frame(400) == 4300);
    driver_result = VK_SUCCESS;
    at_set(&cfg.queue_us, 0);
    assert(frame(400) == 4300);
    assert(at_get(&device.pace_last_ns) == anchor && cfg.queue_hits == 2 && !cfg.queue_late);
    set_device_slot(0, NULL);
    puts("Producer pacing after deadline and policy changes passed");
}
