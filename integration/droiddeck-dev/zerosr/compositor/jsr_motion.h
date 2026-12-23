/* Cache same-phase differences for successive displayed source frames.
 * Keep the ordinary eight-texture path usable if the extra targets or
 * pipeline cannot be allocated. Included by jitter_sr_hook.h only. */
#include "jitter_rolling_frag.h"

struct jsr_motion_program {
    VkRenderPass pass;
    VkDescriptorSetLayout layout;
    VkPipelineLayout pl;
    VkPipeline pipe;
    int unavailable;
};

struct jsr_motion_history {
    struct jsr_img pair[2];
    VkFramebuffer fb[2];
    VkDescriptorPool pool;
    VkDescriptorSet set[2][JSR_HIST_N];
    uint64_t frame;
    int head, valid, bank, state;
    float cam_lo, cam_hi;
};

static struct jsr_motion_program g_motion_program;
static struct jsr_motion_history g_motion_history;

/* Called on history replacement after the compositor has retired its submissions. */
static void jsr_motion_release(void) {
    struct jsr_motion_history *h = &g_motion_history;
    if (h->pool) g_vk.DestroyDescriptorPool(g_dev, h->pool, NULL);
    for (int b = 0; b < 2; ++b) {
        if (h->fb[b]) g_vk.DestroyFramebuffer(g_dev, h->fb[b], NULL);
        jsr_img_destroy(&h->pair[b]);
    }
    *h = (struct jsr_motion_history){0};
}

static void jsr_motion_destroy(void) {
    struct jsr_motion_program *p = &g_motion_program;
    if (p->pipe) g_vk.DestroyPipeline(g_dev, p->pipe, NULL);
    if (p->pl) g_vk.DestroyPipelineLayout(g_dev, p->pl, NULL);
    if (p->layout) g_vk.DestroyDescriptorSetLayout(g_dev, p->layout, NULL);
    if (p->pass) g_vk.DestroyRenderPass(g_dev, p->pass, NULL);
    *p = (struct jsr_motion_program){0};
}

static int jsr_motion_program_ensure(void) {
    struct jsr_motion_program *p = &g_motion_program;
    if (p->pipe) return 1;
    if (p->unavailable) return 0;

    /* RGB stores three shifts of the difference. The fourth component
     * of A2B10G10R10 has only two bits, so never use it for this purpose. */
    VkRenderPass pass;
    if (!jsr_mrt_pass(g_fx_fmt, &pass)) goto fail;
    p->pass = pass;

    VkDescriptorSetLayoutBinding bindings[9];
    for (unsigned i = 0; i < 9; ++i)
        bindings[i] = (VkDescriptorSetLayoutBinding){
            .binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    VkDescriptorSetLayoutCreateInfo config = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 9, .pBindings = bindings};
    VkDescriptorSetLayout layout;
    if (g_vk.CreateDescriptorSetLayout(g_dev, &config, NULL, &layout) != VK_SUCCESS) goto fail;
    p->layout = layout;

    VkPushConstantRange range = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .size = sizeof(struct pc_grid_pass)};
    VkPipelineLayoutCreateInfo pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &p->layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
    VkPipelineLayout pl;
    if (g_vk.CreatePipelineLayout(g_dev, &pli, NULL, &pl) != VK_SUCCESS) goto fail;
    p->pl = pl;

    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) goto fail;
    p->pipe = jsr_mrt_pipeline(vert, jitter_rolling_code, sizeof(jitter_rolling_code),
        p->pass, p->pl, "zero_motion_pairs");
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    if (p->pipe) return 1;
fail:
    jsr_motion_destroy();
    p->unavailable = 1;
    return 0;
}

