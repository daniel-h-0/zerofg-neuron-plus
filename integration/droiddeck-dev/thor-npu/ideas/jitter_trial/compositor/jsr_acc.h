/* The temporal resolve: one recursive, jitter-aware picture at the output size.
 *
 * Every frame is registered against the accumulated picture, which is
 * anti-aliased and does not drift, and then adds its samples where its jitter
 * put them. It needs only the frame and its label, not an unbroken phase cycle,
 * so a dropped frame costs nothing and any jitter sequence would do. Where the
 * motion does not explain a pixel the pixel falls back to ZeroSR's spatial
 * answer for this frame alone. There is no whole-screen motion gate.
 *
 * All passes are fragment passes over one descriptor and push-constant layout:
 *   pyr x4 -> coarse -> fine -> tally -> phase -> smooth -> dense -> box -> accumulate -> sharpen
 * `phase` finds out which phase the picture really shows: the label may be ahead of it.
 * A repeated present only runs the last. Included by jitter_sr_hook.h only. */
#include "jsr_acc_pyr_frag.h"
#include "jsr_acc_coarse_frag.h"
#include "jsr_acc_fine_frag.h"
#include "jsr_acc_tally_frag.h"
#include "jsr_acc_phase_frag.h"
#include "jsr_acc_smooth_frag.h"
#include "jsr_acc_dense_frag.h"
#include "jsr_acc_box_frag.h"
#include "jsr_acc_frag.h"
#include "jsr_acc_cell_frag.h"
#include "jsr_acc_sharp_frag.h"

enum { ACC_PYR, ACC_COARSE, ACC_FINE, ACC_TALLY, ACC_PHASE, ACC_SMOOTH, ACC_DENSE, ACC_BOX, ACC_MAIN, ACC_SHARP, ACC_PASSES };
enum { ACC_LEVELS = 4, ACC_TAPS = 7 };

struct pc_acc { float ndc[4], size[4], jit[4], st[4], cfg[4], er[3][4]; };
_Static_assert(sizeof(struct pc_acc) <= 128, "every device takes 128 bytes of push constants");

static struct {
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl, cell_pl;
    VkRenderPass rp_rg, rp_rgba, rp_fine, rp_box;
    VkPipeline pipe[ACC_PASSES], cell_pipe;
    int state;                    /* 1 ready, -1 unavailable */
} g_acc_prog;

static struct jsr_acc_state {
    struct jsr_img lvl[ACC_LEVELS], coarse, fine, raw, votes, all, phase[2], tile[2], dense, lo[2], hi[2], hist[2];
    VkFramebuffer lvl_fb[ACC_LEVELS], coarse_fb, fine_fb, tally_fb, phase_fb[2], tile_fb[2], dense_fb, box_fb[2], hist_fb[2];
    VkDescriptorPool pool;
    /* [b] is the bank that holds the previous frame, [head] the source slot. */
    VkDescriptorSet pyr0[2][JSR_HIST_N], pyr[ACC_LEVELS], coarse_ds[2], fine_ds[2], tally_ds[2], phase_ds[2], smooth_ds[2], dense_ds[2];
    VkDescriptorSet box_ds[2][JSR_HIST_N], main_ds[2][JSR_HIST_N], sharp_ds[2];
    int iw, ih, ow, oh, state;
    struct jsr_acc_cursor c;
} g_acc;

static void jsr_acc_invalidate(void) { g_acc.c.valid = g_acc.c.warm = 0; }

static void jsr_acc_release(void) {
    struct jsr_acc_state *t = &g_acc;
    if (t->pool) g_vk.DestroyDescriptorPool(g_dev, t->pool, NULL);
    VkFramebuffer fb[] = {t->lvl_fb[0], t->lvl_fb[1], t->lvl_fb[2], t->lvl_fb[3], t->coarse_fb, t->fine_fb, t->tally_fb, t->phase_fb[0], t->phase_fb[1],
        t->tile_fb[0], t->tile_fb[1], t->dense_fb, t->box_fb[0], t->box_fb[1], t->hist_fb[0], t->hist_fb[1]};
    for (size_t i = 0; i < sizeof(fb) / sizeof(fb[0]); ++i) if (fb[i]) g_vk.DestroyFramebuffer(g_dev, fb[i], NULL);
    for (int i = 0; i < ACC_LEVELS; ++i) jsr_img_destroy(&t->lvl[i]);
    jsr_img_destroy(&t->coarse); jsr_img_destroy(&t->fine); jsr_img_destroy(&t->raw); jsr_img_destroy(&t->votes); jsr_img_destroy(&t->all); jsr_img_destroy(&t->dense);
    for (int b = 0; b < 2; ++b) {
        jsr_img_destroy(&t->phase[b]); jsr_img_destroy(&t->tile[b]); jsr_img_destroy(&t->lo[b]);
        jsr_img_destroy(&t->hi[b]);   jsr_img_destroy(&t->hist[b]);
    }
    *t = (struct jsr_acc_state){0};
    g_jsr_previous.acc = t->c;    /* a discarded recording must not bring back cursors of destroyed images */
}

