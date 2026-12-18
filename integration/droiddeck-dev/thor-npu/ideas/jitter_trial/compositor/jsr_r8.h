/* Optional direct read of HTP's folded output. The worker still copies
 * one R8 result into a coherent staging buffer. The fragment shader reads
 * it there without a CPU shuffle or a Vulkan transfer into g_res_img.
 * Desktop and GPU Grid builds do not need these shaders. */
#ifndef THOR_JSR_R8_H
#define THOR_JSR_R8_H

#include "jitter_cell_frag.h"
#include "jitter_cell_spatial_frag.h"
#include "jitter_cell_detail_frag.h"

struct jsr_r8_set {
    PFN_vkDestroyBufferView destroy_view;
    VkDescriptorSetLayout dsl;
    VkDescriptorPool pool;
    VkDescriptorSet ds[2];
    VkBufferView view[2];
    VkPipelineLayout pl;
    VkPipeline pipe[3];  /* spatial, temporal, temporal with detail */
    int active;
    uint64_t draws, conflicts;
    uint64_t reader[2];
    int cell[2];
};
static struct jsr_r8_set g_r8;
static int g_r8_slot = -1;  /* render thread only */

/* Both helpers require g_npu_mu. Publication always writes the slot opposite
 * the current answer. Repeats sample the slot chosen on the first draw even
 * if the HTP thread has since published to the other slot. Only a newer
 * source fence on that same queue proves that all repeats have retired. */
static int jsr_r8_can_write_locked(int slot, uint64_t ticket) {
    if (!g_r8.active || ticket > g_r8.reader[slot]) return 1;
    ++g_r8.conflicts;
    return 0;
}

static void jsr_r8_select_locked(int slot, uint64_t source) {
    g_r8_slot = g_r8.cell[slot] ? slot : -1;
    if (g_r8_slot >= 0) g_r8.reader[slot] = source;
}

/* Called after the worker has joined and the queue has settled, or while
 * unwinding a partial initialization before starting the worker. */
static void jsr_r8_destroy(void) {
    if (g_r8.active)
        droiddeck_log("effects", "ZeroSR direct R8 draws=%llu conflicts=%llu",
                      (unsigned long long)g_r8.draws, (unsigned long long)g_r8.conflicts);
    for (int i = 0; i < 3; ++i)
        if (g_r8.pipe[i]) g_vk.DestroyPipeline(g_dev, g_r8.pipe[i], NULL);
    if (g_r8.pl) g_vk.DestroyPipelineLayout(g_dev, g_r8.pl, NULL);
    if (g_r8.pool) g_vk.DestroyDescriptorPool(g_dev, g_r8.pool, NULL);
    if (g_r8.dsl) g_vk.DestroyDescriptorSetLayout(g_dev, g_r8.dsl, NULL);
    for (int i = 0; i < 2; ++i)
        if (g_r8.view[i]) g_r8.destroy_view(g_dev, g_r8.view[i], NULL);
    g_r8 = (struct jsr_r8_set){0};
    g_r8_slot = -1;
}

static int jsr_r8_supported(VkDeviceSize bytes) {
    if (!g_vk.GetPhysicalDeviceFormatProperties2 || !g_vk.GetPhysicalDeviceProperties ||
        !g_vk.GetDeviceProcAddr || !g_jsr_dsl) return 0;
    VkPhysicalDeviceProperties props;
    g_vk.GetPhysicalDeviceProperties(g_pd, &props);
    /* Seven existing combined images plus one uniform texel buffer. */
    if (bytes > props.limits.maxTexelBufferElements ||
        props.limits.maxBoundDescriptorSets < 2 ||
        props.limits.maxPerStageDescriptorSampledImages < 8 ||
        props.limits.maxDescriptorSetSampledImages < 8) return 0;
    VkFormatProperties2 p = {.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2};
    g_vk.GetPhysicalDeviceFormatProperties2(g_pd, VK_FORMAT_R8_UNORM, &p);
    return (p.formatProperties.bufferFeatures & VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT) != 0;
}