/* No resources for spatial sessions or games that never reach phase lock. */
static int jsr_motion_ensure(void) {
    struct jsr_motion_history *h = &g_motion_history;
    if (h->state) return h->state > 0;
    if (!jsr_motion_program_ensure()) goto fail;

    const unsigned sets = (unsigned)g_jsr_slots * 2;
    VkDescriptorPoolSize count = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * 9};
    VkDescriptorPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = sets, .poolSizeCount = 1, .pPoolSizes = &count};
    VkDescriptorPool pool;
    if (g_vk.CreateDescriptorPool(g_dev, &pci, NULL, &pool) != VK_SUCCESS) goto fail;
    h->pool = pool;
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    const int w = g_mot_img.w, height = g_mot_img.h;
    for (int bank = 0; bank < 2; ++bank) {
        if (jsr_img_create(&h->pair[bank], w, height, g_fx_fmt, usage)) goto fail;
        VkImageView views[2] = {g_mot_img.view, h->pair[bank].view};
        VkFramebufferCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = g_motion_program.pass, .attachmentCount = 2, .pAttachments = views,
            .width = (uint32_t)w, .height = (uint32_t)height, .layers = 1};
        VkFramebuffer fb;
        if (g_vk.CreateFramebuffer(g_dev, &fi, NULL, &fb) != VK_SUCCESS) goto fail;
        h->fb[bank] = fb;

        /* A ninth HTP slot makes frame parity different from ring parity.
         * Both read banks have immutable bindings for every displayed head. */
        VkDescriptorSetLayout layouts[JSR_HIST_N];
        for (int i = 0; i < g_jsr_slots; ++i) layouts[i] = g_motion_program.layout;
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool, .descriptorSetCount = (uint32_t)g_jsr_slots, .pSetLayouts = layouts};
        if (g_vk.AllocateDescriptorSets(g_dev, &ai, h->set[bank]) != VK_SUCCESS) goto fail;
        for (int head = 0; head < g_jsr_slots; ++head) {
            VkDescriptorImageInfo images[9];
            for (int i = 0; i < 9; ++i) {
                const int pos = jsr_history_slot(g_jsr_slots, head, i);
                images[i] = (VkDescriptorImageInfo){.sampler = g_sampler,
                    .imageView = i == 8 ? h->pair[bank].view : g_jsr_hist[pos].view,
                    .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            }
            VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = h->set[bank][head], .descriptorCount = 9,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = images};
            g_vk.UpdateDescriptorSets(g_dev, 1, &write, 0, NULL);
        }
    }
    h->state = 1;
    droiddeck_log("effects", "ZeroSR rolling motion %dx%d, %d sources", w, height, g_jsr_slots);
    return 1;
fail:
    jsr_motion_release();
    h->state = -1;
    droiddeck_log("effects", "ZeroSR using full-window motion");
    return 0;
}

static int jsr_motion_matches(int head, uint64_t frame) {
    const struct jsr_motion_history *h = &g_motion_history;
    return h->valid && h->frame == frame && h->head == head &&
        h->cam_lo == g_jsr_cfg.cam_lo && h->cam_hi == g_jsr_cfg.cam_hi;
}

/* Draw a fresh map. The NPU may display its predecessor, skip a source, or
 * return to current-frame output, so test the displayed frame and ring slot.
 * Rebuild from all eight inputs after any gap, including an unlocked interval. */
static void jsr_motion_draw(VkCommandBuffer cmd, int head, uint64_t frame,
                            int width, int height, VkRect2D area) {
    struct jsr_motion_history *h = &g_motion_history;
    struct pc_grid_pass pc = {0};
    SET_NDC(pc);
    pc.in_size[0] = (float)width;
    pc.in_size[1] = (float)height;

    VkPipeline pipe = g_mot_pipe;
    VkPipelineLayout pl = g_mot_pl;
    VkDescriptorSet set = g_mot_ds[head];
    VkRenderPassBeginInfo info = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = g_rp, .framebuffer = g_mot_fb, .renderArea = area};
    if (jsr_motion_ensure()) {
        const int read = h->bank, write = 1 - read;
        pc.pad[0] = h->valid && frame > h->frame && frame - h->frame == 1 &&
            head == (h->head + 1) % g_jsr_slots;
        if (!h->pair[read].initialized) {
            barrier(cmd, h->pair[read].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            h->pair[read].initialized = 1;
        }
        info.renderPass = g_motion_program.pass;
        info.framebuffer = h->fb[write];
        pipe = g_motion_program.pipe;
        pl = g_motion_program.pl;
        set = h->set[read][head];
        h->pair[write].initialized = 1;
        h->bank = write;
    }
    g_vk.CmdBeginRenderPass(cmd, &info, VK_SUBPASS_CONTENTS_INLINE);
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set, 0, NULL);
    g_vk.CmdPushConstants(cmd, pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);
    g_mot_img.initialized = 1;
    h->valid = 1;
    h->frame = frame;
    h->head = head;
    h->cam_lo = g_jsr_cfg.cam_lo;
    h->cam_hi = g_jsr_cfg.cam_hi;
}
