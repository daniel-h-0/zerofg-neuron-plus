/* Linux host test. Exercise the present hook and its actual polling loop
 * without sleeping, opening the ledger or requiring a Vulkan device. Every
 * file and clock call of the layer arrives here, so the test also shows what
 * the state file for the app costs a frame: nothing between the half-second
 * ticks, one small read on a tick, and no call at all without a path. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define clock_gettime mock_clock
#define nanosleep mock_sleep
#define pwrite mock_write
#define flock mock_flock
#define pread mock_read
#define open mock_open
#define close mock_close
#define read mock_text
#define write mock_log
#define rename mock_rename
#define unlink mock_unlink
#include "../../layer/jitter_trial_layer.c"

#include "../../compositor/jitter_sequence.h"

static struct dev device;
static char dispatch;
static dkey handle = &dispatch;
static uint64_t clock_ns = 2000000000ull;
static struct jitter_queue_ack published, receipt;
static struct jitter_shm_state wire;
static int lock_fd, mutation;
static size_t max_seal = 4;
static int status_test;
static VkResult per_image;
static unsigned provisional;
static int reply_us, interval_us, unavailable;
static VkResult driver_result;
static int jump_clock, drop_read;
/* Settings and auto-skip files read through reload(). NULL is no file. */
static const char *config_text, *skip_text, *open_text;
static size_t open_at;
static unsigned config_reads, sleeps;
static uint64_t slept;
/* layer.state as the layer sees it: the file, its temporary file, and the call that fails. */
enum { STATE_OK, STATE_NO_OPEN, STATE_SHORT_WRITE, STATE_NO_CLOSE, STATE_NO_RENAME, STATE_NO_CLOCK, STATE_FAILS };
static char state_file[1024], state_draft[1024];
static size_t state_draft_len;
static int state_on, state_fail, state_draft_open;
static unsigned state_reads, state_writes, state_unlinks;
/* CLOCK_BOOTTIME counts the time asleep as well. */
static const uint64_t boot_ahead = 7000000000ull;

int mock_clock(int id, struct jt_timespec *ts) {
    uint64_t t = clock_ns;
    if (id == JT_CLOCK_BOOTTIME) {
        assert(cfg.state_path[0] && at_get(&cfg.lock));
        if (state_fail == STATE_NO_CLOCK) return -1;
        t += boot_ahead;
    } else assert(id == JT_CLOCK_MONOTONIC);
    ts->tv_sec = t / 1000000000ull;
    ts->tv_nsec = t % 1000000000ull;
    return 0;
}

int mock_sleep(const struct jt_timespec *ts, struct jt_timespec *left) {
    assert(!ts->tv_sec && ts->tv_nsec > 0 && ts->tv_nsec <= 34000000 && !left);
    assert(!at_get(&cfg.lock) && !at_get(&device.submit_lock));
    ++sleeps;
    slept += (uint64_t)ts->tv_nsec;
    if (jump_clock == 1) clock_ns -= 500000;
    else if (!jump_clock) clock_ns += ts->tv_nsec;
    return 0;
}

int mock_open(const char *path, int flags, ...) {
    if (!strcmp(path, "config") || !strcmp(path, "skip")) {
        assert(flags == (JT_O_RDONLY | JT_O_CLOEXEC) && !open_text);
        const int settings = path[0] == 'c';
        config_reads += settings;
        open_text = settings ? config_text : skip_text;
        open_at = 0;
        return open_text ? 44 : -1;
    }
    if (!strcmp(path, "state")) {
        assert(cfg.state_path[0] && at_get(&cfg.lock) && flags == (JT_O_RDONLY | JT_O_CLOEXEC));
        assert(!open_text && !state_draft_open);
        ++state_reads;
        open_text = state_file[0] ? state_file : NULL;
        open_at = 0;
        return open_text ? 44 : -1;
    }
    if (!strcmp(path, "state.tmp")) {
        va_list ap;
        va_start(ap, flags);
        const int mode = va_arg(ap, int);
        va_end(ap);
        assert(cfg.state_path[0] && at_get(&cfg.lock) && mode == 0600 &&
               flags == (JT_O_WRONLY | JT_O_CREAT | JT_O_TRUNC | JT_O_CLOEXEC | JT_O_NOFOLLOW));
        assert(!open_text && !state_draft_open);
        if (state_fail == STATE_NO_OPEN) return -1;
        state_draft_open = 1;
        state_draft_len = 0;
        return 45;
    }
    assert(!strcmp(path, "ledger"));
    if (flags == (JT_O_RDWR | JT_O_CLOEXEC | JT_O_NOFOLLOW)) return 46;
    if (flags == (JT_O_WRONLY | JT_O_CREAT | JT_O_CLOEXEC | JT_O_NOFOLLOW)) return 42;
    assert(flags == (JT_O_RDONLY | JT_O_CLOEXEC));
    return unavailable ? -1 : 43;
}

int mock_flock(int fd, int op) {
    assert(fd == 42 || fd == 46);
    if (op == JT_LOCK_UN) { assert(lock_fd == 42 && fd == 42); lock_fd = 0; }
    else {
        assert(!lock_fd && op == (JT_LOCK_EX | JT_LOCK_NB));
        lock_fd = fd;
    }
    return 0;
}

int mock_close(int fd) {
    if (fd == 46) { assert(lock_fd == fd); lock_fd = 0; return 0; }
    if (fd == 42) return 0;
    if (fd == 44 && open_text) {
        open_text = NULL;
        return 0;
    }
    if (fd == 45) {
        assert(state_draft_open);
        state_draft_open = 0;
        return state_fail == STATE_NO_CLOSE ? -1 : 0;
    }
    assert(fd == 43);
    return 0;
}

int mock_rename(const char *from, const char *to) {
    assert(!strcmp(from, "state.tmp") && !strcmp(to, "state") && !state_draft_open && at_get(&cfg.lock));
    assert(state_fail != STATE_SHORT_WRITE && state_fail != STATE_NO_CLOSE);
    if (state_fail == STATE_NO_RENAME) return -1;
    memcpy(state_file, state_draft, state_draft_len);
    state_file[state_draft_len] = 0;
    ++state_writes;
    return 0;
}

int mock_unlink(const char *path) {
    assert(!strcmp(path, "state.tmp") && !state_draft_open);
    assert(state_fail == STATE_SHORT_WRITE || state_fail == STATE_NO_CLOSE || state_fail == STATE_NO_RENAME);
    ++state_unlinks;
    return 0;
}

long mock_text(int fd, void *data, size_t size) {
    assert(fd == 44 && open_text);
    const size_t left = strlen(open_text) - open_at;
    if (size > left) size = left;
    memcpy(data, open_text + open_at, size);
    open_at += size;
    return (long)size;
}

long mock_log(int fd, const void *data, size_t size) {
    if (fd == 45) {
        assert(state_draft_open && data && state_draft_len + size < sizeof(state_draft));
        if (state_fail == STATE_SHORT_WRITE) return (long)size - 1;
        memcpy(state_draft + state_draft_len, data, size);
        state_draft_len += size;
        return (long)size;
    }
    assert(fd == 2 && data); /* Settings messages, no log file configured. */
    return (long)size;
}

long mock_write(int fd, const void *data, size_t size, long offset) {
    assert(fd == lock_fd && offset == 0);
    if (fd == 46) {
        assert(size == 4 && jitter_present_pending(&wire));
        if (size > max_seal) size = max_seal;
    } else assert(fd == 42 && size == sizeof(wire));
    memcpy(&wire, data, size);
    if (wire.seq_begin != wire.seq_end) return (long)size;
    const struct jitter_shm_state *s = &wire;
    const struct jitter_shm_slot *slot = &s->slots[s->head_frame_idx % JITTER_SHM_RING];
    published = (struct jitter_queue_ack){slot->timestamp_ns, slot->frame_idx, s->game_pid,
                                          s->seq_begin, interval_us, s->seq_end};
    return (long)size;
}

