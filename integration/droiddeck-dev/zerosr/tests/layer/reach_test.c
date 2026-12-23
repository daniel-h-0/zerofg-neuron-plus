/* Which passes get the shift, how large it is and what the ledger says, for
 * whole games described as a list of passes. Only fake driver commands are
 * recorded. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../layer/jitter_trial_layer.c"

static char dispatch;
static dkey handles[4];
#define CMD ((VkCommandBuffer)&handles[0])
#define QUEUE ((VkQueue)&handles[1])
static float value[4];
static void VKAPI_CALL put(VkCommandBuffer cb, VkBuffer buf, VkDeviceSize offset, VkDeviceSize n, const void *src) { memcpy(value, src, sizeof(value)); }
static void VKAPI_CALL sync(VkCommandBuffer cb, VkPipelineStageFlags a, VkPipelineStageFlags b, VkDependencyFlags f, uint32_t m, const VkMemoryBarrier *mem,
                            uint32_t n, const VkBufferMemoryBarrier *dep, uint32_t k, const VkImageMemoryBarrier *im) {}
static VkResult VKAPI_CALL begin(VkCommandBuffer cb, const VkCommandBufferBeginInfo *info) { return VK_SUCCESS; }
static void VKAPI_CALL draw(VkCommandBuffer cb, uint32_t vc, uint32_t ic, uint32_t v, uint32_t i) {}
static void VKAPI_CALL viewport(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkViewport *vp) {}
static VkResult VKAPI_CALL submit(VkQueue q, uint32_t n, const VkSubmitInfo *si, VkFence f) { return VK_SUCCESS; }
static VkResult VKAPI_CALL present(VkQueue q, const VkPresentInfoKHR *pi) { return VK_SUCCESS; }

/* colours: 0 depth only, 1 HDR, 2 8-bit, 3 the swapchain itself.
 * solid: draws that test and write depth. other: draws that do not.
 * resumed: the pass is begun and suspended empty, and drawn after it is resumed. */
struct pass { int colours, depth; uint32_t w, h; int solid, other; int vx, vy, vw, vh, unpatched, resumed; };
static struct dev d;
static long frames;
static float shift[16][2], guard[16];
static int took[16];

static void start(uint32_t w, uint32_t h) {
    map_free_ptrs(&d.cbs);
    memset(&d, 0, sizeof(d));
    for (int i = 0; i < 4; ++i) handles[i] = &dispatch;
    d.key = &dispatch;
    set_device_slot(0, &d);
    d.armed = d.has_bda = 1;
    d.active_mode = MODE_SPIRV;
    d.bda_stages = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    d.bda_buf = (VkBuffer)1;
    d.barrier = sync; d.update_buf = put; d.begin_cb = begin; d.draw = draw; d.set_vp = viewport;
    d.queue_submit = submit; d.present = present;
    at_set(&d.swap_w, w); at_set(&d.swap_h, h);
    at_set(&cfg.mode, MODE_SPIRV); at_set(&cfg.pattern, PAT_RGSS4); at_set(&cfg.flip_y, FLIP_AUTO);
    at_set(&cfg.w_guard, 1); at_set(&cfg.req_depth, 1); at_set(&cfg.res_mode, RES_AUTO); at_set(&cfg.auto_skip_scaled, 1);
    at_set(&cfg.skip, SKIP_SWAPCHAIN | SKIP_LDR | SKIP_FULLSCREEN | SKIP_SMALL);
    at_set(&cfg.reach, 1); at_set(&cfg.classic, 0); at_set(&cfg.step_on, STEP_PRESENT);
    memset(&cfg.shm_buf, 0, sizeof(cfg.shm_buf));
    strcpy(cfg.shm_path, "/dev/null");
    cfg.shm_fd = -1;
    frames = 0;
}

