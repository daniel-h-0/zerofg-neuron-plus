/* Optional motion-compensated Temporal Super-Resolution pass (2-level tile
 * optical flow + Catmull-Rom 5-tap YCoCg/Karis temporal accumulation).
 * Keep the base jitter_sr resolve usable if compute or RGBA16F storage/linear
 * images are unavailable. Included by jitter_sr_hook.h only. */
#include "jsr_flow_pyr_comp.h"
#include "jsr_flow_coarse_comp.h"
#include "jsr_flow_fine_comp.h"
#include "jsr_flow_med_comp.h"
#include "jsr_tsr_frag.h"

struct pc_tsr_pyr {
    int32_t s1[2];
    int32_t s2[2];
    float inv_s1[2];
    float pad[2];
};

struct pc_tsr_coarse {
    int32_t s2[2];
    int32_t fc_size[2];
};

struct pc_tsr_fine {
    int32_t s1[2];
    int32_t fc_size[2];
    int32_t ff_size[2];
    float dj[2];
};

struct pc_tsr_med {
    int32_t ff_size[2];
    int32_t pad[2];
};

struct pc_tsr_resolve {
    float ndc[4];
    float in_size[2];
    float out_size[2];
    float flow_size[2];
    float dj[2];
    float gates[4];
    float cfg[4];
};

struct jsr_tsr_program {
    VkDescriptorSetLayout pyr_dsl, coarse_dsl, fine_dsl, med_dsl, tsr_dsl;
    VkPipelineLayout pyr_pl, coarse_pl, fine_pl, med_pl, tsr_pl;
    VkPipeline pyr_pipe, coarse_pipe, fine_pipe, med_pipe, tsr_pipe;
    int unavailable;
};

struct jsr_tsr_state {
    struct jsr_img pyr1, pyr2, flow_c, flow_r, flow_f;
    struct jsr_img cur, prev[2];
    VkFramebuffer cur_fb;
    VkDescriptorPool pool;
    VkDescriptorSet pyr_ds[JSR_HIST_N];
    VkDescriptorSet coarse_ds, fine_ds, med_ds;
    VkDescriptorSet tsr_ds[2][JSR_HIST_N];
    int iw, ih, ow, oh;
    int w1, h1, w2, h2, fc_w, fc_h, ff_w, ff_h;
    uint64_t frame;
    int head, valid, bank, prev_was_valid, state;
};

static struct jsr_tsr_program g_tsr_prog;
static struct jsr_tsr_state g_tsr;

static void jsr_tsr_invalidate(void) {
    g_tsr.valid = 0;
}

static void jsr_tsr_release(void) {
    struct jsr_tsr_state *t = &g_tsr;
    if (t->pool) g_vk.DestroyDescriptorPool(g_dev, t->pool, NULL);
    if (t->cur_fb) g_vk.DestroyFramebuffer(g_dev, t->cur_fb, NULL);
    jsr_img_destroy(&t->pyr1);
    jsr_img_destroy(&t->pyr2);
    jsr_img_destroy(&t->flow_c);
    jsr_img_destroy(&t->flow_r);
    jsr_img_destroy(&t->flow_f);
    jsr_img_destroy(&t->cur);
    jsr_img_destroy(&t->prev[0]);
    jsr_img_destroy(&t->prev[1]);
    *t = (struct jsr_tsr_state){0};
}