long mock_read(int fd, void *data, size_t size, long offset) {
    if (fd == 46) {
        assert(lock_fd == fd && offset == 0 && size == sizeof(wire));
        memcpy(data, &wire, size);
        return (long)size;
    }
    assert(fd == 43 && offset == sizeof(struct jitter_shm_state) && size == sizeof(receipt));
    if (drop_read) return 0;
    if (reply_us >= 0 && clock_ns >= published.timestamp_ns + reply_us * 1000ull)
        receipt = published;
    memcpy(data, &receipt, size);
    return (long)size;
}

static VkResult VKAPI_CALL present(VkQueue queue, const VkPresentInfoKHR *info) {
    assert(queue == (VkQueue)&handle && info->swapchainCount >= 1);
    assert(!lock_fd);
    if (status_test && info->pResults && jitter_present_pending(&wire)) info->pResults[0] = per_image;
    if (jitter_present_pending(&wire)) {
        ++provisional;
        struct jitter_attachment a = {2, 3, clock_ns + 1, 4, 1280, 720};
        struct jsr_identity id = {0};
        struct jsr_history h = {0};
        struct jitter_queue_ack offer = {0};
        uint64_t f = wire.head_frame_idx;
        assert(jsr_identify(&id, &a, &wire, a.commit_ns, &f) == JSR_NO_MATCH && !id.serial);
        assert(jsr_source_sequence(&h, &wire, f, a.commit_ns, &id) == JSR_INACTIVE);
        assert(!jsr_submit_offer(&wire, JSR_RESTART, f, a.commit_ns, &offer));
        assert(!jsr_ack_current(&wire, published, a.commit_ns, 1));
        if (mutation == 1) ++wire.game_pid;
        if (mutation == 2) ++wire.seq_end;
        if (mutation == 3) ++wire.slots[f % 8].timestamp_ns;
        if (mutation == 4) ++cfg.shm_seq;
        if (mutation == 5) device.pending_sc = VK_NULL_HANDLE;
        if (mutation == 6) wire.pad1 ^= 1u << 24;
        if (mutation == 7) ++boundary_serial;
    }
    clock_ns += 300000; /* The driver's 300 µs count against the receipt deadline. */
    return driver_result;
}

/* Return the full interval in microseconds, including 4 ms of game work. */
static int frame(int after_us) {
    const uint64_t before = clock_ns;
    VkSwapchainKHR test_sc = (VkSwapchainKHR)(uintptr_t)37;
    uint32_t test_image = 0;
    const VkPresentInfoKHR info = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1,
        .pSwapchains = &test_sc, .pImageIndices = &test_image};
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

static void VKAPI_CALL destroy(VkDevice d, VkSwapchainKHR sc, const VkAllocationCallbacks *a) {
    assert(d == (VkDevice)&handle && sc && !a);
}

static VkSwapchainKHR chain_sc;
static uint32_t chain_image = 1;
static VkPresentInfoKHR chain = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1,
                                 .pSwapchains = &chain_sc, .pImageIndices = &chain_image};

/* Reload a settings file: the capped SPIR-V test profile plus two lines. */
static void configure(const char *line, const char *more) {
    static char text[512];
    snprintf(text, sizeof(text), "mode=spirv\npattern=rgss4\narm=1\nstep_on=present\nlog_every=0\n"
             "queue_us=25000\npace_fps=60\n%s\n%s\n", line, more);
    config_text = text;
    lock_take(&cfg.lock);
    reload(0);
    lock_give(&cfg.lock);
    cfg.last_reload = cfg.last_log = now_ms();
}

/* A live SPIR-V device and swapchain whose settings come from the file. */
static void live_start(const char *line) {
    start(25000);
    if (state_on) {
        strcpy(cfg.state_path, "state");
        strcpy(cfg.state_tmp, "state.tmp");
    }
    strcpy(cfg.config, "config");
    strcpy(cfg.autoskip_path, "skip");
    skip_text = NULL;
    device.active_mode = MODE_SPIRV;
    device.has_bda = device.armed = 1;
    device.destroy_sc = destroy;
    chain_sc = (VkSwapchainKHR)(uintptr_t)41;
    chain.pResults = NULL;
    configure(line, "");
}

static VkResult VKAPI_CALL create_swap(VkDevice d, const VkSwapchainCreateInfoKHR *ci,
                                       const VkAllocationCallbacks *a, VkSwapchainKHR *out) {
    assert(d == (VkDevice)&handle && ci && !a);
    *out = chain_sc;
    return VK_SUCCESS;
}

static void change_size(uint32_t w, uint32_t h) {
    const VkSwapchainCreateInfoKHR ci = {.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                                         .imageExtent = {w, h}};
    VkSwapchainKHR swap;
    assert(jt_CreateSwapchainKHR((VkDevice)&handle, &ci, NULL, &swap) == VK_SUCCESS);
    assert(swap == chain_sc);
}

static void resize_draw(int centered) {
    const uint32_t w = (uint32_t)at_get(&device.swap_w), h = (uint32_t)at_get(&device.swap_h);
    const long frame = at_get(&device.frame_seq);
    const struct phase p = phase_at(&device, frame, w, h);
    assert((!p.ix && !p.iy) == centered);
    /* Recording another pass cannot consume a second frame. */
    const struct phase other = phase_at(&device, frame, w, h);
    assert(same_offset(&p, &other));
    device.submitted = (struct rendered){.phase = p, .passes = 3, .draws = 60,
        .passes_jit = centered ? 0 : 2, .draws_jit = centered ? 0 : 55};
    assert(jt_QueuePresentKHR((VkQueue)&handle, &chain) == VK_SUCCESS);
    const struct jitter_shm_state *s = &cfg.shm_buf;
    const struct jitter_shm_slot *slot = &s->slots[frame % JITTER_SHM_RING];
    assert(s->head_frame_idx == (uint64_t)frame && slot->frame_idx == (uint64_t)frame);
    assert(!!(s->flags & JITTER_SHM_FLAG_ACTIVE) == !centered);
    assert(slot->applied_draws == (centered ? 0u : 55u));
    assert(slot->pid == ((unsigned)frame & 3u));
    assert(slot->jx_q16 == p.ix && slot->jy_q16 == p.iy);
}

static void resize_test(void) {
    live_start("center_on_resize=1");
    device.create_sc = create_swap;
    change_size(1280, 720);
    resize_draw(0);
    change_size(1280, 720);
    resize_draw(0);
    change_size(1279, 720);
    resize_draw(1);
    resize_draw(0);
    change_size(1279, 721);
    for (int i = 0; i < 4; ++i) resize_draw(i < 2);
    change_size(960, 540);
    for (int i = 0; i < 8; ++i) resize_draw(i < 4);
    change_size(1365, 767);
    resize_draw(1);
    resize_draw(0);
    for (int i = 2; i < 7; ++i) resize_draw(0);
    change_size(960, 540);
    for (int i = 0; i < 5; ++i) resize_draw(1);
    change_size(1152, 648);
    for (int i = 0; i < 8; ++i) resize_draw(i < 7);
    change_size(1280, 720);
    resize_draw(1);
    resize_draw(0);
    configure("", "");
    change_size(1279, 720);
    resize_draw(0);
    configure("center_on_resize=1", "pattern=grid2x2");
    assert(!at_get(&cfg.center_on_resize));
    configure("center_on_resize=1", "mode=off");
    assert(!at_get(&cfg.center_on_resize));
    configure("center_on_resize=1", "step_on=submit");
    assert(!at_get(&cfg.center_on_resize));
    puts("Resize centres one to four real frames, publishes inactive and resumes at the current phase");
}