static void frame(const struct pass *p, int n) {
    cfg.last_reload = now_ms(); /* the settings of start() stay */
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    assert(jt_BeginCommandBuffer(CMD, &bi) == VK_SUCCESS);
    for (int i = 0; i < n; ++i) {
        struct pass_desc q = {.w = p[i].w, .h = p[i].h, .has_depth = p[i].depth, .colours = p[i].colours != 0,
            .all_ldr = p[i].colours != 1, .swapchain = p[i].colours == 3};
        begin_pass_common(&d, CMD, &q);
        if (p[i].resumed) {
            end_pass_common(&d, CMD);
            q.resuming = 1;
            const float laid = value[0];
            value[0] = 9;
            begin_pass_common(&d, CMD, &q);
            assert(value[0] == 9); /* no update between the two halves */
            value[0] = laid;
        }
        struct cb_state *st = cb_get(&d, CMD, 0);
        st->has_pipe = 1;
        memset(&st->pipe, 0, sizeof(st->pipe));
        st->pipe.patched = !p[i].unpatched;
        st->pipe.dynamic_vp = 1;
        const float vw = p[i].vw ? (float)p[i].vw : (float)p[i].w, vh = p[i].vh ? (float)p[i].vh : (float)p[i].h;
        VkViewport vp = {(float)p[i].vx, (float)p[i].vy + vh, vw, -vh, 0, 1};
        jt_CmdSetViewport(CMD, 0, 1, &vp);
        st->pipe.depth_test = st->pipe.depth_write = 1;
        for (int k = 0; k < p[i].solid; ++k) jt_CmdDraw(CMD, 300, 1, 0, 0);
        st->pipe.depth_write = 0;
        for (int k = 0; k < p[i].other; ++k) jt_CmdDraw(CMD, 6, 1, 0, 0);
        took[i] = st->pass_eligible;
        shift[i][0] = value[0]; shift[i][1] = value[1]; guard[i] = value[2];
        end_pass_common(&d, CMD);
    }
    VkCommandBuffer cb = CMD;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1};
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS && jt_QueuePresentKHR(QUEUE, &pi) == VK_SUCCESS);
    ++frames;
}

static int active(void) { return (cfg.shm_buf.flags & JITTER_SHM_FLAG_ACTIVE) != 0; }
static uint32_t ledger_draws(void) { return cfg.shm_buf.slots[(frames - 1) % JITTER_SHM_RING].applied_draws; }
static int near(float a, float b) { float e = a - b; return e < 1e-6f && e > -1e-6f; }

/* The last frame moved pass i by the ledger's offset times (kx, ky) pixels of a
 * target of that size, measured in the pass's own viewport. */
static void moved(int i, float vw, float vh, float kx, float ky) {
    const struct jitter_shm_slot *s = &cfg.shm_buf.slots[(frames - 1) % JITTER_SHM_RING];
    const float x = shift[i][0] * vw / 2, y = shift[i][1] * -vh / 2; /* the viewport is flipped */
    assert(took[i] && active());
    if (!(near(x, (float)s->jx_q16 / 16.f * kx) && near(y, (float)s->jy_q16 / 16.f * ky))) {
        printf("pass %d: %f %f for %d %d\n", i, x, y, s->jx_q16, s->jy_q16);
        assert(0);
    }
}
static void stood(int i) { assert(!took[i] && !shift[i][0] && !shift[i][1]); }
#define RUN(times, ...) do { const struct pass p_[] = { __VA_ARGS__ }; \
    for (int t_ = 0; t_ < (times); ++t_) frame(p_, (int)(sizeof(p_) / sizeof(p_[0]))); } while (0)

/* A deferred game that lights its scene in 8-bit targets (ROBOBEAT). */
static void eight_bit_test(void) {
#define EIGHT_BIT {2,1,1280,720,300,0}, {2,0,1280,720,0,1}, {0,1,1024,1024,200,0}, {2,1,1280,720,0,40}, {2,0,640,360,0,1}, {3,0,1280,720,0,1}
    start(1280, 720);
    RUN(1, EIGHT_BIT);
    assert(!active()); /* the direction is not known yet */
    RUN(4, EIGHT_BIT);
    moved(0, 1280, 720, 1, 1); stood(1); stood(2); moved(3, 1280, 720, 1, 1); stood(4); stood(5);
    assert(ledger_draws() == 340 && (cfg.shm_buf.flags & JITTER_SHM_FLAG_WIDE) && !(cfg.shm_buf.flags & JITTER_SHM_FLAG_FLAT));
    assert(cfg.shm_buf.target_w == 1280 && cfg.shm_buf.target_h == 720);
    at_set(&cfg.classic, 1); /* the compositor's step back */
    RUN(4, EIGHT_BIT);
    for (int i = 0; i < 6; ++i) stood(i);
    assert(!active() && !(cfg.shm_buf.flags & JITTER_SHM_FLAG_WIDE));
}