static void jsr_acc_destroy(void) {
    for (int i = 0; i < ACC_PASSES; ++i) if (g_acc_prog.pipe[i]) g_vk.DestroyPipeline(g_dev, g_acc_prog.pipe[i], NULL);
    if (g_acc_prog.cell_pipe) g_vk.DestroyPipeline(g_dev, g_acc_prog.cell_pipe, NULL);
    if (g_acc_prog.pl) g_vk.DestroyPipelineLayout(g_dev, g_acc_prog.pl, NULL);
    if (g_acc_prog.cell_pl) g_vk.DestroyPipelineLayout(g_dev, g_acc_prog.cell_pl, NULL);
    if (g_acc_prog.dsl) g_vk.DestroyDescriptorSetLayout(g_dev, g_acc_prog.dsl, NULL);
    if (g_acc_prog.rp_rg) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_rg, NULL);
    if (g_acc_prog.rp_rgba) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_rgba, NULL);
    if (g_acc_prog.rp_fine) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_fine, NULL);
    if (g_acc_prog.rp_box) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_box, NULL);
    memset(&g_acc_prog, 0, sizeof(g_acc_prog));
}

static int jsr_acc_program_ensure(void) {
    if (g_acc_prog.state) return g_acc_prog.state > 0;
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    VkShaderModule vert = VK_NULL_HANDLE;
    if (!jsr_format_supports(VK_FORMAT_R16G16_SFLOAT, need) ||
        !jsr_format_supports(VK_FORMAT_R16G16B16A16_SFLOAT, need)) goto fail;
    VkDescriptorSetLayoutBinding b[ACC_TAPS];
    for (uint32_t i = 0; i < ACC_TAPS; ++i)
        b[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = ACC_TAPS, .pBindings = b};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &g_acc_prog.dsl) != VK_SUCCESS) goto fail;
    VkPushConstantRange pc = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .size = sizeof(struct pc_acc)};
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &g_acc_prog.dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &g_acc_prog.pl) != VK_SUCCESS) goto fail;
    if (!jsr_color_pass(VK_FORMAT_R16G16_SFLOAT, 1, &g_acc_prog.rp_rg) ||
        !jsr_color_pass(VK_FORMAT_R16G16B16A16_SFLOAT, 1, &g_acc_prog.rp_rgba) ||
        !jsr_color_pass(VK_FORMAT_R16G16B16A16_SFLOAT, 2, &g_acc_prog.rp_fine) ||
        !jsr_color_pass(VK_FORMAT_R8G8B8A8_UNORM, 2, &g_acc_prog.rp_box)) goto fail;
    vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) goto fail;
#define ACC_PIPE(k, code, pass, name) \
    if (!(g_acc_prog.pipe[k] = post_pipeline_for_renderpass(vert, code, sizeof(code), pass, name, g_acc_prog.pl))) goto fail
    ACC_PIPE(ACC_PYR, jsr_acc_pyr_code, g_acc_prog.rp_rg, "zero_acc_pyr");
    ACC_PIPE(ACC_COARSE, jsr_acc_coarse_code, g_acc_prog.rp_rgba, "zero_acc_coarse");
    ACC_PIPE(ACC_PHASE, jsr_acc_phase_code, g_acc_prog.rp_rgba, "zero_acc_phase");
    ACC_PIPE(ACC_SMOOTH, jsr_acc_smooth_code, g_acc_prog.rp_rgba, "zero_acc_smooth");
    ACC_PIPE(ACC_DENSE, jsr_acc_dense_code, g_acc_prog.rp_rgba, "zero_acc_dense");
    ACC_PIPE(ACC_MAIN, jsr_acc_code, g_acc_prog.rp_rgba, "zero_acc");
    ACC_PIPE(ACC_SHARP, jsr_acc_sharp_code, g_rp, "zero_acc_sharp");