static void taa_epoch_test(void) {
    live_start("");
    char legacy[64], tagged[64];
    snprintf(legacy, sizeof(legacy), "skip_pid=%d\n", (int)getpid());
    snprintf(tagged, sizeof(tagged), "skip_pid=%d@25\n", (int)getpid());
    skip_text = legacy;
    configure("", "");
    assert(at_get(&cfg.pid_autoskipped) && at_get(&cfg.mode) == MODE_OFF);
    configure("", "pattern=grid2x2");
    assert(!at_get(&cfg.pid_autoskipped) && at_get(&cfg.mode) == MODE_SPIRV);
    configure("taa_epoch=25", "");
    assert(!at_get(&cfg.pid_autoskipped)); /* Same PID from an earlier process or old writer. */
    skip_text = tagged;
    configure("taa_epoch=25", "");
    assert(at_get(&cfg.pid_autoskipped) && at_get(&cfg.mode) == MODE_OFF);
    configure("taa_epoch=25", "pattern=grid2x2");
    assert(!at_get(&cfg.pid_autoskipped) && at_get(&cfg.mode) == MODE_SPIRV);
    configure("taa_epoch=0", "");
    assert(!at_get(&cfg.pid_autoskipped) && at_get(&cfg.mode) == MODE_SPIRV);
    configure("taa_epoch=26", ""); /* Re-armed before a late write from epoch 25. */
    assert(!at_get(&cfg.pid_autoskipped) && at_get(&cfg.mode) == MODE_SPIRV);
    configure("", ""); /* Legacy config ignores a tagged file. */
    assert(!at_get(&cfg.pid_autoskipped));
    skip_text = NULL;
    /* A step chosen by hand can be taken back. The compositor's own choice stays. */
    configure("reach=ortho", "");
    assert(at_get(&cfg.ortho));
    configure("reach=wide", "");
    assert(!at_get(&cfg.ortho));
    snprintf(tagged, sizeof(tagged), "ortho_pid=%d\n", (int)getpid());
    skip_text = tagged;
    configure("reach=ortho", "");
    configure("reach=wide", "");
    assert(at_get(&cfg.ortho));
    skip_text = NULL;
}

/* Present an active frame on the live chain after game work. */
static void live_frame(int work_us, int after_us) {
    clock_ns += work_us * 1000ull;
    reply_us = after_us;
    device.submitted = (struct rendered){.passes = 8, .draws = 100, .passes_jit = 4, .draws_jit = 30};
    device.submitted.phase = phase_at(&device, at_get(&device.frame_seq), 1280, 720);
    assert(jt_QueuePresentKHR((VkQueue)&handle, &chain) == driver_result);
}

/* Per present: publication and return relative to the end of game work,
 * plus every sleep the layer requested. */
struct step { uint64_t publish, release, slept; unsigned sleeps; };
static struct step trace[80];
static unsigned traced;

static void trace_frame(int work_us, int after_us) {
    const uint64_t begin = clock_ns + work_us * 1000ull;
    sleeps = 0;
    slept = 0;
    live_frame(work_us, after_us);
    assert(traced < sizeof(trace) / sizeof(trace[0]));
    trace[traced++] = (struct step){wire.slots[wire.head_frame_idx % 8].timestamp_ns - begin, clock_ns - begin, slept, sleeps};
}

/* One scripted session inside the deferred mode's envelope, except for
 * the queue_next line: receipts on time, late, missing and unreadable,
 * a stall, driver results, a chain switch and destruction, live setting
 * changes, a long idle, slow frames and periodic rereads of the file. */
static void unchanged_scenario(const char *line) {
    char changed[64];
    live_start(line);
    traced = 0;
    for (unsigned i = 0; i < 3; ++i) trace_frame(4000, 0);
    trace_frame(4000, 8000);
    trace_frame(4000, 18000);
    trace_frame(4000, -1);
    trace_frame(4000, 0);
    trace_frame(55000, 0);
    trace_frame(4000, 0);
    unavailable = 1;
    trace_frame(4000, 0);
    unavailable = 0;
    drop_read = 1;
    trace_frame(4000, 0);
    drop_read = 0;
    driver_result = VK_ERROR_OUT_OF_DATE_KHR;
    trace_frame(4000, 0);
    driver_result = VK_SUBOPTIMAL_KHR;
    trace_frame(4000, 0);
    driver_result = VK_SUCCESS;
    VkResult failed = VK_ERROR_SURFACE_LOST_KHR;
    chain.pResults = &failed;
    trace_frame(4000, 0);
    chain.pResults = NULL;
    chain_sc = (VkSwapchainKHR)(uintptr_t)42;
    trace_frame(4000, 0);
    jt_DestroySwapchainKHR((VkDevice)&handle, chain_sc, NULL);
    trace_frame(4000, 0);
    snprintf(changed, sizeof(changed), "%s\npace_fps=50", line);
    configure(changed, "");
    for (unsigned i = 0; i < 3; ++i) trace_frame(4000, 0);
    configure(line, "queue_us=8000");
    for (unsigned i = 0; i < 2; ++i) trace_frame(4000, -1);
    configure(line, "");
    for (unsigned i = 0; i < 2; ++i) trace_frame(4000, 0);
    trace_frame(10000000, 0);
    for (unsigned i = 0; i < 3; ++i) trace_frame(40000, 0);
    for (unsigned i = 0; i < 36; ++i) trace_frame(4000, 400);
}

static uint64_t deferred_frame(VkPresentInfoKHR *pi, int delay_us, int after_us) {
    uint64_t start = clock_ns;
    clock_ns += delay_us * 1000ull;
    cfg.last_reload = now_ms() - 10; /* Keep the in-memory test policy across synthetic stalls. */
    reply_us = after_us;
    device.submitted = (struct rendered){.passes = 8, .draws = 100, .passes_jit = 4, .draws_jit = 30};
    device.submitted.phase = phase_at(&device, at_get(&device.frame_seq), 1280, 720);
    assert(jt_QueuePresentKHR((VkQueue)&handle, pi) == driver_result);
    const uint64_t stamp = wire.slots[wire.head_frame_idx % 8].timestamp_ns;
    assert(stamp + 300000 == clock_ns); /* No post-present sleep. */
    return stamp - start;
}

