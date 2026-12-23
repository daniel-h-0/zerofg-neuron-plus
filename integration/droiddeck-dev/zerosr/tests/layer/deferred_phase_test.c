/* Linux host test (review rv1219-native, finding N1). Which frame do a render
 * pass begun, or a command buffer submitted, while the present hook sleeps
 * belong to?
 *
 * Assumption, not checked here: the application begins passes or submits work
 * on another thread while its own vkQueuePresentKHR call is inside the layer.
 * Whether a given game or translation layer (DXVK, for example) does so was
 * not read or measured for this test.
 *
 * A pass takes   st->current = phase_at(d, at_get(&d->frame_seq), ...)  (begin_pass_common)
 * A submission   merges into d->submitted                               (submitted_commands)
 * A frame closes when its boundary takes d->submitted and frame_seq + 1, and
 * is published active only if its passes match phase_at(completed)  (on_frame_boundary).
 *
 * With queue_next unset the layer closes and publishes the frame before the
 * driver's present and sleeps afterwards. Before the fix, queue_next=2 slept for the
 * receipt and the cap before it closes the frame. Work begun or submitted in
 * that sleep is then counted against the frame being presented:
 *   case "begun in sleep":   the next frame's passes carry the presented
 *                            frame's phase, so the next frame is published
 *                            inactive (lost, not mislabelled);
 *   case "submitted in sleep": the next frame's draws join the presented
 *                            frame with matching labels: every slot is active
 *                            and each slot describes the following picture.
 * A pass begun before the previous present call takes the old phase in both
 * modes; that window predates queue_next=2 and is reported, not asserted.
 *
 *   cc -O1 -g -no-pie -pthread -I"$b/include" -I"$b/gen" -fsanitize=address,undefined \
 *      -fno-sanitize-recover=all deferred_phase_test.c -o t && ./t
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define clock_gettime mock_clock
#define nanosleep mock_sleep
#define pwrite mock_write
#define pread mock_read
#define open mock_open
#define close mock_close
#define read mock_text
#define write mock_log
#include "../../layer/jitter_trial_layer.c"

enum { BEFORE_PRESENT, BEGUN_IN_SLEEP, SUBMITTED_IN_SLEEP, BEFORE_PREVIOUS_PRESENT };
static const char *const CASES[] = {"begun and submitted before its present", "begun in the previous present's sleep",
                                    "begun and submitted in the previous present's sleep",
                                    "begun before the previous present call"};

static struct dev device;
static char dispatch;
static dkey handle = &dispatch;
static uint64_t clock_ns = 3000000000ull;
static struct jitter_queue_ack published, receipt;
static int last_active;
static uint32_t last_draws;
static int sleep_case, submitted_this_present;
static uint32_t next_picture;      /* index of the picture the next submitted work belongs to */
static struct phase sleep_phase;   /* what begin_pass_common would assign during a sleep */
static int slept_in_present;

/* Draws are tagged with their picture: picture k carries k + 1 jittered draws. */
static struct rendered work(uint32_t picture, struct phase phase) {
    struct rendered r = {.passes = 8, .draws = 300, .passes_jit = 4, .draws_jit = picture + 1};
    r.phase = phase;
    return r;
}

int mock_clock(int id, struct jt_timespec *ts) {
    assert(id == JT_CLOCK_MONOTONIC);
    ts->tv_sec = clock_ns / 1000000000ull;
    ts->tv_nsec = clock_ns % 1000000000ull;
    return 0;
}

int mock_sleep(const struct jt_timespec *ts, struct jt_timespec *left) {
    assert(!ts->tv_sec && ts->tv_nsec > 0 && !left);
    /* Another thread begins the next picture's pass now (begin_pass_common). */
    sleep_phase = phase_at(&device, at_get(&device.frame_seq), 1280, 720);
    slept_in_present = 1;
    if (sleep_case == SUBMITTED_IN_SLEEP && !submitted_this_present) {
        /* ... and submits it on another queue (the submit hook's merge). */
        const struct rendered batch = work(next_picture, sleep_phase);
        submitted_commands(&device, &batch);
        submitted_this_present = 1;
    }
    clock_ns += (uint64_t)ts->tv_nsec;
    return 0;
}

int mock_open(const char *path, int flags, ...) {
    assert(!strcmp(path, "ledger") && flags == (JT_O_RDONLY | JT_O_CLOEXEC));
    return 43;
}
int mock_close(int fd) { assert(fd == 43); return 0; }
long mock_text(int fd, void *data, size_t size) { (void)fd; (void)data; (void)size; abort(); }
long mock_log(int fd, const void *data, size_t size) { assert(fd == 2 && data); return (long)size; }

long mock_write(int fd, const void *data, size_t size, long offset) {
    const struct jitter_shm_state *s = data;
    assert(fd == 42 && offset == 0 && size == sizeof(*s));
    const struct jitter_shm_slot *slot = &s->slots[s->head_frame_idx % JITTER_SHM_RING];
    published = (struct jitter_queue_ack){slot->timestamp_ns, slot->frame_idx, s->game_pid,
                                          s->seq_begin, 16667, s->seq_end};
    last_active = (s->flags & JITTER_SHM_FLAG_ACTIVE) != 0;
    last_draws = slot->applied_draws;
    return (long)size;
}