/* vkd3d on a tiled GPU: the depth pass and more are drawn in resumed passes
 * (Thymesia). They show the scene and count as moved. */
static void resumed_test(void) {
#define RESUMED {0,1,856,480,300,0,.resumed=1}, {1,1,856,480,0,120}, {1,1,856,480,0,80,.resumed=1}, {0,1,1024,1024,200,0,.resumed=1}, {3,0,1280,720,0,1}
    start(1280, 720);
    RUN(70, RESUMED);
    assert(at_get(&d.scene_w) == 856 && at_get(&d.scene_h) == 480 && !at_get(&d.flat));
    moved(0, 856, 480, 856 / 1280.f, 480 / 720.f); moved(1, 856, 480, 856 / 1280.f, 480 / 720.f);
    moved(2, 856, 480, 856 / 1280.f, 480 / 720.f); stood(3); stood(4);
    assert(ledger_draws() == 500 && !(cfg.shm_buf.flags & JITTER_SHM_FLAG_FLAT));
}

/* An HDR game the classic rules take whole: nothing changes for it, and the
 * ledger does not call it wide. It only offers the orthographic step. */
static void hdr_test(void) {
#define HDR {0,1,1280,720,100,0}, {1,1,1280,720,300,20}, {1,0,1280,720,0,1}, {2,0,1280,720,0,30}, {3,0,1280,720,0,1}
    float before[2];
    start(1280, 720);
    at_set(&cfg.reach, 0);
    RUN(6, HDR);
    moved(0, 1280, 720, 1, 1); moved(1, 1280, 720, 1, 1); stood(2); stood(3); stood(4);
    const uint32_t flags = cfg.shm_buf.flags, draws = ledger_draws();
    memcpy(before, shift[1], sizeof(before));
    start(1280, 720);
    RUN(6, HDR);
    moved(0, 1280, 720, 1, 1); moved(1, 1280, 720, 1, 1); stood(2); stood(3); stood(4);
    assert(cfg.shm_buf.flags == (flags | JITTER_SHM_FLAG_ORTHO_OFFER) && ledger_draws() == draws && !memcmp(before, shift[1], sizeof(before)));
}

/* The scene at 70 % of the output (Forgive Me Father), and at twice its size.
 * In the output it moves by exactly what the ledger says. */
static void scaled_test(void) {
#define SCALED(w,h) {0,1,w,h,250,0}, {1,1,w,h,200,30}, {1,1,(w)/2,(h)/2,200,0}, {0,1,2048,2048,400,0}, {2,0,1280,720,0,20}, {3,0,1280,720,0,1}
    start(1280, 720);
    RUN(6, SCALED(896, 504));
    moved(0, 1280, 720, 1, 1); moved(1, 1280, 720, 1, 1); stood(2); stood(3); stood(4); stood(5);
    assert(at_get(&d.scene_w) == 896 && cfg.shm_buf.target_w == 1280 && (cfg.shm_buf.flags & JITTER_SHM_FLAG_WIDE));
    start(1280, 720);
    RUN(6, SCALED(2560, 1440));
    moved(1, 1280, 720, 1, 1); stood(2); stood(3);
    /* A mirror at half the size draws more than the scene does. */
    start(1280, 720);
    RUN(12, {1,1,1280,720,150,0}, {1,1,640,360,400,0});
    moved(0, 1280, 720, 1, 1); stood(1);
}

/* A dynamic resolution moves in small steps, and a new size counts at once. */
static void dynamic_test(void) {
    start(1280, 720);
    RUN(4, {1,1,1280,720,100,0});
    for (uint32_t w = 1280; w >= 800; w -= 32) {
        RUN(1, {1,1,w,w * 720 / 1280,100,0});
        moved(0, 1280, 720, 1, 1);
    }
    /* Another scene size altogether has to stay for a while. */
    RUN(7, {1,1,448,252,100,0});
    assert(!active());
    RUN(2, {1,1,448,252,100,0});
    moved(0, 1280, 720, 1, 1);
}

