/* ZeroSR's spatial part: scene in, output size out, any ratio, one sharpness slider. Uses effects_chain.c's helpers, and is
 * included by it or by jitter_sr_hook.h, whose accumulator reads the same cells (jsr_acc.h).
 *
 * Pass 1 reads a 4 x 4 patch and four outer samples. It predicts four signed
 * samples on the half-pixel lattice, packed as RGBA8. Pass 2 interpolates
 * them at the exact output centre, sharing boundary samples across patches.
 * The CPU folds ratio and slider terms on resize or settings change. */
#pragma once
#include "zsr_weights.h"            /* kZsrWeights[6][ZSR_VEC4S * 4]: written by export.py */
#include "zsr_cells_frag.h"
#include "zsr_out_frag.h"
#include "zsr_missed_frag.h"

/* 44 features in groups of four, two 16-channel transforms and a
 * four-knot projection. Match the layout in zsr_cells.frag. */
enum { ZSR_GROUPS = 11 };
_Static_assert(sizeof(kZsrWeights) / sizeof(kZsrWeights[0]) == 6, "Expected six GPU coefficient tables");
_Static_assert(ZSR_VEC4S == 485, "Wrong GPU weights for zsr_cells.frag");
_Static_assert(ZSR_VEC4S * 16 <= 16384, "GPU model exceeds minimum uniform buffer range");
enum { ZSR_SOURCES = 12, ZSR_SLOTS = 16, ZSR_SLOT_BYTES = (ZSR_VEC4S * 16 + 255) & ~255 };
struct zsr_pc { float ndc[4], size[4], out_size[4], shift[2]; };
static struct {
    VkRenderPass rp;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkDescriptorPool pool;
    VkDescriptorSet ds, src[ZSR_SOURCES];
    VkImageView src_view[ZSR_SOURCES];
    VkBuffer buf;
    VkDeviceMemory mem;
    char *map;
    VkPipeline cells, out, missed;
    int tried_missed;
    int slot, w, h, ow, oh, pct;
    float strength;
    struct fx_target feat[FX_CONTEXTS];
} g_zsr;

static void zsr_targets_destroy(void) { for (int i = 0; i < FX_CONTEXTS; i++) target_destroy(&g_zsr.feat[i]); }

static void zsr_destroy(void) {
    zsr_targets_destroy();
    if (g_zsr.cells) g_vk.DestroyPipeline(g_dev, g_zsr.cells, NULL);
    if (g_zsr.missed) g_vk.DestroyPipeline(g_dev, g_zsr.missed, NULL);
    if (g_zsr.out) g_vk.DestroyPipeline(g_dev, g_zsr.out, NULL);
    if (g_zsr.pool) g_vk.DestroyDescriptorPool(g_dev, g_zsr.pool, NULL);
    if (g_zsr.buf) g_vk.DestroyBuffer(g_dev, g_zsr.buf, NULL);
    if (g_zsr.mem) g_vk.FreeMemory(g_dev, g_zsr.mem, NULL);
    if (g_zsr.pl) g_vk.DestroyPipelineLayout(g_dev, g_zsr.pl, NULL);
    if (g_zsr.dsl) g_vk.DestroyDescriptorSetLayout(g_dev, g_zsr.dsl, NULL);
    if (g_zsr.rp) g_vk.DestroyRenderPass(g_dev, g_zsr.rp, NULL);
    memset(&g_zsr, 0, sizeof(g_zsr));
}

/* The NPU sends the finished knots. It needs only the output pipeline,
 * including while waiting for the first usable response. */