#undef ACC_PIPE
    g_acc_prog.pipe[ACC_BOX] = jsr_mrt_pipeline(vert, jsr_acc_box_code, sizeof(jsr_acc_box_code),
                                                g_acc_prog.rp_box, g_acc_prog.pl, "zero_acc_box");
    g_acc_prog.pipe[ACC_FINE] = jsr_mrt_pipeline(vert, jsr_acc_fine_code, sizeof(jsr_acc_fine_code),
                                                 g_acc_prog.rp_fine, g_acc_prog.pl, "zero_acc_fine");
    g_acc_prog.pipe[ACC_TALLY] = jsr_mrt_pipeline(vert, jsr_acc_tally_code, sizeof(jsr_acc_tally_code),
                                                  g_acc_prog.rp_fine, g_acc_prog.pl, "zero_acc_tally");
    if (!g_acc_prog.pipe[ACC_BOX] || !g_acc_prog.pipe[ACC_FINE] || !g_acc_prog.pipe[ACC_TALLY]) goto fail;
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    g_acc_prog.state = 1;
    return 1;
fail:
    if (vert) g_vk.DestroyShaderModule(g_dev, vert, NULL);
    jsr_acc_destroy();
    g_acc_prog.state = -1;
    droiddeck_log("effects", "ZeroSR accumulator unavailable, keeping the four-phase resolve");
    return 0;
}

/* The NPU's direct R8 answer sits in a texel buffer in a second set (jsr_r8.h). */
static int jsr_acc_cells_ensure(VkDescriptorSetLayout cells) {
    if (g_acc_prog.cell_pipe) return 1;
    if (!g_acc_prog.cell_pl) {
        VkDescriptorSetLayout sets[2] = {g_acc_prog.dsl, cells};
        VkPushConstantRange pc = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .size = sizeof(struct pc_acc)};
        VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 2, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
        if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &g_acc_prog.cell_pl) != VK_SUCCESS) return 0;
    }
    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) return 0;
    g_acc_prog.cell_pipe = post_pipeline_for_renderpass(vert, jsr_acc_cell_code, sizeof(jsr_acc_cell_code),
                                                        g_acc_prog.rp_rgba, "zero_acc_cell", g_acc_prog.cell_pl);
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    return g_acc_prog.cell_pipe != VK_NULL_HANDLE;
}

static int jsr_acc_target(struct jsr_img *im, int w, int h, VkFormat f) {
    return jsr_img_create(im, w, h, f, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) == 0;
}
static int jsr_acc_fb(VkFramebuffer *fb, VkRenderPass rp, const struct jsr_img *a, const struct jsr_img *b) {
    VkImageView v[2] = {a->view, b ? b->view : VK_NULL_HANDLE};
    VkFramebufferCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp,
        .attachmentCount = b ? 2 : 1, .pAttachments = v, .width = (uint32_t)a->w, .height = (uint32_t)a->h, .layers = 1};
    return g_vk.CreateFramebuffer(g_dev, &fi, NULL, fb) == VK_SUCCESS;
}
static int jsr_acc_set(VkDescriptorSet *ds, int n, const struct jsr_img *const *taps) {
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = g_acc.pool, .descriptorSetCount = 1, .pSetLayouts = &g_acc_prog.dsl};
    if (g_vk.AllocateDescriptorSets(g_dev, &ai, ds) != VK_SUCCESS) return 0;
    VkDescriptorImageInfo ii[ACC_TAPS];
    for (int i = 0; i < ACC_TAPS; ++i)   /* spare bindings repeat the first */
        ii[i] = (VkDescriptorImageInfo){g_sampler, taps[i < n ? i : 0]->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = *ds,
        .descriptorCount = ACC_TAPS, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = ii};
    g_vk.UpdateDescriptorSets(g_dev, 1, &w, 0, NULL);
    return 1;
}