static int jsr_r8_init(VkDeviceSize bytes) {
    PFN_vkCreateBufferView create = (PFN_vkCreateBufferView)g_vk.GetDeviceProcAddr(g_dev, "vkCreateBufferView");
    g_r8.destroy_view = (PFN_vkDestroyBufferView)g_vk.GetDeviceProcAddr(g_dev, "vkDestroyBufferView");
    if (!create || !g_r8.destroy_view) return 0;

    /* Output handles from failed Vulkan calls are undefined. Publish each
     * handle only on success so partial cleanup owns exactly those objects. */
    for (int i = 0; i < 2; ++i) {
        VkBufferView view;
        VkBufferViewCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
            .buffer = g_npu_out_buf[i], .format = VK_FORMAT_R8_UNORM, .range = bytes};
        if (create(g_dev, &bi, NULL, &view) != VK_SUCCESS) return 0;
        g_r8.view[i] = view;
    }
    VkDescriptorSetLayout dsl;
    VkDescriptorSetLayoutBinding binding = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &binding};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &dsl) != VK_SUCCESS) return 0;
    g_r8.dsl = dsl;

    VkDescriptorPool pool;
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 2};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 2, .poolSizeCount = 1, .pPoolSizes = &size};
    if (g_vk.CreateDescriptorPool(g_dev, &pi, NULL, &pool) != VK_SUCCESS) return 0;
    g_r8.pool = pool;

    VkDescriptorSetLayout sets[2] = {dsl, dsl};
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool, .descriptorSetCount = 2, .pSetLayouts = sets};
    if (g_vk.AllocateDescriptorSets(g_dev, &ai, g_r8.ds) != VK_SUCCESS) return 0;
    for (int i = 0; i < 2; ++i) {
        VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_r8.ds[i],
            .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
            .pTexelBufferView = &g_r8.view[i]};
        g_vk.UpdateDescriptorSets(g_dev, 1, &w, 0, NULL);
    }

    VkPipelineLayout layout;
    sets[0] = g_jsr_dsl;
    VkPushConstantRange range = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .size = sizeof(struct pc_jsr)};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
    if (g_vk.CreatePipelineLayout(g_dev, &li, NULL, &layout) != VK_SUCCESS) return 0;
    g_r8.pl = layout;
    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) return 0;
    g_r8.pipe[0] = post_pipeline_for_renderpass(vert, jitter_cell_spatial_code,
        sizeof(jitter_cell_spatial_code), g_rp, "zero_cell_spatial", layout);
    /* Temporal mode changes the number of history slots and retires these
     * resources. A live detail switch alone can reuse the existing slots. */
    if (g_jsr_cfg.temporal && g_r8.pipe[0]) {
        g_r8.pipe[1] = post_pipeline_for_renderpass(vert, jitter_cell_code,
            sizeof(jitter_cell_code), g_rp, "zero_cell_temporal", layout);
        g_r8.pipe[2] = post_pipeline_for_renderpass(vert, jitter_cell_detail_code,
            sizeof(jitter_cell_detail_code), g_rp, "zero_cell_detail", layout);
    }
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    g_r8.active = g_r8.pipe[0] && (!g_jsr_cfg.temporal || (g_r8.pipe[1] && g_r8.pipe[2]));
    return g_r8.active;
}

/* Keep the existing programs for GPU Grid, misses, unsupported devices
 * and linear replies from older HTP workers. */
static void jsr_r8_bind(VkCommandBuffer cmd, int head, VkPipeline resolve, const struct pc_jsr *pc) {
    const int which = resolve == g_spatial_pipe ? 0 : resolve == g_detail_pipe ? 2 : 1;
    VkDescriptorSet ds[2] = {g_jsr_ds[head], g_r8.ds[g_r8_slot]};
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_r8.pipe[which]);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_r8.pl, 0, 2, ds, 0, NULL);
    g_vk.CmdPushConstants(cmd, g_r8.pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                          0, sizeof(*pc), pc);
    ++g_r8.draws;
}
#endif