/* The compositor answers at once: the receipt never holds the game back. */
long mock_read(int fd, void *data, size_t size, long offset) {
    assert(fd == 43 && offset == sizeof(struct jitter_shm_state) && size == sizeof(receipt));
    receipt = published;
    memcpy(data, &receipt, size);
    return (long)size;
}

static VkResult VKAPI_CALL present(VkQueue queue, const VkPresentInfoKHR *info) {
    assert(queue == (VkQueue)&handle && info->swapchainCount == 1);
    clock_ns += 300000;
    return VK_SUCCESS;
}

static void VKAPI_CALL destroy(VkDevice d, VkSwapchainKHR sc, const VkAllocationCallbacks *a) {
    (void)d; (void)sc; (void)a;
}

static void setup(int deferred) {
    memset(&cfg, 0, sizeof(cfg));
    memset(&device, 0, sizeof(device));
    device.key = &dispatch;
    device.present = present;
    device.destroy_sc = destroy;
    set_device_slot(0, &device);
    cfg.shm_fd = 42;
    strcpy(cfg.shm_path, "ledger");
    at_set(&cfg.step_on, STEP_PRESENT);
    at_set(&cfg.mode, MODE_SPIRV);
    at_set(&cfg.pattern, PAT_RGSS4);
    at_set(&cfg.flip_y, FLIP_OFF);
    at_set(&cfg.pace_fps, 60);
    at_set(&cfg.queue_us, 25000);
    at_set(&cfg.queue_next, deferred);
    device.active_mode = MODE_SPIRV;
    device.has_bda = device.armed = 1;
    cfg.last_reload = cfg.last_log = now_ms();
}

/* Present `frames` pictures of 4 ms game work. Returns the number of
 * presents after the first whose slot is active and describes exactly the
 * picture being presented. */
static int run(int deferred, int which, int frames) {
    setup(deferred);
    sleep_case = which;
    VkSwapchainKHR sc = (VkSwapchainKHR)(uintptr_t)41;
    uint32_t image = 0;
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1,
                           .pSwapchains = &sc, .pImageIndices = &image};
    int right = 0, have_sleep_phase = 0;
    struct phase recorded = phase_at(&device, 0, 1280, 720), early = recorded;
    for (int k = 0; k < frames; ++k) {
        clock_ns += 4000000;
        cfg.last_reload = now_ms() - 10; /* keep the in-memory policy; no settings file */
        next_picture = (uint32_t)k + 1;
        if (which == SUBMITTED_IN_SLEEP) {
            /* The first present has no earlier release, so it does not sleep:
             * work that found no sleep to land in is submitted now. */
            if (k == 0 || !submitted_this_present) {
                const struct rendered batch = work((uint32_t)k, phase_at(&device, at_get(&device.frame_seq), 1280, 720));
                submitted_commands(&device, &batch);
            }
            submitted_this_present = 0;
        } else {
            if (which == BEFORE_PRESENT || !have_sleep_phase)
                recorded = phase_at(&device, at_get(&device.frame_seq), 1280, 720);
            if (which == BEFORE_PREVIOUS_PRESENT && k > 0) recorded = early;
            device.submitted = work((uint32_t)k, recorded);
        }
        /* The next picture's first pass, begun before this present call. */
        early = phase_at(&device, at_get(&device.frame_seq), 1280, 720);
        slept_in_present = 0;
        assert(jt_QueuePresentKHR((VkQueue)&handle, &pi) == VK_SUCCESS);
        if (k > 0) right += last_active && last_draws == (uint32_t)k + 1;
        if (slept_in_present) { recorded = sleep_phase; have_sleep_phase = 1; }
        else have_sleep_phase = 0;
    }
    return right;
}

int main(void) {
    const int frames = 40;
    int bad = 0;
    for (int which = BEFORE_PRESENT; which <= BEFORE_PREVIOUS_PRESENT; ++which) {
        for (int deferred = 0; deferred <= 1; ++deferred) {
            const int got = run(deferred, which, frames);
            const int ok = got == frames - 1;
            const int asserted = which != BEFORE_PREVIOUS_PRESENT;
            printf("%s queue_next=%s, work %s: %d of %d presents publish that picture, active\n",
                   !asserted ? "INFO" : ok ? "PASS" : "FAIL", deferred ? "2" : "unset", CASES[which], got,
                   frames - 1);
            bad += asserted && !ok;
        }
    }
    /* Another presenter can close a newer boundary during our wait.
     * Simulate the interleaving without depending on scheduler timing. */
    struct closed_frame older, newer;
    struct jitter_queue_ack stale = {0};
    lock_take(&cfg.lock);
    close_frame_held(&device, NULL, &older);
    close_frame_held(&device, NULL, &newer);
    publish_frame_held(&device, &newer, NULL);
    const uint32_t newest_seq = published.seq;
    publish_frame_held(&device, &older, &stale);
    assert(published.seq == newest_seq && !stale.seq);
    lock_give(&cfg.lock);
    if (bad) {
        printf("FAIL: work begun or submitted while the deferred present sleeps is counted against the presented frame\n");
        return 1;
    }
    printf("Deferred present closes the frame before it sleeps: passed\n");
    return 0;
}