static void deferred_test(void) {
    start(25000);
    at_set(&cfg.pid_autoskipped, 0);
    at_set(&cfg.mode, MODE_SPIRV);
    at_set(&cfg.pattern, PAT_RGSS4);
    at_set(&cfg.pace_fps, 60);
    at_set(&cfg.queue_next, 1);
    device.active_mode = MODE_SPIRV;
    device.has_bda = device.armed = 1;
    device.destroy_sc = destroy;
    at_set(&device.pace_last_ns, 0);
    VkSwapchainKHR sc = (VkSwapchainKHR)(uintptr_t)41;
    /* Deferred receipts alone: the entry drain on this chain has already
     * run and its 5 s cooldown outlasts this test. drain_test covers it. */
    device.prime_config = cfg.prime_config;
    device.prime_last = device.prime_started = clock_ns;
    device.prime_sc = sc;
    uint32_t image = 1;
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1,
                           .pSwapchains = &sc, .pImageIndices = &image};
    uint64_t regular = 1000000000ull / 60 - 300000;
    assert(deferred_frame(&pi, 4000, -1) == 4000000 && device.next_ack.seq == published.seq);
    assert(deferred_frame(&pi, 4000, 8000) == regular && cfg.queue_hits == 3);
    assert(deferred_frame(&pi, 4000, 18000) == 17800000 && cfg.queue_hits == 4);
    /* One deadline starts at publication, including the driver and game.
     * A missing receipt cannot claim a second budget on the next call. */
    assert(deferred_frame(&pi, 4000, -1) == 24700000 && cfg.queue_late == 1);
    assert(deferred_frame(&pi, 4000, 0) == regular);
    drop_read = 1;
    assert(deferred_frame(&pi, 4000, -1) == regular);
    drop_read = 0;
    unavailable = 1;
    assert(deferred_frame(&pi, 4000, -1) == regular);
    unavailable = 0;
    assert(deferred_frame(&pi, 200000, -1) == 200000000);
    assert(deferred_frame(&pi, 4000, 0) == regular);
    /* Regress between frames, then during polling and finally stop the
     * clock entirely. None should repeat a wait or underflow queue_time. */
    clock_ns -= 1000000;
    assert(deferred_frame(&pi, 0, -1) == 0);
    assert(deferred_frame(&pi, 4000, 0) == regular);
    for (jump_clock = 1; jump_clock <= 2; ++jump_clock) {
        long elapsed = cfg.queue_time, hits = cfg.queue_hits;
        assert(deferred_frame(&pi, 4000, -1) <= 4000000);
        assert(cfg.queue_time == elapsed && cfg.queue_hits == hits);
    }
    jump_clock = 0;
    assert(deferred_frame(&pi, 4000, 0) == regular);
    long hits = cfg.queue_hits;
    sc = (VkSwapchainKHR)(uintptr_t)42;
    assert(deferred_frame(&pi, 4000, 0) == regular && cfg.queue_hits == hits);
    jt_DestroySwapchainKHR((VkDevice)&handle, sc, NULL);
    assert(!device.next_ack.seq);
    assert(deferred_frame(&pi, 4000, 0) == regular && cfg.queue_hits == hits);
    device.next_queue = VK_NULL_HANDLE;
    assert(deferred_frame(&pi, 4000, 0) == regular && cfg.queue_hits == hits);
    at_set(&cfg.queue_us, 8000);
    assert(deferred_frame(&pi, 4000, 0) == regular && cfg.queue_hits == hits);
    driver_result = VK_ERROR_OUT_OF_DATE_KHR;
    deferred_frame(&pi, 4000, 0);
    assert(!device.next_ack.seq);
    driver_result = VK_SUCCESS;
    VkResult failed = VK_ERROR_SURFACE_LOST_KHR;
    pi.pResults = &failed;
    deferred_frame(&pi, 4000, 0);
    assert(!device.next_ack.seq);
    pi.pResults = NULL;
    driver_result = VK_SUBOPTIMAL_KHR;
    deferred_frame(&pi, 4000, 0);
    assert(device.next_ack.seq == published.seq);
    at_set(&cfg.pace_fps, 0);
    assert(!jt_before_publish(&device, (VkQueue)&handle, &pi) && !device.next_ack.seq);
    at_set(&cfg.pace_fps, 60);
    at_set(&cfg.queue_us, 0);
    assert(!jt_before_publish(&device, (VkQueue)&handle, &pi));
    at_set(&cfg.queue_us, 25000);
    at_set(&cfg.pid_autoskipped, 1);
    assert(!jt_before_publish(&device, (VkQueue)&handle, &pi));
    at_set(&cfg.pid_autoskipped, 0);
    at_set(&cfg.queue_next, 0);
    assert(!jt_before_publish(&device, (VkQueue)&handle, &pi));
    set_device_slot(0, NULL);
    puts("Deferred producer pacing, live chain ownership and clock recovery passed");
}

static const uint64_t P60 = 1000000000ull / 60, P40 = 1000000000ull / 40;
static uint64_t last_publish;

/* Return the interval from the previous publication to this one. */
static uint64_t drain_frame(int work_us) {
    live_frame(work_us, 0);
    const uint64_t gap = published.timestamp_ns - last_publish;
    last_publish = published.timestamp_ns;
    return gap;
}

/* Count drain periods: publications exactly 25 ms after the previous one. */
static unsigned drained(unsigned frames, int work_us) {
    unsigned n = 0;
    for (unsigned i = 0; i < frames; ++i) n += drain_frame(work_us) == P40;
    return n;
}

/* Count arming events: the remaining drain periods going up. */
static unsigned armings(unsigned frames) {
    unsigned n = 0, previous = device.prime_remaining;
    for (unsigned i = 0; i < frames; ++i) {
        drain_frame(4000);
        n += device.prime_remaining > previous;
        previous = device.prime_remaining;
    }
    return n;
}

/* Leave the mode and enter it again through the settings file. The first
 * deferred present has no earlier receipt, so it never drains. */
static void reenter(const char *more) {
    configure("", "");
    drain_frame(4000);
    configure("queue_next=2", more);
    drain_frame(4000);
}

static void drain_test(void) {
    /* Startup: exactly four 25 ms periods from the second deferred present. */
    live_start("queue_next=2");
    drain_frame(4000);
    assert(!device.prime_last && !device.prime_remaining);
    for (unsigned i = 0; i < 4; ++i) assert(drain_frame(4000) == P40 && device.prime_remaining == 3 - i);
    /* Then a fixed 60 fps cadence. Rereading the unchanged file every
     * 500 ms, or explicitly, never arms it again. */
    const unsigned reads = config_reads;
    assert(drain_frame(4000) == P60 && !device.prime_stable); /* A 25 ms period is not stable. */
    for (unsigned i = 0; i < 129; ++i)
        assert(drain_frame(4000) == P60 && device.prime_stable == (i < 120 ? i + 1 : 120));
    assert(config_reads >= reads + 4 && device.prime_stable == 120);
    configure("queue_next=2", "");
    assert(drain_frame(4000) == P60 && !device.prime_remaining);

    /* A 55 ms hole inside the 5 s cooldown neither drains nor keeps the
     * stable run. After 120 stable periods past the cooldown it drains once. */
    assert(drain_frame(55000) == 55300000);
    assert(drain_frame(4000) == P60 && !device.prime_remaining && !device.prime_stable);
    for (unsigned i = 0; i < 300; ++i) assert(drain_frame(4000) == P60);
    assert(drain_frame(55000) == 55300000);
    assert(drained(4, 4000) == 4 && drain_frame(4000) == P60);

    /* 200 slow frames after a drain never earn another, nor does a long
     * idle that follows them. A long idle after a stable run drains once. */
    for (unsigned i = 0; i < 200; ++i) assert(drain_frame(40000) == 40300000 && !device.prime_remaining);
    assert(drain_frame(10000000) == 10000300000ull);
    assert(drained(130, 4000) == 0 && device.prime_stable == 120);
    assert(drain_frame(10000000) == 10000300000ull);
    assert(drained(4, 4000) == 4 && drained(310, 4000) == 0 && device.prime_stable == 120);
    /* A game turning slow after a stable run past the cooldown arms once at
     * the onset. Its 25 ms periods add no delay to 40 ms frames. */
    unsigned armed = 0, previous = 0;
    for (unsigned i = 0; i < 200; ++i) {
        assert(drain_frame(40000) == 40300000);
        armed += device.prime_remaining > previous;
        previous = device.prime_remaining;
    }
    assert(armed == 1 && !device.prime_remaining && !device.prime_stable);

    /* One drain per explicit transition into the mode. */
    reenter("");
    assert(drained(4, 4000) == 4 && drained(30, 4000) == 0);
    configure("queue_next=2", "");
    assert(drained(30, 4000) == 0);
    /* Leaving through any other policy setting and returning is an entry. */
    const char *away[] = {"queue_next=0", "pace_fps=50", "queue_us=2000", "mode=viewport", "step_on=submit"};
    for (unsigned i = 0; i < sizeof(away) / sizeof(away[0]); ++i) {
        configure("queue_next=2", away[i]);
        assert(armings(3) == 0);
        configure("queue_next=2", "");
        assert(armings(6) == 1 && !device.prime_remaining && drained(10, 4000) == 0);
    }

    /* A setting changed mid-drain: outside the envelope the remaining
     * periods wait. Returning is a change of its own and re-arms all four. */
    reenter("");
    assert(drained(2, 4000) == 2 && device.prime_remaining == 2);
    configure("queue_next=2", "pace_fps=50");
    for (unsigned i = 0; i < 7; ++i) assert(drain_frame(4000) == 20000000 && device.prime_remaining == 2);
    configure("queue_next=2", "");
    assert(drain_frame(4000) == P60 && device.prime_remaining == 2); /* The receipt was for 50 fps. */
    assert(drained(4, 4000) == 4 && drained(10, 4000) == 0);
    /* An unchanged reread mid-drain continues it, a new pattern restarts it. */
    reenter("");
    assert(drained(1, 4000) == 1);
    configure("queue_next=2", "");
    assert(drained(3, 4000) == 3 && drained(10, 4000) == 0);
    reenter("");
    assert(drained(1, 4000) == 1);
    configure("queue_next=2", "pattern=grid2x2");
    assert(drained(4, 4000) == 4 && drained(10, 4000) == 0);

    /* Destroying the chain mid-drain drops its receipt. The next present
     * on a chain reusing the handle keeps 60 fps, then the remaining
     * periods resume. The cooldown prevents a fresh drain. */
    reenter("");
    assert(drained(1, 4000) == 1 && device.prime_remaining == 3);
    jt_DestroySwapchainKHR((VkDevice)&handle, chain_sc, NULL);
    assert(!device.next_ack.seq && !device.prime_sc);
    assert(drain_frame(4000) == P60 && device.prime_remaining == 3);
    assert(drained(3, 4000) == 3 && drained(10, 4000) == 0);
    /* After the cooldown a new chain drains once, a reused handle included. */
    assert(drained(310, 4000) == 0);
    jt_DestroySwapchainKHR((VkDevice)&handle, chain_sc, NULL);
    assert(drain_frame(4000) == P60);
    assert(drained(4, 4000) == 4 && drained(310, 4000) == 0);
    chain_sc = (VkSwapchainKHR)(uintptr_t)43;
    assert(drain_frame(4000) == P60);
    assert(drained(4, 4000) == 4 && drained(10, 4000) == 0);
    set_device_slot(0, NULL);
    puts("Queue drain: four periods per entry, cooldown, stable recovery, slow frames, reloads and chain changes passed");
}