/* A view inside a full-size target: 75 % for a render scale, bars above and
 * below, and the two halves of a split screen. */
static void view_test(void) {
    start(1280, 720);
    RUN(4, {1,1,1280,720,100,0, 0,0,960,540});
    moved(0, 960, 540, .75f, .75f); /* and the game enlarges it to the output */
    start(1280, 720);
    RUN(4, {1,1,1280,720,100,0, 0,88,1280,544});
    moved(0, 1280, 544, 1, 1);
    start(1280, 720);
    RUN(4, {1,1,1280,720,100,0, 0,0,640,720}, {1,1,1280,720,100,0, 640,0,640,720});
    moved(0, 640, 720, 1, 1); moved(1, 640, 720, 1, 1);
    /* Bars in a scene at 75 %, which the game enlarges to the output. */
    start(1280, 720);
    RUN(4, {1,1,960,540,100,0, 0,66,960,408});
    moved(0, 960, 408, .75f, .75f);
    /* A 3D preview on a page: its own pixels are the output's. */
    start(1280, 720);
    RUN(4, {1,1,1280,720,100,0, 800,60,400,600});
    moved(0, 400, 600, 1, 1);
    /* Neither an icon nor a viewport that was never set says where the scene is. */
    start(1280, 720);
    RUN(4, {1,1,1280,720,100,0}, {1,1,1280,720,300,0, 0,0,1,1}, {1,1,1280,720,200,0, 40,40,200,200});
    assert(at_get(&d.view_w) == 1280 && at_get(&d.view_h) == 720);
    moved(0, 1280, 720, 1, 1);
    RUN(4, {1,1,1280,720,300,0, 0,0,1,1});
    assert(at_get(&d.view_w) == 1280);
    /* The same bars as a target of its own size. */
    start(1280, 720);
    RUN(4, {1,1,1280,544,100,0});
    moved(0, 1280, 544, 1, 1);
}

/* Native Vulkan and OpenGL games draw into the swapchain. A page without
 * depth over the scene stays where it is. */
static void swapchain_test(void) {
    start(1280, 720);
    RUN(4, {3,1,1280,720,80,20}, {3,0,1280,720,0,12});
    moved(0, 1280, 720, 1, 1); stood(1);
    assert(cfg.shm_buf.flags & JITTER_SHM_FLAG_WIDE);
}

/* No depth buffer anywhere: the ledger says that the picture has to prove it.
 * One solid draw and the depth rule is back. */
static void flat_test(void) {
    start(1280, 720);
    RUN(59, {2,0,1280,720,0,90}, {2,0,320,180,0,1}, {3,0,1280,720,0,1});
    assert(!active() && !at_get(&d.flat));
    RUN(3, {2,0,1280,720,0,90}, {2,0,320,180,0,1}, {3,0,1280,720,0,1});
    moved(0, 1280, 720, 1, 1); stood(1); moved(2, 1280, 720, 1, 1);
    assert((cfg.shm_buf.flags & JITTER_SHM_FLAG_FLAT) && (cfg.shm_buf.flags & JITTER_SHM_FLAG_WIDE));
    RUN(3, {1,1,1280,720,100,0}, {2,0,1280,720,0,90});
    moved(0, 1280, 720, 1, 1); stood(1);
    assert(!(cfg.shm_buf.flags & JITTER_SHM_FLAG_FLAT));
    /* Its flat pages are pages from now on. */
    RUN(200, {2,0,1280,720,0,90}, {3,0,1280,720,0,1});
    stood(0); stood(1);
    assert(!at_get(&d.flat) && !active());
}

/* Shadow maps, cube faces and thumbnails are not the scene, whatever they draw. */
static void not_a_scene_test(void) {
    start(1280, 720);
    RUN(80, {0,1,2048,2048,500,0}, {0,1,4096,2048,500,0}, {1,1,256,256,50,0}, {1,1,320,180,50,0}, {2,0,1280,720,0,3});
    for (int i = 0; i < 4; ++i) stood(i);
    const uint32_t yes[][2] = {{1280,720},{1920,1080},{1920,1088},{960,540},{854,480},{640,360},{1280,544},{960,720},{640,720},{2560,1440}};
    const uint32_t no[][2] = {{1024,1024},{720,720},{2048,1024},{160,90},{400,225},{1280,300},{1280,1024},{6000,3375}};
    for (unsigned i = 0; i < sizeof(yes) / sizeof(yes[0]); ++i) assert(picture_size(yes[i][0], yes[i][1], 1280, 720));
    for (unsigned i = 0; i < sizeof(no) / sizeof(no[0]); ++i) assert(!picture_size(no[i][0], no[i][1], 1280, 720));
}