/* A standalone spatial build has no jitter hook or shared cache. */
#ifndef THOR_JITTER_SR_HOOK_H
#define jsr_single_pipeline post_pipeline_for_renderpass
#endif
static int zsr_output_create(void) {
    if (g_zsr.out) return 0;
    VkAttachmentDescription at = {.format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                  .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                  .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &ref};
    VkSubpassDependency dep[2] = {
        {.srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0, .srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .srcAccessMask = VK_ACCESS_SHADER_READ_BIT, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        {.srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL, .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
         .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT}};
    VkRenderPassCreateInfo rpi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at, .subpassCount = 1, .pSubpasses = &sub, .dependencyCount = 2, .pDependencies = dep};
    if (g_vk.CreateRenderPass(g_dev, &rpi, NULL, &g_zsr.rp) != VK_SUCCESS) goto fail;
    VkDescriptorSetLayoutBinding b = {.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    VkDescriptorSetLayoutCreateInfo dli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &b};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dli, NULL, &g_zsr.dsl) != VK_SUCCESS) goto fail;
    VkDescriptorSetLayout sets[3] = {g_dsl, g_zsr.dsl, g_dsl};
    VkPushConstantRange pcr = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .size = sizeof(struct zsr_pc)};
    VkPipelineLayoutCreateInfo pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 3, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr};
    if (g_vk.CreatePipelineLayout(g_dev, &pli, NULL, &g_zsr.pl) != VK_SUCCESS) goto fail;
    if (!(g_zsr.map = host_buffer(ZSR_SLOTS * ZSR_SLOT_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &g_zsr.buf, &g_zsr.mem))) goto fail;
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, ZSR_SOURCES}};
    VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1 + ZSR_SOURCES, .poolSizeCount = 2, .pPoolSizes = ps};
    if (g_vk.CreateDescriptorPool(g_dev, &dpi, NULL, &g_zsr.pool) != VK_SUCCESS) goto fail;
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = g_zsr.pool, .descriptorSetCount = 1, .pSetLayouts = &g_zsr.dsl};
    if (g_vk.AllocateDescriptorSets(g_dev, &ai, &g_zsr.ds) != VK_SUCCESS) goto fail;
    ai.pSetLayouts = &g_dsl;
    for (int i = 0; i < ZSR_SOURCES; i++) if (g_vk.AllocateDescriptorSets(g_dev, &ai, &g_zsr.src[i]) != VK_SUCCESS) goto fail;
    VkDescriptorBufferInfo bi = {.buffer = g_zsr.buf, .range = ZSR_VEC4S * 16};
    VkWriteDescriptorSet wr = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_zsr.ds, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, .pBufferInfo = &bi};
    g_vk.UpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) goto fail;
    g_zsr.out = jsr_single_pipeline(vert, zsr_out_code, sizeof(zsr_out_code), g_rp, "zsr_out", g_zsr.pl);
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    if (g_zsr.out) return 0;
fail:
    droiddeck_log("error", "effects: ZeroSR could not be set up");
    zsr_destroy();
    return -1;
}

/* Prepare at NPU setup. A dropped packet must not trigger shader
 * compilation. A driver that rejects the optional pipeline keeps the
 * original zero-correction output for the lifetime of this decoder. */
static inline int zsr_npu_output(int spatial) {
    if (zsr_output_create() != 0) return -1;
    if (spatial && !g_zsr.tried_missed) {
        g_zsr.tried_missed = 1;
        VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
        if (vert) {
            g_zsr.missed = jsr_single_pipeline(vert, zsr_missed_code, sizeof(zsr_missed_code),
                                                       g_rp, "zsr_missed", g_zsr.pl);
            g_vk.DestroyShaderModule(g_dev, vert, NULL);
        }
        if (!g_zsr.missed) droiddeck_log("warn", "effects: using plain ZeroSR base for missed replies");
    }
    return 0;
}

/* A failed GPU pipeline must leave the shared decoder intact. */
static int zsr_create(void) {
    if (g_zsr.cells) return 0;
    if (zsr_output_create() != 0) return -1;
    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) return -1;
    g_zsr.cells = jsr_single_pipeline(vert, zsr_cells_code, sizeof(zsr_cells_code), g_zsr.rp, "zsr_cells", g_zsr.pl);
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    if (g_zsr.cells) return 0;
    droiddeck_log("error", "effects: ZeroSR GPU pipeline unavailable");
    return -1;
}

#ifndef THOR_JITTER_SR_HOOK_H
#undef jsr_single_pipeline
#endif
static void zsr_bind(VkDescriptorSet ds, uint32_t binding, VkSampler sampler, VkImageView view) {
    VkDescriptorImageInfo ii = {.sampler = sampler, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wr = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = binding, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii};
    g_vk.UpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
}