struct drain_state { uint32_t config; VkSwapchainKHR sc; uint64_t last, started; unsigned stable, remaining; };
static struct drain_state drain_state(void) {
    return (struct drain_state){device.prime_config, device.prime_sc, device.prime_last,
                                device.prime_started, device.prime_stable, device.prime_remaining};
}

/* Frames, a 55 ms hole and a 10 s idle: inside the envelope these would
 * drain. Outside it the drain state never moves and no publication is
 * spaced by the drain period unless the cap itself is 40 fps. */
static void outside_envelope(int cap_is_40) {
    const struct drain_state a = drain_state();
    const int work[] = {4000, 4000, 55000, 4000, 4000, 10000000, 4000, 4000};
    for (unsigned k = 0; k < 3; ++k)
        for (unsigned i = 0; i < sizeof(work) / sizeof(work[0]); ++i)
            assert(drain_frame(work[i]) != P40 || cap_is_40);
    const struct drain_state b = drain_state();
    assert(a.config == b.config && a.sc == b.sc && a.last == b.last && a.started == b.started &&
           a.stable == b.stable && a.remaining == b.remaining);
}

static void envelope_test(void) {
    live_start("queue_next=2");
    drain_frame(4000);
    assert(drained(4, 4000) == 4 && drained(130, 4000) == 0 && device.prime_stable == 120);
    const char *outside[] = {"pace_fps=59", "pace_fps=61", "pace_fps=50", "pace_fps=40", "pace_fps=120",
                             "pace_fps=0", "queue_us=24999", "queue_us=2000", "queue_us=25001",
                             "queue_us=0", "mode=viewport", "mode=off", "step_on=submit",
                             "queue_next=1", "queue_next=3", "queue_next=0"};
    for (unsigned i = 0; i < sizeof(outside) / sizeof(outside[0]); ++i) {
        configure("queue_next=2", outside[i]);
        outside_envelope(!strcmp(outside[i], "pace_fps=40"));
    }
    char skip[64];
    snprintf(skip, sizeof(skip), "skip_pid=%d\n", (int)getpid());
    skip_text = skip;
    configure("queue_next=2", "");
    assert(at_get(&cfg.pid_autoskipped));
    outside_envelope(0);
    skip_text = NULL;
    configure("queue_next=2", "");
    assert(!at_get(&cfg.pid_autoskipped));
    device.has_bda = 0;
    outside_envelope(0);
    device.has_bda = 1;
    device.active_mode = MODE_OFF;
    outside_envelope(0);
    device.active_mode = MODE_SPIRV;
    /* Back inside, a changed setting drains once more. */
    reenter("");
    assert(drained(4, 4000) == 4 && drained(30, 4000) == 0);
    set_device_slot(0, NULL);
    puts("Queue drain stays off outside queue_next=2, 60 fps, 25 ms, SPIR-V and a live device passed");
}

/* Recorded from the layer before queue_next existed (3c58abb2) running
 * unchanged_scenario(""): publication and return times and sleeps. */
static const struct step head_trace[] = {
    {0, 12666666, 12366666, 1}, {0, 12666666, 12366666, 1}, {0, 12666666, 12366666, 1},
    {0, 12666666, 12366666, 40}, {0, 18100000, 17800000, 89}, {0, 25000000, 24700000, 124},
    {0, 12666666, 12366666, 1}, {0, 300000, 0, 0}, {0, 12666666, 12366666, 1},
    {0, 12666666, 12366666, 1}, {0, 12666666, 12366666, 1}, {0, 300000, 0, 0},
    {0, 8366666, 8066666, 1}, {0, 12666666, 12366666, 1}, {0, 12666666, 12366666, 1},
    {0, 12666666, 12366666, 1}, {0, 16000000, 15700000, 1}, {0, 16000000, 15700000, 1},
    {0, 16000000, 15700000, 1}, {0, 12666666, 12366666, 40}, {0, 12666666, 12366666, 40},
    {0, 12666666, 12366666, 1}, {0, 12666666, 12366666, 1}, {0, 300000, 0, 0},
    {0, 300000, 0, 0}, {0, 300000, 0, 0}, {0, 300000, 0, 0},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
    {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2}, {0, 12666666, 12366666, 2},
};
static const long head_hits = 59, head_late = 3;

/* Keep the recorded non-deferred trace as a control. Since the acceptance
 * check, per-image surface loss (13) behaves like global failure (11).
 * It cannot earn a hit or advance the following release reference. */
static void check_accepted_trace(unsigned frames) {
    assert(traced == frames && cfg.queue_hits == head_hits-1 && cfg.queue_late == head_late);
    for (unsigned k = 0; k < frames; ++k) {
        const struct step expected = head_trace[k == 13 || k == 14 ? k-2 : k];
        assert(trace[k].publish == expected.publish && trace[k].release == expected.release &&
               trace[k].slept == expected.slept && trace[k].sleeps == expected.sleeps);
    }
}