static int jsr_acc_ensure(int iw, int ih, int ow, int oh) {
    struct jsr_acc_state *t = &g_acc;
    if (t->state && t->iw == iw && t->ih == ih && t->ow == ow && t->oh == oh) return t->state > 0;
    if (t->state) {
        if (vkp_completion_unknown() || !vkp_framegen_wait_idle()) return 0;
        jsr_acc_release();
    }
    if (!jsr_acc_program_ensure()) goto fail;
    t->iw = iw; t->ih = ih; t->ow = ow; t->oh = oh;
    const VkFormat rg = VK_FORMAT_R16G16_SFLOAT, f4 = VK_FORMAT_R16G16B16A16_SFLOAT, u4 = VK_FORMAT_R8G8B8A8_UNORM;
    const int hw = (iw + 1) / 2, hh = (ih + 1) / 2, tw = (hw + 7) / 8, th = (hh + 7) / 8;
    for (int i = 0, w = hw, h = hh; i < ACC_LEVELS; ++i, w = w > 1 ? w / 2 : 1, h = h > 1 ? h / 2 : 1)
        if (!jsr_acc_target(&t->lvl[i], w, h, rg) || !jsr_acc_fb(&t->lvl_fb[i], g_acc_prog.rp_rg, &t->lvl[i], NULL)) goto fail;
    if (!jsr_acc_target(&t->coarse, tw, th, f4) || !jsr_acc_fb(&t->coarse_fb, g_acc_prog.rp_rgba, &t->coarse, NULL) ||
        !jsr_acc_target(&t->fine, tw, th, f4) || !jsr_acc_target(&t->raw, tw, th, f4) ||
        !jsr_acc_fb(&t->fine_fb, g_acc_prog.rp_fine, &t->fine, &t->raw) ||
        !jsr_acc_target(&t->votes, 16, 9, f4) || !jsr_acc_target(&t->all, 16, 9, f4) ||
        !jsr_acc_fb(&t->tally_fb, g_acc_prog.rp_fine, &t->votes, &t->all) ||
        !jsr_acc_target(&t->dense, hw, hh, f4) || !jsr_acc_fb(&t->dense_fb, g_acc_prog.rp_rgba, &t->dense, NULL)) goto fail;
    for (int b = 0; b < 2; ++b)
        if (jsr_img_create(&t->phase[b], 5, 1, f4, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0 || !jsr_acc_fb(&t->phase_fb[b], g_acc_prog.rp_rgba, &t->phase[b], NULL) ||
            !jsr_acc_target(&t->tile[b], tw, th, f4) || !jsr_acc_fb(&t->tile_fb[b], g_acc_prog.rp_rgba, &t->tile[b], NULL) ||
            !jsr_acc_target(&t->lo[b], iw, ih, u4) || !jsr_acc_target(&t->hi[b], iw, ih, u4) ||
            !jsr_acc_fb(&t->box_fb[b], g_acc_prog.rp_box, &t->lo[b], &t->hi[b]) ||
            !jsr_acc_target(&t->hist[b], ow, oh, f4) || !jsr_acc_fb(&t->hist_fb[b], g_acc_prog.rp_rgba, &t->hist[b], NULL)) goto fail;

    const uint32_t sets = (uint32_t)g_jsr_slots * 6u + (ACC_LEVELS - 1) + 14u;
    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * ACC_TAPS};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = sets, .poolSizeCount = 1, .pPoolSizes = &ps};
    if (g_vk.CreateDescriptorPool(g_dev, &pi, NULL, &t->pool) != VK_SUCCESS) goto fail;
#define ACC_SET(ds, ...) do { const struct jsr_img *const taps[] = {__VA_ARGS__}; \
        if (!jsr_acc_set(ds, (int)(sizeof(taps) / sizeof(taps[0])), taps)) goto fail; } while (0)
    for (int i = 1; i < ACC_LEVELS; ++i) ACC_SET(&t->pyr[i], &t->lvl[i - 1]);
    for (int b = 0; b < 2; ++b) {
        ACC_SET(&t->coarse_ds[b], &t->lvl[1], &t->lvl[2], &t->lvl[3], &t->tile[b], &t->phase[b]);
        ACC_SET(&t->fine_ds[b], &t->lvl[0], &t->lvl[1], &t->coarse, &t->tile[b], &t->phase[b]);
        ACC_SET(&t->tally_ds[b], &t->raw, &t->tile[b], &t->phase[b]);
        ACC_SET(&t->phase_ds[b], &t->votes, &t->all, &t->phase[b]);
        ACC_SET(&t->smooth_ds[b], &t->fine, &t->tile[b], &t->phase[b], &t->phase[!b]);
        ACC_SET(&t->dense_ds[b], &t->lvl[0], &t->lvl[1], &t->tile[!b], &t->phase[!b], &t->lo[b]);
        ACC_SET(&t->sharp_ds[b], &t->hist[b]);
        for (int head = 0; head < g_jsr_slots; ++head) {
            const struct jsr_img *cur = &g_jsr_hist[head], *prev = &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 1)];
            ACC_SET(&t->pyr0[b][head], cur, &t->hist[b]);
            ACC_SET(&t->box_ds[b][head], cur, prev, &t->lo[b], &t->hi[b], &t->dense, &t->phase[!b]);
            ACC_SET(&t->main_ds[b][head], cur, &t->hist[b], &t->dense, &t->lo[!b], &t->hi[!b], &g_res_img, &t->phase[!b]);
        }
    }