static void jsr_tsr_destroy(void) {
    struct jsr_tsr_program *p = &g_tsr_prog;
    if (p->pyr_pipe) g_vk.DestroyPipeline(g_dev, p->pyr_pipe, NULL);
    if (p->coarse_pipe) g_vk.DestroyPipeline(g_dev, p->coarse_pipe, NULL);
    if (p->fine_pipe) g_vk.DestroyPipeline(g_dev, p->fine_pipe, NULL);
    if (p->med_pipe) g_vk.DestroyPipeline(g_dev, p->med_pipe, NULL);
    if (p->tsr_pipe) g_vk.DestroyPipeline(g_dev, p->tsr_pipe, NULL);
    if (p->pyr_pl) g_vk.DestroyPipelineLayout(g_dev, p->pyr_pl, NULL);
    if (p->coarse_pl) g_vk.DestroyPipelineLayout(g_dev, p->coarse_pl, NULL);
    if (p->fine_pl) g_vk.DestroyPipelineLayout(g_dev, p->fine_pl, NULL);
    if (p->med_pl) g_vk.DestroyPipelineLayout(g_dev, p->med_pl, NULL);
    if (p->tsr_pl) g_vk.DestroyPipelineLayout(g_dev, p->tsr_pl, NULL);
    if (p->pyr_dsl) g_vk.DestroyDescriptorSetLayout(g_dev, p->pyr_dsl, NULL);
    if (p->coarse_dsl) g_vk.DestroyDescriptorSetLayout(g_dev, p->coarse_dsl, NULL);
    if (p->fine_dsl) g_vk.DestroyDescriptorSetLayout(g_dev, p->fine_dsl, NULL);
    if (p->med_dsl) g_vk.DestroyDescriptorSetLayout(g_dev, p->med_dsl, NULL);
    if (p->tsr_dsl) g_vk.DestroyDescriptorSetLayout(g_dev, p->tsr_dsl, NULL);
    *p = (struct jsr_tsr_program){0};
}

static int jsr_tsr_program_ensure(void) {
    struct jsr_tsr_program *p = &g_tsr_prog;
    if (p->tsr_pipe) return 1;
    if (p->unavailable) return 0;
    if (!jsr_compute_available() ||
        !jsr_format_supports(VK_FORMAT_R8G8B8A8_UNORM,
            VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ||
        !jsr_format_supports(VK_FORMAT_R16G16B16A16_SFLOAT,
            VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
        goto fail;

    /* Pyramid DSL: 2 sampled + 2 storage */
    VkDescriptorSetLayoutBinding b_pyr[4] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 4, .pBindings = b_pyr};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &p->pyr_dsl) != VK_SUCCESS) goto fail;

    /* Coarse & Med DSL: 1 sampled + 1 storage */
    VkDescriptorSetLayoutBinding b_1s1i[2] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    di.bindingCount = 2; di.pBindings = b_1s1i;
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &p->coarse_dsl) != VK_SUCCESS) goto fail;
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &p->med_dsl) != VK_SUCCESS) goto fail;

    /* Fine DSL: 2 sampled + 1 storage */
    VkDescriptorSetLayoutBinding b_2s1i[3] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    di.bindingCount = 3; di.pBindings = b_2s1i;
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &p->fine_dsl) != VK_SUCCESS) goto fail;

    /* TSR fragment DSL: 7 sampled images */
    VkDescriptorSetLayoutBinding b_tsr[7];
    for (uint32_t i = 0; i < 7; ++i)
        b_tsr[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
            VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    di.bindingCount = 7; di.pBindings = b_tsr;
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &p->tsr_dsl) != VK_SUCCESS) goto fail;

    /* Pipeline layouts */
    VkPushConstantRange pc = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = sizeof(struct pc_tsr_pyr)};
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &p->pyr_dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &p->pyr_pl) != VK_SUCCESS) goto fail;

    pc.size = sizeof(struct pc_tsr_coarse); pl.pSetLayouts = &p->coarse_dsl;
    if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &p->coarse_pl) != VK_SUCCESS) goto fail;

    pc.size = sizeof(struct pc_tsr_fine); pl.pSetLayouts = &p->fine_dsl;
    if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &p->fine_pl) != VK_SUCCESS) goto fail;

    pc.size = sizeof(struct pc_tsr_med); pl.pSetLayouts = &p->med_dsl;
    if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &p->med_pl) != VK_SUCCESS) goto fail;

    pc.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.size = sizeof(struct pc_tsr_resolve); pl.pSetLayouts = &p->tsr_dsl;
    if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &p->tsr_pl) != VK_SUCCESS) goto fail;

    p->pyr_pipe = jsr_compute_pipeline(jsr_flow_pyr_code, sizeof(jsr_flow_pyr_code), p->pyr_pl, "zero_flow_pyr", NULL);
    p->coarse_pipe = jsr_compute_pipeline(jsr_flow_coarse_code, sizeof(jsr_flow_coarse_code), p->coarse_pl, "zero_flow_coarse", NULL);
    p->fine_pipe = jsr_compute_pipeline(jsr_flow_fine_code, sizeof(jsr_flow_fine_code), p->fine_pl, "zero_flow_fine", NULL);
    p->med_pipe = jsr_compute_pipeline(jsr_flow_med_code, sizeof(jsr_flow_med_code), p->med_pl, "zero_flow_med", NULL);

    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (vert) {
        p->tsr_pipe = post_pipeline_for_renderpass(vert, jsr_tsr_code, sizeof(jsr_tsr_code),
            g_rp, "zero_tsr_resolve", p->tsr_pl);
        g_vk.DestroyShaderModule(g_dev, vert, NULL);
    }
    if (p->pyr_pipe && p->coarse_pipe && p->fine_pipe && p->med_pipe && p->tsr_pipe) return 1;