/* The features of context 0 .. FX_CONTEXTS - 1 for a scene of w x h. 0 = ready. */
static int zsr_ensure(int w, int h) {
    if (zsr_create()) return -1;
    struct fx_target *t = &g_zsr.feat[g_context];
    /* Only the working rectangle changes when dynamic resolution drops.
     * Keep one allocation per recording context. Round up on growth so
     * a one-pixel step need not rebuild the framebuffer each time. */
    if (t->img && t->w >= w && t->h >= h) return 0;
    w = (w + 63) & ~63;
    h = (h + 31) & ~31;
    return target_ensure_format(t, w, h, FX_SCRATCH_USAGE, "ZeroSR", VK_FORMAT_R8G8B8A8_UNORM, g_zsr.rp);
}

/* pct: the slider, 0 to 100. strength: how much of the correction is added, 1 as trained.
 * A frame in flight keeps the slot it was recorded with: a change takes the next one. */
static uint32_t zsr_weights(int w, int h, int ow, int oh, int pct, float strength) {
    if (g_zsr.w != w || g_zsr.h != h || g_zsr.ow != ow || g_zsr.oh != oh || g_zsr.pct != pct || g_zsr.strength != strength) {
        const float x = fmaxf((float)w / ow, .25f), y = fmaxf((float)h / oh, .25f);
        /* The last 10% of render scale fades the slider to zero. Only
         * the learned footprint saturates at 4x. Sample positions do not. */
        /* Both polynomial terms vanish at native scale. Fold them here
         * so the GPU reads only the weights for the current footprint. */
        const float tx = 1 - x*x, ty = 1 - y*y;
        const float avg = .5f * (tx + ty), b = 4.f * avg * (1.f - avg);
        const float sharp = .01f * pct * fminf(1.f, 10.f * (1.f - fminf(x, y)));
        const float k[6] = {1, tx, ty, sharp, b, b * (2.f * avg - 1.f)};
        g_zsr.slot = (g_zsr.slot + 1) % ZSR_SLOTS;
        float *d = (float *)(g_zsr.map + g_zsr.slot * ZSR_SLOT_BYTES);
        for (int i = 0; i < ZSR_VEC4S * 4; i++) {
            d[i] = kZsrWeights[0][i] + k[1] * kZsrWeights[1][i] + k[2] * kZsrWeights[2][i]
                 + k[3] * kZsrWeights[3][i] + k[4] * kZsrWeights[4][i] + k[5] * kZsrWeights[5][i];
        }
        for (int i = 0; i < 4; i++) d[i] *= strength; /* only the decode scales */
        /* Preserve measured samples near native. The vertex retains
         * the least correction, the cell centre the most. Taper after decoding so both
         * processors keep their precision and agree at shared edges. */
        const float t = fmaxf(0.f, fmaxf(x, y) + .5f * (x + y) - 1.f);
        const float v = 1.f - t;
        d[0] *= v*v*v;
        d[1] *= 1.f - .5f*t;
        d[2] *= 1.f - .5f*t;
        d[3] *= 1.f - .25f*t;
        g_zsr.w = w; g_zsr.h = h; g_zsr.ow = ow; g_zsr.oh = oh; g_zsr.pct = pct; g_zsr.strength = strength;
    }
    return (uint32_t)(g_zsr.slot * ZSR_SLOT_BYTES);
}

static void zsr_pass(VkCommandBuffer cmd, VkRenderPass rp, VkPipeline p, struct fx_target *dst, VkDescriptorSet scene, VkDescriptorSet features, uint32_t weights, const struct zsr_pc *pc) {
    VkRenderPassBeginInfo rpi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = dst->fb, .renderArea = {{0, 0}, {(uint32_t)dst->w, (uint32_t)dst->h}}};
    const VkViewport vp = {0, 0, (float)dst->w, (float)dst->h, 0, 1};
    const VkRect2D sc = {{0, 0}, {(uint32_t)dst->w, (uint32_t)dst->h}};
    const VkDescriptorSet sets[3] = {scene, g_zsr.ds, features};
    g_vk.CmdSetViewport(cmd, 0, 1, &vp);
    g_vk.CmdSetScissor(cmd, 0, 1, &sc);
    g_vk.CmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_zsr.pl, 0, features ? 3 : 2, sets, 1, &weights);
    g_vk.CmdPushConstants(cmd, g_zsr.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*pc), pc);
    g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);
}