/* OpenGL draws a texture one way up and the window the other. The direction
 * in the ledger must not change from frame to frame. The classic rules take the
 * last one seen, as they always did. */
static void both_ways_test(int reach) {
    start(1280, 720);
    at_set(&cfg.reach, reach);
    RUN(4, {1,1,1280,720,100,0});
    const uint32_t flags = cfg.shm_buf.flags;
    for (int t = 0; t < 8; ++t) {
        VkViewport up = {0, 0, 1280, 720, 0, 1};
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        assert(jt_BeginCommandBuffer(CMD, &bi) == VK_SUCCESS);
        for (int i = 0; i < 2; ++i) {
            struct pass_desc q = {.w = 1280, .h = 720, .has_depth = 1, .colours = 1};
            begin_pass_common(&d, CMD, &q);
            struct cb_state *st = cb_get(&d, CMD, 0);
            st->has_pipe = st->pipe.patched = st->pipe.dynamic_vp = st->pipe.depth_test = st->pipe.depth_write = 1;
            VkViewport down = {0, 720, 1280, -720, 0, 1};
            jt_CmdSetViewport(CMD, 0, 1, i ? &up : &down);
            jt_CmdDraw(CMD, 300, 1, 0, 0);
            end_pass_common(&d, CMD);
        }
        VkCommandBuffer cb = CMD;
        VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
        VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1};
        assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS && jt_QueuePresentKHR(QUEUE, &pi) == VK_SUCCESS);
        if (reach || t > 1) assert(active() && cfg.shm_buf.flags == (reach ? flags : flags ^ JITTER_SHM_FLAG_FLIP_Y));
    }
}

/* The compositor's step to an orthographic camera: vertices with w == 1 move in
 * the scene's depth passes, in a game that draws solid geometry. */
static void ortho_test(void) {
    /* Offered to any solid scene under the wide rules, also one that the classic rules accept. */
    start(1280, 720);
    RUN(4, {1,1,1280,720,100,20});
    assert((cfg.shm_buf.flags & JITTER_SHM_FLAG_ORTHO_OFFER) && !(cfg.shm_buf.flags & JITTER_SHM_FLAG_WIDE));
    at_set(&cfg.classic, 1);
    RUN(4, {1,1,1280,720,100,20});
    assert(active() && !(cfg.shm_buf.flags & JITTER_SHM_FLAG_ORTHO_OFFER));
    start(1280, 720);
    RUN(4, {1,1,1280,720,0,120});
    assert(active() && !(cfg.shm_buf.flags & JITTER_SHM_FLAG_ORTHO_OFFER));
    start(1280, 720);
    at_set(&cfg.ortho, 1);
    RUN(4, {2,1,1280,720,100,20}, {2,0,1280,720,0,9});
    moved(0, 1280, 720, 1, 1); stood(1);
    assert(guard[0] == 2 && guard[1] == 1 && (cfg.shm_buf.flags & JITTER_SHM_FLAG_ORTHO));
    assert(!(cfg.shm_buf.flags & JITTER_SHM_FLAG_ORTHO_OFFER));
    start(1280, 720);
    at_set(&cfg.ortho, 1);
    RUN(4, {2,1,1280,720,0,120});
    assert(took[0] && guard[0] == 1 && !(cfg.shm_buf.flags & JITTER_SHM_FLAG_ORTHO)); /* sprites */
    at_set(&cfg.ortho, 0);
}

int main(void) {
    ortho_test();
    eight_bit_test();
    resumed_test();
    hdr_test();
    scaled_test();
    dynamic_test();
    view_test();
    swapchain_test();
    flat_test();
    not_a_scene_test();
    both_ways_test(1);
    both_ways_test(0);
    map_free_ptrs(&d.cbs);
    puts("Jitter reach checks passed");
    return 0;
}