static void unchanged_test(void) {
    const unsigned frames = sizeof(head_trace) / sizeof(head_trace[0]);
    const char *lines[] = {"", "queue_next=0", "queue_next=1", "queue_next=3", "queue_next=garbage",
                           "queue_next=", "queue_next=22", "queue_next=02", "queue_next=-2",
                           "queue_next=2.0", "queue_next", "Queue_Next=2", "# queue_next=2"};
    for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        unchanged_scenario(lines[i]);
        assert(!at_get(&cfg.queue_next) && !device.next_ack.seq);
        assert(!device.prime_last && !device.prime_remaining && !device.prime_sc);
        check_accepted_trace(frames);
    }
    /* Control: the same script with the recognised value is deferred. */
    unchanged_scenario("queue_next=2");
    assert(at_get(&cfg.queue_next) && traced == frames);
    unsigned same = 0;
    for (unsigned k = 0; k < frames; ++k) same += trace[k].publish == head_trace[k].publish &&
                                                  trace[k].release == head_trace[k].release;
    assert(same < frames);
    /* Nor does the state file for the app move a publication, a return or a
     * sleep: written once, or with each of its calls failing at every tick. */
    for (state_fail = STATE_OK; state_fail < STATE_FAILS; ++state_fail) {
        state_on = 1;
        state_file[0] = 0;
        state_reads = state_writes = state_unlinks = 0;
        unchanged_scenario("");
        check_accepted_trace(frames);
        assert(!state_draft_open && state_writes == (state_fail == STATE_OK));
        /* The first tick writes the file, reading it once for the other
         * processes' lines. A later tick only reads it. */
        if (state_fail == STATE_OK) assert(state_reads >= 2 && !state_unlinks);
        else assert(!state_file[0]);
    }
    state_on = state_fail = 0;
    set_device_slot(0, NULL);
    puts("Without queue_next=2 the present hook keeps the accepted-frame timing sequence");
}

/* The next present with the half-second settings tick due, and the stamp a state written in it gets. */
static uint64_t next_stamp(void) { return (clock_ns + 4000000ull + boot_ahead) / 1000000ull; }
static void tick(void) {
    cfg.last_reload = now_ms() - 500;
    live_frame(4000, 0);
}
static void state_is(int code, uint64_t at) {
    char want[64];
    snprintf(want, sizeof(want), "L1 %llu %d %d\n", (unsigned long long)at, (int)getpid(), code);
    if (strcmp(state_file, want)) {
        fprintf(stderr, "state file is: %swanted: %s", state_file[0] ? state_file : "(absent)\n", want);
        assert(0);
    }
}

/* The state file for the app: this process's line, written from the settings
 * tick of the present hook when its state changes. */
static void state_test(void) {
    char skip[64], before[sizeof(state_file)];
    snprintf(skip, sizeof(skip), "skip_pid=%d\n", (int)getpid());
    state_on = 1;
    state_fail = STATE_OK;
    state_file[0] = 0;
    state_reads = state_writes = state_unlinks = 0;
    live_start("");
    /* Rereading the settings alone writes nothing. The first tick does. */
    assert(!state_reads && !state_writes);
    uint64_t at = next_stamp();
    tick();
    state_is(JT_STATE_ACTIVE, at);
    assert(state_writes == 1);
    /* Frames between ticks do not touch the file. A tick reads it once and finds its line. */
    unsigned reads = state_reads;
    for (unsigned i = 0; i < 5; ++i) live_frame(4000, 0);
    assert(state_reads == reads);
    tick();
    assert(state_reads == reads + 1 && state_writes == 1);
    state_is(JT_STATE_ACTIVE, at);

    /* The compositor's check skips this process, then lets it go. */
    skip_text = skip;
    const uint64_t skipped = next_stamp();
    tick();
    assert(at_get(&cfg.pid_autoskipped) && state_writes == 2 && skipped > at);
    state_is(JT_WHY_AUTOSKIP, skipped);
    tick();
    assert(state_writes == 2);
    state_is(JT_WHY_AUTOSKIP, skipped);
    skip_text = NULL;
    at = next_stamp();
    tick();
    state_is(JT_STATE_ACTIVE, at);
    /* The settings file says off, and on again. */
    configure("mode=off", "");
    assert(state_writes == 3);
    at = next_stamp();
    tick();
    state_is(JT_WHY_SETTINGS, at);
    configure("", "");
    at = next_stamp();
    tick();
    state_is(JT_STATE_ACTIVE, at);
    /* A device that cannot run the requested mode gives its own reason, or none for another mode. */
    device.has_bda = 0;
    device.why = JT_WHY_APP_FEATURES;
    device.why_mode = MODE_SPIRV;
    at = next_stamp();
    tick();
    state_is(JT_WHY_APP_FEATURES, at);
    device.why_mode = MODE_VIEWPORT;
    at = next_stamp();
    tick();
    state_is(JT_WHY_UNPREPARED, at);
    device.has_bda = 1;
    at = next_stamp();
    tick();
    state_is(JT_STATE_ACTIVE, at);
    assert(state_writes == 8 && !state_unlinks);
    /* Off and unarmed is a device without hooks, which only vkCreateDevice can report. */
    device.active_mode = MODE_OFF;
    device.armed = 0;
    at_set(&cfg.mode, MODE_OFF);
    assert(state_code(&device) == JT_WHY_BORN_OFF);
    device.armed = 1;
    assert(state_code(&device) == JT_WHY_SETTINGS);
    device.active_mode = MODE_SPIRV;
    device.armed = 0;
    assert(state_code(&device) == JT_WHY_SETTINGS);
    device.armed = 1;
    at_set(&cfg.mode, MODE_SPIRV);
    assert(state_code(&device) == JT_STATE_ACTIVE);

    /* Each call that can fail: the file stays as it was, the frame is presented
     * (live_frame checks the driver's result), a written temporary file is
     * removed, and the next tick tries again. The stamp is the state's start. */
    for (int fail = STATE_NO_OPEN; fail < STATE_FAILS; ++fail) {
        const unsigned writes = state_writes, unlinks = state_unlinks;
        const int removes = fail == STATE_SHORT_WRITE || fail == STATE_NO_CLOSE || fail == STATE_NO_RENAME;
        strcpy(before, state_file);
        skip_text = skip;
        state_fail = fail;
        const uint64_t began = next_stamp();
        tick();
        assert(at_get(&cfg.pid_autoskipped) && !strcmp(state_file, before) && state_writes == writes);
        assert(state_unlinks == unlinks + (unsigned)removes && !state_draft_open);
        tick();
        assert(!strcmp(state_file, before) && state_unlinks == unlinks + 2u * (unsigned)removes);
        state_fail = STATE_OK;
        const uint64_t healed = next_stamp();
        tick();
        /* Without a clock there was no time to keep. */
        state_is(JT_WHY_AUTOSKIP, fail == STATE_NO_CLOCK ? healed : began);
        assert(state_writes == writes + 1 && healed > began);
        skip_text = NULL;
        at = next_stamp();
        tick();
        state_is(JT_STATE_ACTIVE, at);
    }
    state_on = 0;
    set_device_slot(0, NULL);
    puts("State file: written on change from the settings tick, harmless when it cannot be written");
}