/* A picture of the caller's own as a source, by its number there. The caller waits for the GPU before it destroys one, and
 * calls zsr_sources_gone() then: a new view may get an old one's address. */
static VkDescriptorSet zsr_source(int i, VkImageView view) {
    if (g_zsr.src_view[i] != view) {
        zsr_bind(g_zsr.src[i], 0, g_sampler, view);
        g_zsr.src_view[i] = view;
    }
    return g_zsr.src[i];
}
static void zsr_sources_gone(void) { memset(g_zsr.src_view, 0, sizeof(g_zsr.src_view)); }

static struct zsr_pc zsr_constants(int w, int h, int ow, int oh) {
    return (struct zsr_pc){{-1, -1, 1, 1}, {1.f / w, 1.f / h, (float)w, (float)h}, {(float)ow, (float)oh, ZSR_GROUPS}, {0.f, 0.f}};
}

/* Pass 1, for a picture of w x h that will be shown at ow x oh. Returns the offset of the weights, for whoever reads the cells. */
static uint32_t zsr_cells(VkCommandBuffer cmd, VkDescriptorSet scene, int w, int h, int ow, int oh, int pct, float strength) {
    const uint32_t weights = zsr_weights(w, h, ow, oh, pct, strength);
    const struct zsr_pc pc = zsr_constants(w, h, ow, oh);
    /* A gather at the last logical texel touches one more row or column
     * when capacity is larger. Write that rim too. Its interpolation
     * weights are zero, but it must never sample an unwritten region. */
    struct fx_target active = g_zsr.feat[g_context];
    active.w = w + (w < active.w);
    active.h = h + (h < active.h);
    zsr_pass(cmd, g_zsr.rp, g_zsr.cells, &active, scene, VK_NULL_HANDLE, weights, &pc);
    return weights;
}

/* Pass 2, into a target of the chain. Leaves the viewport at its size, as every pass of the chain expects. */
static void zsr_show_from(VkCommandBuffer cmd, struct fx_target *dst, VkDescriptorSet scene,
                          VkDescriptorSet knots, int w, int h, uint32_t weights, float dx, float dy) {
    struct zsr_pc pc = zsr_constants(w, h, dst->w, dst->h);
    pc.shift[0] = dx;
    pc.shift[1] = dy;
    /* Preserve the unmodified cubic control at zero decode strength. */
    pc.out_size[3] = fminf(1.f, fmaxf(0.f, g_zsr.strength));
    zsr_pass(cmd, g_rp, g_zsr.out, dst, scene, knots, weights, &pc);
}

/* No matching reply on a spatial NPU draw. These weights have zero
 * decode strength. If the edge pass is unavailable the scene doubles
 * as a valid dummy binding for the ordinary output pipeline. */
static inline void zsr_show_missed(VkCommandBuffer cmd, struct fx_target *dst, VkDescriptorSet scene,
                                   int w, int h, uint32_t weights, float strength) {
    if (!g_zsr.missed || !(strength > 0.f)) {
        zsr_show_from(cmd, dst, scene, scene, w, h, weights, 0.f, 0.f);
        return;
    }
    struct zsr_pc pc = zsr_constants(w, h, dst->w, dst->h);
    const float sx = (float)w / dst->w, sy = (float)h / dst->h;
    pc.out_size[2] = fminf(1.f, fmaxf(0.f, 4.f * (2.f - sx - sy)));
    pc.out_size[3] = fminf(strength, 1.f);
    zsr_pass(cmd, g_rp, g_zsr.missed, dst, scene, VK_NULL_HANDLE, weights, &pc);
}

static inline void zsr_show(VkCommandBuffer cmd, struct fx_target *dst, VkDescriptorSet scene, int w, int h, uint32_t weights) {
    zsr_show_from(cmd, dst, scene, g_zsr.feat[g_context].ds, w, h, weights, 0.f, 0.f);
}