fail:
    jsr_tsr_destroy();
    p->unavailable = 1;
    return 0;
}

static int jsr_tsr_ensure(int iw, int ih, int ow, int oh) {
    struct jsr_tsr_state *t = &g_tsr;
    if (t->state && t->iw == iw && t->ih == ih && t->ow == ow && t->oh == oh) return t->state > 0;
    if (t->state) jsr_tsr_release();
    if (!jsr_tsr_program_ensure()) goto fail;

    t->iw = iw; t->ih = ih; t->ow = ow; t->oh = oh;
    t->w1 = iw / 2; if (t->w1 < 16) t->w1 = 16;
    t->h1 = ih / 2; if (t->h1 < 16) t->h1 = 16;
    t->w2 = t->w1 / 2; if (t->w2 < 8) t->w2 = 8;
    t->h2 = t->h1 / 2; if (t->h2 < 8) t->h2 = 8;
    t->fc_w = (t->w2 + 7) / 8; if (t->fc_w < 1) t->fc_w = 1;
    t->fc_h = (t->h2 + 7) / 8; if (t->fc_h < 1) t->fc_h = 1;
    t->ff_w = (t->w1 + 7) / 8; if (t->ff_w < 2) t->ff_w = 2;
    t->ff_h = (t->h1 + 7) / 8; if (t->ff_h < 2) t->ff_h = 2;

    const VkImageUsageFlags comp_u = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (jsr_img_create(&t->pyr1, t->w1, t->h1, VK_FORMAT_R8G8B8A8_UNORM, comp_u)) goto fail;
    if (jsr_img_create(&t->pyr2, t->w2, t->h2, VK_FORMAT_R8G8B8A8_UNORM, comp_u)) goto fail;
    if (jsr_img_create(&t->flow_c, t->fc_w, t->fc_h, VK_FORMAT_R16G16B16A16_SFLOAT, comp_u)) goto fail;
    if (jsr_img_create(&t->flow_r, t->ff_w, t->ff_h, VK_FORMAT_R16G16B16A16_SFLOAT, comp_u)) goto fail;
    if (jsr_img_create(&t->flow_f, t->ff_w, t->ff_h, VK_FORMAT_R16G16B16A16_SFLOAT, comp_u)) goto fail;
    if (jsr_img_create(&t->cur, ow, oh, g_fx_fmt,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) goto fail;
    for (int b = 0; b < 2; ++b) {
        if (jsr_img_create(&t->prev[b], ow, oh, g_fx_fmt,
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) goto fail;
    }

    VkFramebufferCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = g_rp, .attachmentCount = 1, .pAttachments = &t->cur.view,
        .width = (uint32_t)ow, .height = (uint32_t)oh, .layers = 1};
    if (g_vk.CreateFramebuffer(g_dev, &fi, NULL, &t->cur_fb) != VK_SUCCESS) goto fail;

    const uint32_t n_slots = (uint32_t)g_jsr_slots;
    const uint32_t max_sets = n_slots * 3u + 3u;
    VkDescriptorPoolSize ps[2] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, n_slots * 2u + 4u + n_slots * 2u * 7u},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          n_slots * 2u + 3u}
    };
    VkDescriptorPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = max_sets, .poolSizeCount = 2, .pPoolSizes = ps};
    if (g_vk.CreateDescriptorPool(g_dev, &pci, NULL, &t->pool) != VK_SUCCESS) goto fail;

    VkDescriptorSetLayout layouts[JSR_HIST_N];
    for (int i = 0; i < g_jsr_slots; ++i) layouts[i] = g_tsr_prog.pyr_dsl;
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = t->pool, .descriptorSetCount = n_slots, .pSetLayouts = layouts};
    if (g_vk.AllocateDescriptorSets(g_dev, &ai, t->pyr_ds) != VK_SUCCESS) goto fail;

    VkDescriptorSetLayout singles[3] = {g_tsr_prog.coarse_dsl, g_tsr_prog.fine_dsl, g_tsr_prog.med_dsl};
    VkDescriptorSet single_out[3];
    ai.descriptorSetCount = 3; ai.pSetLayouts = singles;
    if (g_vk.AllocateDescriptorSets(g_dev, &ai, single_out) != VK_SUCCESS) goto fail;
    t->coarse_ds = single_out[0]; t->fine_ds = single_out[1]; t->med_ds = single_out[2];

    for (int i = 0; i < g_jsr_slots; ++i) layouts[i] = g_tsr_prog.tsr_dsl;
    ai.descriptorSetCount = n_slots; ai.pSetLayouts = layouts;
    for (int b = 0; b < 2; ++b)
        if (g_vk.AllocateDescriptorSets(g_dev, &ai, t->tsr_ds[b]) != VK_SUCCESS) goto fail;

    /* Populate pyramid descriptor sets (one per displayed head) */
    for (int head = 0; head < g_jsr_slots; ++head) {
        int prev_slot = jsr_history_slot(g_jsr_slots, head, 1);
        VkDescriptorImageInfo imgs[4] = {
            {g_sampler, g_jsr_hist[head].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {g_sampler, g_jsr_hist[prev_slot].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {VK_NULL_HANDLE, t->pyr1.view, VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, t->pyr2.view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkWriteDescriptorSet ws[2] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->pyr_ds[head], .dstBinding = 0,
             .descriptorCount = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &imgs[0]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->pyr_ds[head], .dstBinding = 2,
             .descriptorCount = 2, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &imgs[2]},
        };
        g_vk.UpdateDescriptorSets(g_dev, 2, ws, 0, NULL);
    }

    /* Coarse, fine, med descriptor sets */
    {
        VkDescriptorImageInfo ic[2] = {
            {g_sampler, t->pyr2.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {VK_NULL_HANDLE, t->flow_c.view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkDescriptorImageInfo ifn[3] = {
            {g_sampler, t->pyr1.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {g_sampler, t->flow_c.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {VK_NULL_HANDLE, t->flow_r.view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkDescriptorImageInfo im[2] = {
            {g_sampler, t->flow_r.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {VK_NULL_HANDLE, t->flow_f.view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkWriteDescriptorSet ws[6] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->coarse_ds, .dstBinding = 0,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ic[0]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->coarse_ds, .dstBinding = 1,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &ic[1]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->fine_ds, .dstBinding = 0,
             .descriptorCount = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ifn[0]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->fine_ds, .dstBinding = 2,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &ifn[2]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->med_ds, .dstBinding = 0,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &im[0]},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = t->med_ds, .dstBinding = 1,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &im[1]},
        };
        g_vk.UpdateDescriptorSets(g_dev, 6, ws, 0, NULL);
    }

    /* TSR resolve descriptor sets (2 read banks x g_jsr_slots heads) */
    for (int b = 0; b < 2; ++b) {
        for (int head = 0; head < g_jsr_slots; ++head) {
            int prev_slot = jsr_history_slot(g_jsr_slots, head, 1);
            VkDescriptorImageInfo imgs[7] = {
                {g_sampler, t->cur.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {g_sampler, t->prev[b].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {g_sampler, g_jsr_hist[head].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {g_sampler, g_jsr_hist[prev_slot].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {g_sampler, g_mot_img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {g_sampler, g_cam_img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {g_sampler, t->flow_f.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            };
            VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = t->tsr_ds[b][head], .dstBinding = 0, .descriptorCount = 7,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = imgs};
            g_vk.UpdateDescriptorSets(g_dev, 1, &w, 0, NULL);
        }
    }

    t->state = 1;
    droiddeck_log("effects", "ZeroSR TSR ready %dx%d -> %dx%d (flow %dx%d)", iw, ih, ow, oh, t->ff_w, t->ff_h);
    return 1;
fail:
    jsr_tsr_release();
    t->state = -1;
    droiddeck_log("effects", "ZeroSR TSR unavailable, keeping base resolve");
    return 0;
}

static void jsr_tsr_run(VkCommandBuffer cmd, int i0, int i1, uint64_t fidx, int is_new,
                        struct fx_target *dst, int scene_w, int scene_h, int cw, int ch) {
    struct jsr_tsr_state *t = &g_tsr;
    const int same_frame = !is_new && t->valid && t->frame == fidx && t->head == i0;
    const int prev_valid = same_frame
        ? t->prev_was_valid
        : (t->valid && fidx == t->frame + 1 && i0 == (t->head + 1) % g_jsr_slots);
    const int read_bank = same_frame ? (1 - t->bank) : t->bank;
    const int write_bank = 1 - read_bank;

    if (!t->prev[read_bank].initialized) {
        barrier(cmd, t->prev[read_bank].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        t->prev[read_bank].initialized = 1;
    }

    const float djx = g_jsr_cfg.sign * (g_jsr_jx[i1] - g_jsr_jx[i0]);
    const float djy = g_jsr_cfg.sign * (g_jsr_jy[i1] - g_jsr_jy[i0]);

    if (prev_valid && !same_frame) {
        /* 1. Stateless 2-level luma pyramid (L1 640x360 + L2 320x180) */
        barrier(cmd, t->pyr1.img,
                t->pyr1.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_GENERAL,
                t->pyr1.initialized ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                t->pyr1.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
        barrier(cmd, t->pyr2.img,
                t->pyr2.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_GENERAL,
                t->pyr2.initialized ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                t->pyr2.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);

        struct pc_tsr_pyr pcp = {{t->w1, t->h1}, {t->w2, t->h2}, {1.0f / (float)t->w1, 1.0f / (float)t->h1}, {0, 0}};
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.pyr_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.pyr_pl, 0, 1, &t->pyr_ds[i0], 0, NULL);
        g_vk.CmdPushConstants(cmd, g_tsr_prog.pyr_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcp), &pcp);
        g_vk_cmd_dispatch(cmd, (uint32_t)((t->w1 + 15) / 16), (uint32_t)((t->h1 + 15) / 16), 1);

        barrier(cmd, t->pyr1.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        barrier(cmd, t->pyr2.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        t->pyr1.initialized = t->pyr2.initialized = 1;

        /* 2. Coarse 40x23 optical flow */
        barrier(cmd, t->flow_c.img,
                t->flow_c.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_GENERAL,
                t->flow_c.initialized ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                t->flow_c.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);

        struct pc_tsr_coarse pcc = {{t->w2, t->h2}, {t->fc_w, t->fc_h}};
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.coarse_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.coarse_pl, 0, 1, &t->coarse_ds, 0, NULL);
        g_vk.CmdPushConstants(cmd, g_tsr_prog.coarse_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcc), &pcc);
        g_vk_cmd_dispatch(cmd, (uint32_t)((t->fc_w + 7) / 8), (uint32_t)((t->fc_h + 7) / 8), 1);

        barrier(cmd, t->flow_c.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        t->flow_c.initialized = 1;

        /* 3. Fine 80x45 optical flow */
        barrier(cmd, t->flow_r.img,
                t->flow_r.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_GENERAL,
                t->flow_r.initialized ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                t->flow_r.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);

        struct pc_tsr_fine pcf = {{t->w1, t->h1}, {t->fc_w, t->fc_h}, {t->ff_w, t->ff_h}, {djx, djy}};
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.fine_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.fine_pl, 0, 1, &t->fine_ds, 0, NULL);
        g_vk.CmdPushConstants(cmd, g_tsr_prog.fine_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcf), &pcf);
        g_vk_cmd_dispatch(cmd, (uint32_t)((t->ff_w + 7) / 8), (uint32_t)((t->ff_h + 7) / 8), 1);

        barrier(cmd, t->flow_r.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        t->flow_r.initialized = 1;

        /* 4. Edge-preserving 3x3 median flow filter */
        barrier(cmd, t->flow_f.img,
                t->flow_f.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_GENERAL,
                t->flow_f.initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                t->flow_f.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);

        struct pc_tsr_med pcm = {{t->ff_w, t->ff_h}, {0, 0}};
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.med_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_tsr_prog.med_pl, 0, 1, &t->med_ds, 0, NULL);
        g_vk.CmdPushConstants(cmd, g_tsr_prog.med_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcm), &pcm);
        g_vk_cmd_dispatch(cmd, (uint32_t)((t->ff_w + 7) / 8), (uint32_t)((t->ff_h + 7) / 8), 1);

        barrier(cmd, t->flow_f.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        t->flow_f.initialized = 1;
    } else if (!t->flow_f.initialized) {
        barrier(cmd, t->flow_f.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        t->flow_f.initialized = 1;
    }

    /* 5. Reprojected TSR fragment pass -> dst->fb */
    VkViewport tsr_vp = {0, 0, (float)cw, (float)ch, 0, 1};
    VkRect2D tsr_sc = {{0, 0}, {(uint32_t)cw, (uint32_t)ch}};
    g_vk.CmdSetViewport(cmd, 0, 1, &tsr_vp);
    g_vk.CmdSetScissor(cmd, 0, 1, &tsr_sc);

    struct pc_tsr_resolve pcr = {0};
    SET_NDC(pcr);
    pcr.in_size[0] = (float)scene_w;   pcr.in_size[1] = (float)scene_h;
    pcr.out_size[0] = (float)cw;       pcr.out_size[1] = (float)ch;
    pcr.flow_size[0] = (float)t->ff_w; pcr.flow_size[1] = (float)t->ff_h;
    pcr.dj[0] = djx;                   pcr.dj[1] = djy;
    pcr.gates[0] = g_jsr_cfg.static_thr;
    pcr.gates[1] = g_jsr_cfg.motion_lo;
    pcr.gates[2] = g_jsr_cfg.motion_hi;
    pcr.gates[3] = prev_valid ? 1.0f : 0.0f;
    pcr.cfg[0] = (float)g_jsr_cfg.mode;

    const VkClearValue clear = {0};
    VkRenderPassBeginInfo rpi = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = g_rp, .framebuffer = dst->fb,
        .renderArea = {{0, 0}, {(uint32_t)dst->w, (uint32_t)dst->h}},
        .clearValueCount = 1, .pClearValues = &clear
    };
    g_vk.CmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_tsr_prog.tsr_pipe);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_tsr_prog.tsr_pl, 0, 1,
                               &t->tsr_ds[read_bank][i0], 0, NULL);
    g_vk.CmdPushConstants(cmd, g_tsr_prog.tsr_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                          0, sizeof(pcr), &pcr);
    g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);

    /* 6. Save resolved output into ping-pong prev[write_bank] on new frames */
    if (!same_frame) {
        barrier(cmd, dst->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        barrier(cmd, t->prev[write_bank].img,
                t->prev[write_bank].initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                t->prev[write_bank].initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                t->prev[write_bank].initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit bl = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{0, 0, 0}, {cw, ch, 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {{0, 0, 0}, {cw, ch, 1}}
        };
        g_vk.CmdBlitImage(cmd, dst->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          t->prev[write_bank].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_NEAREST);
        barrier(cmd, t->prev[write_bank].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        barrier(cmd, dst->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
        t->prev[write_bank].initialized = 1;
        t->valid = 1;
        t->frame = fidx;
        t->head = i0;
        t->bank = write_bank;
        t->prev_was_valid = prev_valid;
    }
}