static void pressure_test(void) {
    start(25000);
    at_set(&cfg.pace_fps, 40);
    interval_us = 26250;
    assert(frame(400) == 25000); /* Off by default */
    at_set(&cfg.queue_feedback, 1);
    assert(frame(400) == 26250);
    interval_us = 26251;
    assert(frame(400) == 25000); /* Above ceiling */
    interval_us = 26250;
    ++receipt.game_pid;
    assert(frame(-1) == 25000); /* No stale period */
    unavailable = 1;
    assert(frame(-1) == 25000);
    unavailable = 0;
    interval_us = 16667;
    assert(frame(400) == 25000); /* Explicit cap remains the floor */
    live_start("queue_feedback=1\npace_fps=40");
    assert(at_get(&cfg.queue_feedback));
    assert(phase_at(&device, 0, 1280, 720).flags & JITTER_SHM_FLAG_FEEDBACK);
    configure("queue_feedback=1", "pace_fps=40\npattern=grid2x2");
    assert(!at_get(&cfg.queue_feedback));
    configure("queue_feedback=1", "pace_fps=40\nstep_on=submit");
    assert(!at_get(&cfg.queue_feedback));
    configure("queue_feedback=1", "pace_fps=40\nqueue_next=2");
    assert(!at_get(&cfg.queue_feedback));
    configure("queue_feedback=1", "pace_fps=40\nqueue_us=8000");
    assert(!at_get(&cfg.queue_feedback));
    configure("queue_feedback=1", "");
    assert(!at_get(&cfg.queue_feedback));
    configure("queue_feedback=1", "pace_fps=40");
    assert(at_get(&cfg.queue_feedback));
    configure("pace_fps=40", "");
    assert(!at_get(&cfg.queue_feedback));
    assert(!(phase_at(&device, 0, 1280, 720).flags & JITTER_SHM_FLAG_FEEDBACK));
    set_device_slot(0, NULL);
    puts("Opt-in bounded queue feedback passed");
}

/* The index is valid only for a single active chain. A late reply for
 * another frame must not teach the compositor a new buffer binding. */
static void present_images_test(void) {
    live_start("queue_feedback=1\npace_fps=40");
    interval_us = 25000;
    struct jitter_shm_state *s = &cfg.shm_buf;
    uint32_t epoch = 0;
    for (unsigned i = 0; i < 20; ++i) {
        chain_image = i % 7;
        live_frame(4000, i == 13 ? -1 : 400);
        assert(s->pad1 & JITTER_IMAGES_PRESENT);
        assert(s->version == JITTER_SHM_VERSION && jitter_ledger_format(s));
        if (!i) epoch = s->pad1 & JITTER_CHAIN_MASK;
        assert(epoch && (s->pad1 & JITTER_CHAIN_MASK) == epoch);
        assert(!!(s->pad1 & JITTER_PREVIOUS_ACK) == (i && i != 14));
        for (unsigned j = 0; j <= i && j < JITTER_SHM_RING; ++j)
            assert(jitter_image_slot(s->pad1, s->head_frame_idx - j) == 1 + (i - j) % 7);
    }
    jt_DestroySwapchainKHR((VkDevice)&handle, chain_sc, NULL);
    live_frame(4000, 400);
    assert((s->pad1 & JITTER_CHAIN_MASK) != epoch);
    assert(!(s->pad1 & JITTER_PREVIOUS_ACK));
    assert(!jitter_image_slot(s->pad1, s->head_frame_idx - 1));
    chain_image = 7;
    live_frame(4000, 400);
    assert(s->pad1 & JITTER_IMAGES_PRESENT);
    assert(!jitter_image_slot(s->pad1, s->head_frame_idx));
    assert(jitter_image_key(s, s->head_frame_idx) == 8);
    assert(s->version == JITTER_SHM_EXTENDED && jitter_ledger_format(s));
    epoch = s->pad1 & JITTER_CHAIN_MASK;
    const uint32_t flags = jitter_phase_flags(s);
    for (unsigned i = 0; i < 42; ++i) {
        chain_image = i % 14;
        live_frame(4000, 400);
        assert((s->pad1 & JITTER_CHAIN_MASK) == epoch);
        assert(s->pad1 & JITTER_PREVIOUS_ACK);
        assert(jitter_phase_flags(s) == flags);
        assert(s->version == JITTER_SHM_EXTENDED && jitter_ledger_format(s));
        for (unsigned j = 0; j <= i && j < JITTER_SHM_RING; ++j) {
            uint64_t frame = s->head_frame_idx - j;
            unsigned image = (i - j) % 14;
            assert(jitter_image_slot(s->pad1, frame) == (image < 7 ? image + 1 : 0));
            assert(jitter_image_key(s, frame) == image + 1);
            assert(s->slots[frame % JITTER_SHM_RING].applied_draws);
        }
    }
    // A narrow head does not make the preceding wide slot safe for
    // old readers. Return to v1 exactly when it has left the ring.
    for (unsigned k = 1; k <= JITTER_SHM_RING; ++k) {
        chain_image = k % 7;
        live_frame(4000, 400);
        assert(jitter_ledger_format(s));
        assert(s->version == (k == JITTER_SHM_RING ? JITTER_SHM_VERSION : JITTER_SHM_EXTENDED));
        assert((s->pad1 & JITTER_CHAIN_MASK) == epoch && (s->pad1 & JITTER_PREVIOUS_ACK));
    }
    chain_image = 13;
    live_frame(4000, 400);
    // Neither a replaced swapchain nor an unrepresentable image can
    // carry a previous high tag into the next chain.
    jt_DestroySwapchainKHR((VkDevice)&handle, chain_sc, NULL);
    chain_image = 0;
    live_frame(4000, 400);
    assert(s->flags == flags && !(s->pad1 & JITTER_PREVIOUS_ACK));
    assert(s->version == JITTER_SHM_VERSION && jitter_ledger_format(s));
    for (unsigned j = 1; j < JITTER_SHM_RING; ++j)
        assert(!jitter_image_key(s, s->head_frame_idx - j));
    chain_image = 13;
    live_frame(4000, 400);
    assert(jitter_image_key(s, s->head_frame_idx) == 14);
    chain_image = 14;
    live_frame(4000, 400);
    assert(!s->pad1 && s->flags == flags);
    chain_image = 1;
    live_frame(4000, 400);
    assert(s->pad1 && !(s->pad1 & JITTER_PREVIOUS_ACK));
    configure("pace_fps=40", "");
    live_frame(4000, 400);
    assert(!s->pad1);
    set_device_slot(0, NULL);
}

static void deferred_tag_test(void) {
    live_start("queue_next=2\nimage_tags=1");
    chain_image = 1;
    deferred_frame(&chain, 4000, -1);
    const uint32_t epoch = wire.pad1 & JITTER_CHAIN_MASK;
    assert(epoch && !(wire.pad1 & JITTER_PREVIOUS_ACK));
    chain_image = 2;
    deferred_frame(&chain, 4000, 400);
    assert(wire.pad1 & JITTER_PREVIOUS_ACK);
    assert((wire.pad1 & JITTER_CHAIN_MASK) == epoch);
    assert(jitter_image_slot(wire.pad1, wire.head_frame_idx - 1) == 2);
    assert(jitter_image_slot(wire.pad1, wire.head_frame_idx) == 3);
    deferred_frame(&chain, 4000, -1);
    assert(!(wire.pad1 & JITTER_PREVIOUS_ACK));
    drop_read = 1;
    deferred_frame(&chain, 4000, 400);
    assert(!(wire.pad1 & JITTER_PREVIOUS_ACK));
    drop_read = 0;
    deferred_frame(&chain, 4000, 400);
    assert(wire.pad1 & JITTER_PREVIOUS_ACK);
    driver_result = VK_ERROR_OUT_OF_DATE_KHR;
    deferred_frame(&chain, 4000, 400);
    assert(!device.next_ack.seq);
    driver_result = VK_SUCCESS;
    deferred_frame(&chain, 4000, 400);
    assert(!(wire.pad1 & JITTER_PREVIOUS_ACK));
    jt_DestroySwapchainKHR((VkDevice)&handle, chain_sc, NULL);
    deferred_frame(&chain, 4000, 400);
    assert(!(wire.pad1 & JITTER_PREVIOUS_ACK));
    chain_image = 1;
    set_device_slot(0, NULL);
}