#undef ACC_SET
    t->state = 1;
    droiddeck_log("effects", "ZeroSR accumulator ready %dx%d -> %dx%d", iw, ih, ow, oh);
    return 1;
fail:
    jsr_acc_release();
    t->iw = iw; t->ih = ih; t->ow = ow; t->oh = oh;
    t->state = -1;
    droiddeck_log("effects", "ZeroSR accumulator unavailable at %dx%d -> %dx%d", iw, ih, ow, oh);
    return 0;
}

static void jsr_acc_begin(VkCommandBuffer cmd, VkRenderPass rp, VkFramebuffer fb, int w, int h) {
    VkViewport vp = {0, 0, (float)w, (float)h, 0, 1};
    VkRect2D sc = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
    g_vk.CmdSetViewport(cmd, 0, 1, &vp);
    g_vk.CmdSetScissor(cmd, 0, 1, &sc);
    const VkClearValue clear = {0};
    VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb,
        .renderArea = sc, .clearValueCount = 1, .pClearValues = &clear};
    g_vk.CmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
}
static void jsr_acc_push(VkCommandBuffer cmd, VkPipelineLayout pl, const struct pc_acc *pc) {
    g_vk.CmdPushConstants(cmd, pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*pc), pc);
}
static void jsr_acc_pass(VkCommandBuffer cmd, int k, VkRenderPass rp, VkFramebuffer fb, int w, int h,
                         VkDescriptorSet ds, const struct pc_acc *pc) {
    jsr_acc_begin(cmd, rp, fb, w, h);
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_acc_prog.pipe[k]);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_acc_prog.pl, 0, 1, &ds, 0, NULL);
    jsr_acc_push(cmd, g_acc_prog.pl, pc);
    g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);
}

/* er[k - 1]: how far the labels of slot h (xy) and of the last one (zw) would be off if
 * their pictures were k phases on. */
static void jsr_acc_errors(int h, int last, float er[3][4]) {
    for (int k = 1; k < 4; ++k) for (int z = 0; z < 2; ++z) {
        const struct jsr_acc_label *l = &g_acc_label[z ? last : h];
        const int8_t *a = jsr_phase_step(l->pattern, l->pid), *b = jsr_phase_step(l->pattern, l->pid + (uint32_t)k);
        er[k - 1][2 * z] = g_jsr_cfg.sign * (float)(a[0] - b[0]) / 16.0f;
        er[k - 1][2 * z + 1] = g_jsr_cfg.sign * (l->yflip ? -1.0f : 1.0f) * (float)(a[1] - b[1]) / 16.0f;
    }
}

