/* Isolate the injector's CPU work from the driver. Run as a stand-alone
 * process inside an empty scratch directory. No GPU, ADB or cDSP calls.
 * The benchmark creates exactly cost.conf, cost.skip and cost.ledger. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../layer/jitter_trial_layer.c"
#ifdef NDEBUG
#error This benchmark checks each operation using assertions.
#endif

enum { SAMPLES = 15, PIPELINES = 256 };
static char dispatch;
static dkey handle = &dispatch;
#define CMD ((VkCommandBuffer)&handle)
static struct dev d;
static struct pipe_info pipeline[PIPELINES];
static unsigned calls, writes, barriers, binds;
static struct jitter_queue_ack ticket;
static int reader;
static struct cb_state *state;

static void VKAPI_CALL draw(VkCommandBuffer cb, uint32_t v, uint32_t n, uint32_t a, uint32_t b) { ++calls; }
static void VKAPI_CALL bind(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipeline pipe) { ++binds; }
static void VKAPI_CALL viewport(VkCommandBuffer cb, uint32_t count, const VkViewport *vps) {}
static void VKAPI_CALL depth(VkCommandBuffer cb, VkBool32 en) {}
static void VKAPI_CALL update(VkCommandBuffer cb, VkBuffer buf, VkDeviceSize offset, VkDeviceSize n, const void *p) {
    ++writes;
}
static void VKAPI_CALL barrier(VkCommandBuffer cb, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                               VkDependencyFlags flags, uint32_t m, const VkMemoryBarrier *mem,
                               uint32_t n, const VkBufferMemoryBarrier *dep, uint32_t k, const VkImageMemoryBarrier *img) {
    ++barriers;
}

static void new_file(const char *path, const char *body) {
    FILE *fp = fopen(path, "wx");
    if (!fp) { fprintf(stderr, "use a fresh scratch directory for %s\n", path); exit(2); }
    if (fputs(body, fp) < 0 || fclose(fp)) exit(3);
}

static void bind_for(unsigned i) {
    VkPipeline p = (VkPipeline)(uintptr_t)(1 + (i % PIPELINES));
    jt_CmdBindPipeline(CMD, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
}

static void frame(void) {
    calls = writes = barriers = binds = 0;
    memset(state, 0, offsetof(struct cb_state, pool));
    for (unsigned pass = 0; pass < 25; ++pass) {
        struct pass_desc scene = {.w = 1280, .h = 720, .colours = 1, .has_depth = 1};
        if (!pass) { scene.w = scene.h = 1024; scene.colours = 0; }
        if (pass > 12) { scene.has_depth = 0; scene.all_ldr = 1; }
        begin_pass_common(&d, CMD, &scene);
        VkViewport view = {0, (float)scene.h, (float)scene.w, -(float)scene.h, 0, 1};
        jt_CmdSetViewportWithCount(CMD, 1, &view);
        for (unsigned j = 0; j < 40; ++j) {
            if (!(j % 2)) bind_for(pass * 20 + j / 2);
            if (!(j % 10)) {
                jt_CmdSetDepthTestEnable(CMD, scene.has_depth);
                jt_CmdSetDepthWriteEnable(CMD, scene.has_depth);
            }
            jt_CmdDraw(CMD, 250, 1, 0, 0);
        }
        end_pass_common(&d, CMD);
    }
    assert(calls == 1000 && binds == 500 && writes == 3 && barriers == 6);
    assert(state->recorded.passes_jit == 12 && state->recorded.draws_jit == 480);
}

static void publish(void) {
    struct rendered r = {.passes = 25, .draws = 1000, .passes_jit = 12, .draws_jit = 480};
    r.phase = phase_at(&d, at_get(&d.frame_seq), 1280, 720);
    on_frame_boundary(&d, &ticket, &r, NULL);
    assert(ticket.seq && ticket.seq == cfg.shm_seq);
}

static void read_persistent(void) {
    struct jitter_queue_ack ack;
    long n = pread(reader, &ack, sizeof(ack), sizeof(struct jitter_shm_state));
    assert(n == (long)sizeof(ack) && jitter_queue_state(ticket, ack) == 1);
}

static int compare_ns(const void *x, const void *y) {
    uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y;
    return (a > b) - (a < b);
}

#define TIME(name, repetitions, operation) do { \
    uint64_t samples[SAMPLES]; \
    for (int sample = 0; sample < SAMPLES; ++sample) { \
        uint64_t start = now_ns(); \
        for (unsigned i = 0; i < (repetitions); ++i) { operation; } \
        samples[sample] = now_ns() - start; \
    } \
    qsort(samples, SAMPLES, sizeof(*samples), compare_ns); \
    printf("%s median_ns=%.2f p90_ns=%.2f\n", name, (double)samples[SAMPLES/2] / (repetitions), \
           (double)samples[SAMPLES*9/10] / (repetitions)); \
} while (0)

int main(void) {
    new_file("cost.conf", "mode=spirv\npattern=rgss4\nrequire_depth=1\nrequire_depth_state=1\n"
             "match_res=auto\nflip_y=auto\narm=1\nqueue_us=5000\nlog_every=0\npace_fps=0\n");
    new_file("cost.skip", "skip_pid=0\n");
    new_file("cost.ledger", "");
    strcpy(cfg.config, "cost.conf");
    strcpy(cfg.autoskip_path, "cost.skip");
    strcpy(cfg.shm_path, "cost.ledger");
    cfg.shm_fd = -1;
    reload(1);
    cfg.last_reload = cfg.last_log = now_ms();
    d.key = &dispatch;
    d.handle = (VkDevice)&handle;
    d.armed = d.has_bda = 1;
    d.active_mode = MODE_SPIRV;
    d.bda_buf = (VkBuffer)1;
    d.bda_stages = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    d.draw = draw;
    d.bind_pipe = bind;
    d.set_vp_cnt = viewport;
    d.set_depth_test = d.set_depth_write = depth;
    d.update_buf = update;
    d.barrier = barrier;
    at_set(&d.swap_w, 1280);
    at_set(&d.swap_h, 720);
    at_set(&d.latched_flip_y, 2);
    set_device_slot(0, &d);
    for (unsigned i = 0; i < PIPELINES; ++i) {
        pipeline[i].dynamic_vp_count = pipeline[i].patched = 1;
        pipeline[i].has_dyn_depth_test = pipeline[i].has_dyn_depth_write = 1;
        assert(map_put(&d.pipes, i + 1, H(&pipeline[i])));
    }
    state = cb_get(&d, CMD, 1);
    printf("device_bytes=%zu recording_bytes=%zu pipeline_bytes=%zu\n",
           sizeof(d), sizeof(*state), sizeof(pipeline[0]));
    frame();
    TIME("record_25passes_500binds_1000draws", 128, frame());
    TIME("bind_pipeline", 65536, bind_for(i));
    TIME("reload_config_and_skip", 128, reload(0));
    TIME("publish_ledger", 256, publish());
    ticket.interval_us = 16667;
    assert(pwrite(cfg.shm_fd, &ticket, sizeof(ticket), sizeof(struct jitter_shm_state)) == sizeof(ticket));
    reader = open(cfg.shm_path, JT_O_RDONLY | JT_O_CLOEXEC);
    assert(reader >= 0);
    TIME("matched_queue_receipt", 256, assert(wait_for_fold(ticket) == 16667));
    TIME("persistent_pread_control", 256, read_persistent());
    close(reader);
    close(cfg.shm_fd);
    map_free(&d.pipes);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
    return 0;
}