static void alternating_owner_test(void) {
    static struct dev a, b;
    chain_sc = (VkSwapchainKHR)(uintptr_t)41;
    struct jitter_shm_state s = {0};
    chain_image = 1;
    s.pad1 = present_images(&a, &chain, &s, 1);
    s.head_frame_idx = 1;
    chain_image = 2;
    s.pad1 = present_images(&b, &chain, &s, 1);
    assert(jitter_image_slot(s.pad1, 1) == 3);
    uint32_t other_epoch = s.pad1 & JITTER_CHAIN_MASK;
    chain_image = 0;
    uint32_t tag = present_images(&a, &chain, &s, 2);
    assert((tag & JITTER_CHAIN_MASK) != other_epoch);
    assert(!jitter_image_slot(tag, 1) && jitter_image_slot(tag, 2) == 1);
    assert(!(tag & JITTER_PREVIOUS_ACK));
}

static void confirmation_test(void) {
    live_start("queue_feedback=1\npace_fps=40");
    at_set(&device.swap_w, 1280);
    at_set(&device.swap_h, 720);
    interval_us = 25000;
    status_test = 1;
    VkResult result = VK_SUCCESS;
    chain.pResults = &result;
    unsigned base = provisional;
    /* Both status sources must accept this exact call. */
    const VkResult statuses[] = {VK_SUCCESS, VK_SUBOPTIMAL_KHR, VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_DEVICE_LOST};
    for (unsigned a = 0; a < 4; ++a) for (unsigned b = 0; b < 4; ++b) {
        driver_result = statuses[a];
        per_image = statuses[b];
        long hits = at_get(&cfg.queue_hits);
        uint64_t before = clock_ns;
        live_frame(4000, 400);
        assert(++base == provisional && !lock_fd && result == per_image);
        assert(wire.slots[wire.head_frame_idx % 8].timestamp_ns == before + 4000000);
        int accepted = a < 2 && b < 2;
        assert(jitter_present_pending(&wire) == !accepted && jitter_present_pending(&cfg.shm_buf) == !accepted);
        assert(at_get(&cfg.queue_hits) == hits + accepted);
        if (accepted) {
            assert(!memcmp(&wire, &cfg.shm_buf, sizeof(wire)));
            struct jsr_identity id = {0};
            struct jitter_attachment early = {2, 3, before + 4000001, 4, 1280, 720};
            uint64_t selected = 0;
            assert(jsr_identify(&id, &early, &wire, clock_ns, &selected) == JSR_LATEST);
            assert(selected == wire.head_frame_idx);
        } else assert(clock_ns == before + 4300000);
    }
    status_test = 0;
    chain.pResults = NULL;
    driver_result = VK_SUCCESS;
    for (mutation = 1; mutation <= 7; ++mutation) {
        live_frame(4000, 400);
        assert(jitter_present_pending(&cfg.shm_buf) && !lock_fd && wire.seq_begin != wire.seq_end);
        if (mutation == 4) --cfg.shm_seq;
    }
    mutation = 0;
    for (max_seal = 0; max_seal < 4; ++max_seal) {
        live_frame(4000, 400);
        /* A short seal can clear the low bit, but must never be readable. */
        assert(jitter_present_pending(&cfg.shm_buf) && !lock_fd && wire.seq_begin != wire.seq_end);
        struct jsr_history h = {0};
        assert(jsr_source_sequence(&h, &wire, wire.head_frame_idx, clock_ns, NULL) == JSR_INACTIVE);
    }
    unsigned epoch = wire.pad1 & JITTER_CHAIN_MASK;
    live_frame(4000, 400);
    assert(!jitter_present_pending(&cfg.shm_buf) && (wire.pad1 & JITTER_CHAIN_MASK) != epoch);
    assert(!(wire.pad1 & JITTER_PREVIOUS_ACK));
    assert(!jitter_image_slot(wire.pad1, wire.head_frame_idx-1));
    assert(!wire.slots[(wire.head_frame_idx-1) % 8].applied_draws);
    set_device_slot(0, NULL);
    puts("Tagged Adaptive in-call, seal, status, replacement and recovery checks passed");
}

static void rejection_test(const char *policy) {
    live_start(policy);
    interval_us = 25000;
    at_set(&device.swap_w, 1280);
    at_set(&device.swap_h, 720);
    for (int i=0; i<4; ++i) live_frame(4000,400);
    assert(!jitter_present_pending(&wire));
    struct jsr_history h = {0};
    uint64_t first = wire.head_frame_idx;
    assert(jsr_sequence(&h,&wire,first,clock_ns) == JSR_RESTART);
    VkResult result = VK_SUCCESS;
    chain.pResults = &result;
    for (int i=0; i<3; ++i) {
        result = i==2 ? VK_ERROR_SURFACE_LOST_KHR : VK_SUCCESS;
        driver_result = i==0 ? VK_ERROR_OUT_OF_DATE_KHR : i==1 ? VK_ERROR_SURFACE_LOST_KHR : VK_SUCCESS;
        live_frame(4000,400);
        assert(jitter_present_pending(&wire) && !device.next_ack.seq);
        assert(jsr_sequence(&h,&wire,wire.head_frame_idx,clock_ns) == JSR_INACTIVE);
    }
    driver_result = VK_SUCCESS;
    chain.pResults = NULL;
    VkSwapchainKHR swaps[] = {chain_sc,(VkSwapchainKHR)(uintptr_t)42};
    uint32_t images[] = {1,2};
    VkResult results[] = {VK_SUCCESS, VK_ERROR_OUT_OF_DATE_KHR};
    VkPresentInfoKHR multi = {.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount=2,
        .pSwapchains=swaps,.pImageIndices=images,.pResults=results};
    assert(jt_QueuePresentKHR((VkQueue)&handle,&multi)==VK_SUCCESS);
    assert(jitter_present_pending(&wire) && !device.next_ack.seq);
    assert(results[0]==VK_SUCCESS && results[1]==VK_ERROR_OUT_OF_DATE_KHR);
    live_frame(4000,400);
    assert(wire.head_frame_idx==first+5 && wire.seq_begin==wire.seq_end);
    assert(jsr_sequence(&h,&wire,first+1,clock_ns)==JSR_INACTIVE);
    for(unsigned i=1; i<=4; ++i) assert(!wire.slots[(first+i)%8].applied_draws);
    assert(jsr_sequence(&h,&wire,first+5,clock_ns)==JSR_RESTART);
    live_frame(4000,400);
    assert(jsr_sequence(&h,&wire,first+6,clock_ns)==JSR_ADVANCE);
    set_device_slot(0,NULL);
}

static void independent_tags(void) {
    live_start("queue_us=0\npace_fps=0\nimage_tags=1");
    at_set(&device.swap_w, 1280);
    at_set(&device.swap_h, 720);
    for (int i = 0; i < 5; ++i) {
        uint64_t now = clock_ns;
        live_frame(4000, 0);
        assert(clock_ns == now + 4300000 && !wire.pad0);
        assert(!(wire.flags & JITTER_SHM_FLAG_FEEDBACK));
        assert(jitter_image_slot(wire.pad1, wire.head_frame_idx) == 1 + chain.pImageIndices[0]);
        assert(!(wire.pad1 & JITTER_PREVIOUS_ACK));
    }
    configure("image_tags=2", "");
    live_frame(4000, 0);
    assert(!wire.pad1);
    set_device_slot(0, NULL);
}

int main(void) {
    independent_tags();
    confirmation_test();
    rejection_test("queue_us=0\npace_fps=0");
    rejection_test("pace_fps=40");
    rejection_test("queue_next=2");
    rejection_test("queue_feedback=1\npace_fps=40");
    resize_test();
    alternating_owner_test();
    present_images_test();
    deferred_tag_test();
    pressure_test();
    unchanged_test();
    state_test();
    drain_test();
    taa_epoch_test();
    envelope_test();
    deferred_test();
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
