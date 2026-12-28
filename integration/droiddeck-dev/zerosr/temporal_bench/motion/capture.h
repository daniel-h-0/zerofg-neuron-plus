/* Desktop replay only. The callback opens one zeroed, host-coherent
 * buffer for an output frame. A fragment writes only its own row.
 * VkCmdPipelineBarrier plus a fence precede each host read. */
static VkDescriptorPool capture_pool;
static VkBuffer capture_buffer;
static VkDeviceMemory capture_memory;
static unsigned char *capture_pixels;
static size_t capture_length;
static FILE *capture_file;

static void capture_open(int width, int height) {
    capture_length = (size_t)width * height * 44 * sizeof(uint16_t);
    NEED(width > 0 && height > 0 && capture_length <= 128 * 1024 * 1024);
    capture_file = fopen("predict.bin", "wb");
    NEED(capture_file);
    const VkDescriptorSetLayoutBinding b = {
        0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    const VkDescriptorSetLayoutCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &b};
    OK(vkCreateDescriptorSetLayout(g_dev, &ci, NULL, &capture_dsl));
    capture_pixels = host_buffer(capture_length, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &capture_buffer, &capture_memory);
    const VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
    const VkDescriptorPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &size};
    OK(vkCreateDescriptorPool(g_dev, &pool, NULL, &capture_pool));
    const VkDescriptorSetAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = capture_pool,
        .descriptorSetCount = 1, .pSetLayouts = &capture_dsl};
    OK(vkAllocateDescriptorSets(g_dev, &alloc, &capture_ds));
    const VkDescriptorBufferInfo info = {capture_buffer, 0, capture_length};
    const VkWriteDescriptorSet update = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = capture_ds,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &info};
    vkUpdateDescriptorSets(g_dev, 1, &update, 0, NULL);
}

static void capture_close(VkDevice device) {
    NEED(!fclose(capture_file));
    vkDestroyDescriptorPool(device, capture_pool, NULL);
    vkDestroyDescriptorSetLayout(device, capture_dsl, NULL);
    release_mapped_buffer(capture_buffer, capture_memory);
}