/* Source slot `head` into dst. `cells` is the NPU's answer when it is read in place. */
static void jsr_acc_run(VkCommandBuffer cmd, int head, struct fx_target *dst, int gside, VkDescriptorSet cells) {
    struct jsr_acc_state *t = &g_acc;
    const int shown = t->c.valid && t->c.head == head;   /* this frame is already in the history */
    struct pc_acc pc = {.size = {(float)t->iw, (float)t->ih, (float)t->ow, (float)t->oh},
                        .cfg = {(float)g_jsr_cfg.mode, g_jsr_cfg.sharp}};
    SET_NDC(pc);
    if (!shown) {
        const int b = t->c.bank, w = !b, last = jsr_history_slot(g_jsr_slots, head, 1);
        const int valid = t->c.valid && t->c.head == last;
        if (!t->c.ready) {
            /* First use: whatever a pass may bind before it is written. */
            struct jsr_img *im[] = {&t->votes, &t->all, &t->phase[0], &t->phase[1], &t->tile[0], &t->tile[1], &t->dense, &t->lo[0], &t->lo[1], &t->hi[0], &t->hi[1],
                                    &t->hist[0], &t->hist[1]};
            for (size_t i = 0; i < sizeof(im) / sizeof(im[0]); ++i)
                barrier(cmd, im[i]->img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            t->c.ready = 1;
        }
        pc.jit[0] = g_jsr_cfg.sign * g_jsr_jx[head]; pc.jit[1] = g_jsr_cfg.sign * g_jsr_jy[head];
        pc.jit[2] = g_jsr_cfg.sign * g_jsr_jx[last]; pc.jit[3] = g_jsr_cfg.sign * g_jsr_jy[last];
        pc.st[0] = (float)valid;
        const int turn = g_acc_label[head].rotation;
        jsr_acc_errors(head, last, pc.er);
        if (valid) {
            for (int i = 0; i < ACC_LEVELS; ++i) {
                pc.st[3] = (float)i;
                jsr_acc_pass(cmd, ACC_PYR, g_acc_prog.rp_rg, t->lvl_fb[i], t->lvl[i].w, t->lvl[i].h, i ? t->pyr[i] : t->pyr0[b][head], &pc);
            }
            pc.st[3] = (float)t->c.warm;                 /* last frame's motion is known */
            pc.st[1] = t->c.voted ? (float)((t->c.turn - turn) & 3) : 8.0f;
            jsr_acc_pass(cmd, ACC_COARSE, g_acc_prog.rp_rgba, t->coarse_fb, t->coarse.w, t->coarse.h, t->coarse_ds[b], &pc);
            jsr_acc_pass(cmd, ACC_FINE, g_acc_prog.rp_fine, t->fine_fb, t->fine.w, t->fine.h, t->fine_ds[b], &pc);
            jsr_acc_pass(cmd, ACC_TALLY, g_acc_prog.rp_fine, t->tally_fb, 16, 9, t->tally_ds[b], &pc);
        }
        pc.st[1] = t->c.voted ? (float)((t->c.turn - turn) & 3) : 8.0f;
        jsr_acc_pass(cmd, ACC_PHASE, g_acc_prog.rp_rgba, t->phase_fb[w], 5, 1, t->phase_ds[b], &pc);
        t->c.voted = 1; t->c.turn = turn;
        if (valid) {
            jsr_acc_pass(cmd, ACC_SMOOTH, g_acc_prog.rp_rgba, t->tile_fb[w], t->tile[w].w, t->tile[w].h, t->smooth_ds[b], &pc);
            jsr_acc_pass(cmd, ACC_DENSE, g_acc_prog.rp_rgba, t->dense_fb, t->dense.w, t->dense.h, t->dense_ds[b], &pc);
        }
        jsr_acc_pass(cmd, ACC_BOX, g_acc_prog.rp_box, t->box_fb[w], t->iw, t->ih, t->box_ds[b][head], &pc);

        pc.st[1] = (float)gside;
        pc.st[2] = g_jsr_cfg.grid_str;
        const VkPipelineLayout pl = cells ? g_acc_prog.cell_pl : g_acc_prog.pl;
        const VkDescriptorSet ds[2] = {t->main_ds[b][head], cells};
        jsr_acc_begin(cmd, g_acc_prog.rp_rgba, t->hist_fb[w], t->ow, t->oh);
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, cells ? g_acc_prog.cell_pipe : g_acc_prog.pipe[ACC_MAIN]);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, cells ? 2 : 1, ds, 0, NULL);
        jsr_acc_push(cmd, pl, &pc);
        if (g_async_draw) {
            /* Exactly one of the two has an instance: with the NPU's answer, or without. */
            g_async.draw(cmd, g_async_draw, 0, 1, sizeof(VkDrawIndirectCommand));
            pc.st[1] = 0.0f;
            jsr_acc_push(cmd, pl, &pc);
            g_async.draw(cmd, g_async_draw, sizeof(VkDrawIndirectCommand), 1, sizeof(VkDrawIndirectCommand));
        } else g_vk.CmdDraw(cmd, 4, 1, 0, 0);
        g_vk.CmdEndRenderPass(cmd);
        t->c.bank = w;
        t->c.head = head;
        t->c.warm = valid;
        t->c.valid = 1;
    }
    jsr_acc_pass(cmd, ACC_SHARP, g_rp, dst->fb, t->ow, t->oh, t->sharp_ds[t->c.bank], &pc);
}
