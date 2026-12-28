/* Import only the output of a private, unpaired knot worker. The DSP
 * finishes before DONE. The presenting command returns the buffer to
 * FOREIGN. The SR thread waits for that batch (timeline or full fence)
 * before the worker is allowed to overwrite the packet.
 * The input planes are still double buffered and written independently. */
#pragma once
#define ZSR_KNOT_BUFFER 1
#include "vk_linear_dmabuf.h"

static uint32_t g_knot_family = VK_QUEUE_FAMILY_IGNORED;
static struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceSize offset;
} g_knot_packet;

void vkp_effects_knot_buffer(uint32_t family, PFN_vkGetPhysicalDeviceExternalBufferProperties query) {
    g_knot_family = VK_QUEUE_FAMILY_IGNORED;
    if (!query || !g_vk.GetMemoryFdPropertiesKHR) return;
    VkPhysicalDeviceExternalBufferInfo info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
    VkExternalBufferProperties props = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
    query(g_pd, &info, &props);
    if (props.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)
        g_knot_family = family;
}

static void jsr_knot_buffer_destroy(void) {
    if (g_knot_packet.buffer) g_vk.DestroyBuffer(g_dev, g_knot_packet.buffer, NULL);
    if (g_knot_packet.memory) g_vk.FreeMemory(g_dev, g_knot_packet.memory, NULL);
    memset(&g_knot_packet, 0, sizeof(g_knot_packet));
}

/* Called once on READY. Consume fd even on failure. Never replace an
 * import under a recorded command. On reconnection use the staging
 * buffers until the next geometry change has drained the device. */
static int jsr_knot_import(int fd, const struct zsr_npu_msg *layout) {
    const VkExternalMemoryHandleTypeFlagBits dma = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    struct stat st;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkMemoryFdPropertiesKHR props = {.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    if (g_knot_family == VK_QUEUE_FAMILY_IGNORED || g_knot_packet.buffer ||
        layout->side != ZSR_KNOTS || layout->raw_out_off % 4 ||
        fstat(fd, &st) || st.st_size <= 0 || (uint64_t)st.st_size < layout->mem_size ||
        st.st_size > (81u << 20) || g_vk.GetMemoryFdPropertiesKHR(g_dev, dma, fd, &props) != VK_SUCCESS)
        goto fail;
    VkExternalMemoryBufferCreateInfo ext = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, .handleTypes = dma};
    VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &ext,
        .size = layout->mem_size, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    if (g_vk.CreateBuffer(g_dev, &info, NULL, &buffer) != VK_SUCCESS) {
        close(fd);
        return 0;
    }
    VkMemoryRequirements req;
    g_vk.GetBufferMemoryRequirements(g_dev, buffer, &req);
    int index = memtype(req.memoryTypeBits & props.memoryTypeBits, 0);
    if (index < 0 || req.size > (VkDeviceSize)st.st_size) goto fail;
    VkImportMemoryFdInfoKHR import = {
        .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, .handleType = dma, .fd = fd};
    VkMemoryDedicatedAllocateInfo dedicated = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .pNext = &import, .buffer = buffer};
    VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &dedicated, .allocationSize = (VkDeviceSize)st.st_size, .memoryTypeIndex = (uint32_t)index};
    if (g_vk.AllocateMemory(g_dev, &alloc, NULL, &memory) != VK_SUCCESS) {
        memory = VK_NULL_HANDLE;
        goto fail;
    }
    fd = -1; /* successful import transfers ownership to Vulkan */
    if (g_vk.BindBufferMemory(g_dev, buffer, memory, 0) != VK_SUCCESS) goto fail;
    g_knot_packet.buffer = buffer;
    g_knot_packet.memory = memory;
    g_knot_packet.offset = layout->raw_out_off;
    return 1;
fail:
    if (fd >= 0) close(fd);
    if (buffer) g_vk.DestroyBuffer(g_dev, buffer, NULL);
    if (memory) g_vk.FreeMemory(g_dev, memory, NULL);
    return 0;
}

static void jsr_knot_ownership(VkCommandBuffer cmd, int acquire) {
    VkBufferMemoryBarrier transfer = vkp_linear_dmabuf_ownership(
        g_knot_packet.buffer, g_knot_family, VK_ACCESS_TRANSFER_READ_BIT, acquire);
    g_vk.CmdPipelineBarrier(cmd,
        acquire ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT,
        acquire ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        0, 0, NULL, 1, &transfer, 0, NULL);
}
