/* Optional post-only registration. Keep its output in the same two banks
 * as the accumulator, so a discarded recording cannot advance it. */
#include "jsr_register_comp.h"
/* The fourth column carries diagnostic votes. Older register images were 3x3. */
#define JSR_HAS_POST_EVIDENCE 1

static struct {
    VkPipeline pipe;
    VkPipelineLayout layout;
    VkDescriptorSetLayout sets;
    VkDescriptorPool pool;
    VkDescriptorSet bank[2];
} g_jsr_reg;

static void jsr_registration_release(void) {
    if (g_jsr_reg.pool) g_vk.DestroyDescriptorPool(g_dev, g_jsr_reg.pool, NULL);
    if (g_jsr_reg.pipe) g_vk.DestroyPipeline(g_dev, g_jsr_reg.pipe, NULL);
    if (g_jsr_reg.layout) g_vk.DestroyPipelineLayout(g_dev, g_jsr_reg.layout, NULL);
    if (g_jsr_reg.sets) g_vk.DestroyDescriptorSetLayout(g_dev, g_jsr_reg.sets, NULL);
    memset(&g_jsr_reg, 0, sizeof(g_jsr_reg));
}

/* The prepared and live pipelines must use the same bindings and push range.
 * The caller releases any successfully created objects after a later failure. */
static int jsr_registration_layout(VkDescriptorSetLayout *sets, VkPipelineLayout *layout,
                                   VkDescriptorSetLayoutBinding b[7]) {
    VkDescriptorSetLayout set;
    VkPipelineLayout pl_handle;
    for (uint32_t i = 0; i < 7; ++i)
        b[i] = (VkDescriptorSetLayoutBinding){
            i, i == 4 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
            VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo db = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 7, .pBindings = b};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &db, NULL, &set) != VK_SUCCESS) return 0;
    *sets = set;
    VkPushConstantRange pc = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 32};
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = 1,
                                     .pSetLayouts = &set,
                                     .pushConstantRangeCount = 1,
                                     .pPushConstantRanges = &pc};
    if (g_vk.CreatePipelineLayout(g_dev, &pl, NULL, &pl_handle) != VK_SUCCESS) return 0;
    *layout = pl_handle;
    return 1;
}

static int jsr_registration_open(struct jsr_acc_images *m) {
    const VkFormat f = VK_FORMAT_R16G16B16A16_SFLOAT;
    if (!jsr_compute_available() || !jsr_format_supports(f, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) return 0;
    for (int i = 0; i < 2; ++i)
        if (jsr_img_create(&m->reg[i], 4, 3, f,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                               VK_IMAGE_USAGE_SAMPLED_BIT) != 0)
            return 0;
    VkDescriptorSetLayoutBinding b[7];
    if (!jsr_registration_layout(&g_jsr_reg.sets, &g_jsr_reg.layout, b)) return 0;
    g_jsr_reg.pipe =
        jsr_compute_pipeline(jsr_register_code, sizeof(jsr_register_code), g_jsr_reg.layout, "zero_register", NULL);
    if (!g_jsr_reg.pipe) return 0;
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 12},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}};
    VkDescriptorPoolCreateInfo pi = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = ps};
    if (g_vk.CreateDescriptorPool(g_dev, &pi, NULL, &g_jsr_reg.pool) != VK_SUCCESS) return 0;
    for (int w = 0; w < 2; ++w) {
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                          .descriptorPool = g_jsr_reg.pool,
                                          .descriptorSetCount = 1,
                                          .pSetLayouts = &g_jsr_reg.sets};
        if (g_vk.AllocateDescriptorSets(g_dev, &ai, &g_jsr_reg.bank[w]) != VK_SUCCESS) return 0;
        const struct jsr_img *src[7] = {&m->tile[w], &m->fine, &m->phase[w], &m->reg[!w],
                                        &m->reg[w], &m->green[w], &m->tile[!w]};
        VkDescriptorImageInfo im[7];
        VkWriteDescriptorSet updates[7];
        for (int k = 0; k < 7; ++k) {
            im[k] =
                (VkDescriptorImageInfo){k == 4 ? VK_NULL_HANDLE : g_sampler, src[k]->view,
                                        k == 4 ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            updates[k] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                                .dstSet = g_jsr_reg.bank[w],
                                                .dstBinding = (uint32_t)k,
                                                .descriptorCount = 1,
                                                .descriptorType = b[k].descriptorType,
                                                .pImageInfo = &im[k]};
        }
        g_vk.UpdateDescriptorSets(g_dev, 7, updates, 0, NULL);
    }
    return 1;
}

static void jsr_register_motion(VkCommandBuffer cmd, int w, const struct pc_acc *pc, int valid, int continuous) {
    const VkPipelineStageFlags reads = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkImage dst = g_acc.i.reg[w].img;
    const float args[8] = {pc->size[0], pc->size[1], pc->size[2], pc->size[3], (float)valid,
                           pc->jit[0], pc->jit[1], (float)continuous};
    barrier(cmd, dst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, reads,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT);
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_jsr_reg.pipe);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_jsr_reg.layout, 0, 1, &g_jsr_reg.bank[w], 0,
                               NULL);
    g_vk.CmdPushConstants(cmd, g_jsr_reg.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(args), args);
    g_vk_cmd_dispatch(cmd, 1, 1, 1);
    barrier(cmd, dst, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, reads, VK_ACCESS_SHADER_READ_BIT);
}
