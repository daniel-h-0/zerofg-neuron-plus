/* Parallel recording with a no-op driver. Each thread owns one long-lived
 * command buffer and one short-lived pool. No Vulkan device is needed. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../layer/jitter_trial_layer.c"
/* The freestanding layer declares the ABI of these two time functions.
 * Do not redeclare them with the host libc's struct timespec spelling. */
#define clock_gettime unused_host_clock_gettime
#define nanosleep unused_host_nanosleep
#include <pthread.h>
#undef clock_gettime
#undef nanosleep

enum { THREADS = 4, BATCH = 128 };
struct lane {
    dkey key;
    unsigned rounds, churn;
    uint64_t forwarded;
    dkey buffers[BATCH];
};

static char dispatch;
static struct dev d;
static struct lane lanes[THREADS];
static pthread_barrier_t gate;

static void VKAPI_CALL count_draw(VkCommandBuffer cb, uint32_t vc, uint32_t ic, uint32_t v, uint32_t i) {
    ((struct lane *)cb)->forwarded += vc;
}
static VkResult VKAPI_CALL allocate(VkDevice device, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out) {
    struct lane *lane = (struct lane *)info->commandPool;
    for (unsigned i = 0; i < BATCH; i++) {
        lane->buffers[i] = &dispatch;
        out[i] = (VkCommandBuffer)&lane->buffers[i];
    }
    return VK_SUCCESS;
}
static void VKAPI_CALL release(VkDevice device, VkCommandPool pool, uint32_t count, const VkCommandBuffer *cbs) {}
static void VKAPI_CALL destroy(VkDevice device, VkCommandPool pool, const VkAllocationCallbacks *alloc) {}

static void *record(void *arg) {
    struct lane *lane = arg;
    VkCommandBuffer cb = (VkCommandBuffer)lane;
    VkCommandBufferAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = (VkCommandPool)lane, .commandBufferCount = BATCH};
    struct cb_state *st = cb_get(&d, cb, 1);
    st->in_pass = st->has_pipe = st->pipe.patched = st->pass_eligible = 1;
    st->current = (struct phase){.mode = MODE_SPIRV, .w = 1280, .h = 720, .ix = -2, .iy = -6, .period = 4};
    pthread_barrier_wait(&gate);
    for (unsigned cycle = 0; cycle < lane->rounds; cycle++) {
        for (unsigned i = 0; i < 1024; i++) jt_CmdDraw(cb, 256, 1, 0, 0);
        if (lane->churn) {
            VkCommandBuffer extra[BATCH];
            assert(jt_AllocateCommandBuffers(d.handle, &alloc, extra) == VK_SUCCESS);
            jt_FreeCommandBuffers(d.handle, alloc.commandPool, BATCH / 2, extra);
            jt_DestroyCommandPool(d.handle, alloc.commandPool, NULL);
            for (unsigned i = 0; i < BATCH; i++) assert(!cb_get(&d, extra[i], 0));
        }
    }
    pthread_barrier_wait(&gate);
    assert(st->recorded.passes_jit == 1 && st->recorded.draws_jit == lane->rounds * 1024);
    assert(lane->forwarded == (uint64_t)lane->rounds * 1024 * 256);
    return NULL;
}

static void run(unsigned n, unsigned rounds, unsigned churn) {
    pthread_t threads[THREADS];
    assert(!pthread_barrier_init(&gate, NULL, n + 1));
    for (unsigned i = 0; i < n; i++) {
        struct lane *lane = &lanes[i];
        lane->key = &dispatch;
        lane->rounds = rounds;
        lane->churn = churn;
        lane->forwarded = 0;
        memset(cb_get(&d, (VkCommandBuffer)lane, 1), 0, sizeof(struct cb_state));
        assert(!pthread_create(&threads[i], NULL, record, lane));
    }
    uint64_t start = now_ns();
    pthread_barrier_wait(&gate);
    pthread_barrier_wait(&gate);
    uint64_t elapsed = now_ns() - start;
    for (unsigned i = 0; i < n; i++) assert(!pthread_join(threads[i], NULL));
    assert(!pthread_barrier_destroy(&gate));
    if (!churn) printf("threads=%u aggregate_ns_per_draw=%.3f\n", n, (double)elapsed / (n * rounds * 1024));
}

int main(int argc, char **argv) {
    d.key = &dispatch;
    d.handle = (VkDevice)&d.key;
    d.active_mode = MODE_SPIRV;
    d.draw = count_draw;
    d.alloc_cbs = allocate;
    d.free_cbs = release;
    d.destroy_pool = destroy;
    set_device_slot(0, &d);
    run(THREADS, 48, 1);
    assert(d.cbs.live == THREADS);
    puts("Concurrent recording and pool reuse passed");
    if (argc == 2 && !strcmp(argv[1], "--bench")) {
        for (unsigned n = 1; n <= THREADS; n *= 2)
            for (int rep = 0; rep < 5; rep++) run(n, 1024 / n, 0);
    }
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
    return 0;
}
