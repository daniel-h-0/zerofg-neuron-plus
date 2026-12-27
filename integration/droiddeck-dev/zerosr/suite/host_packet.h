/* Exercise import and cleanup without a physical DMA-BUF. Only the
 * entry points below are fakes. The fixture still owns the Vulkan device. */
#pragma once
#include <fcntl.h>

enum packet_failure { PACKET_NONE, PACKET_UNSUPPORTED, PACKET_FD, PACKET_CREATE,
                      PACKET_SHORT, PACKET_HEAP, PACKET_ALLOC, PACKET_BIND };
static enum packet_failure packet_failure;
static int packet_buffers, packet_allocations, packet_handoffs;
#define PACKET_BUF ((VkBuffer)(uintptr_t)42)
#define PACKET_MEM ((VkDeviceMemory)(uintptr_t)43)

static void packet_query(VkPhysicalDevice pd, const VkPhysicalDeviceExternalBufferInfo *p,
                         VkExternalBufferProperties *out) {
    assert(pd == g_pd && p->handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    assert(p->usage == VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (packet_failure != PACKET_UNSUPPORTED)
        out->externalMemoryProperties.externalMemoryFeatures = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
}

static VkResult packet_fd(VkDevice dev, VkExternalMemoryHandleTypeFlagBits type,
                          int fd, VkMemoryFdPropertiesKHR *out) {
    assert(dev == g_dev && type == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT && fd >= 0);
    out->memoryTypeBits = packet_failure == PACKET_HEAP ? 2 : 1;
    return packet_failure == PACKET_FD ? VK_ERROR_INVALID_EXTERNAL_HANDLE : VK_SUCCESS;
}

static VkResult packet_create(VkDevice dev, const VkBufferCreateInfo *info,
                              const VkAllocationCallbacks *allocator, VkBuffer *out) {
    assert(dev == g_dev && !allocator && info->size == 20480 && info->usage == VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    const VkExternalMemoryBufferCreateInfo *ext = info->pNext;
    assert(ext->handleTypes == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    if (packet_failure == PACKET_CREATE) return VK_ERROR_OUT_OF_HOST_MEMORY;
    ++packet_buffers;
    *out = PACKET_BUF;
    return VK_SUCCESS;
}

static void packet_destroy(VkDevice dev, VkBuffer buffer, const VkAllocationCallbacks *allocator) {
    assert(dev == g_dev && !allocator && buffer == PACKET_BUF && packet_buffers == 1);
    --packet_buffers;
}

static void packet_requirements(VkDevice dev, VkBuffer buffer, VkMemoryRequirements *out) {
    assert(dev == g_dev && buffer == PACKET_BUF);
    *out = (VkMemoryRequirements){.size=packet_failure == PACKET_SHORT ? 24576 : 20480, .memoryTypeBits=1};
}

static VkResult packet_allocate(VkDevice dev, const VkMemoryAllocateInfo *info,
                                const VkAllocationCallbacks *allocator, VkDeviceMemory *out) {
    assert(dev == g_dev && !allocator && info->memoryTypeIndex == 0 && info->allocationSize == 20480);
    const VkMemoryDedicatedAllocateInfo *dedicated = info->pNext;
    const VkImportMemoryFdInfoKHR *input = dedicated->pNext;
    assert(dedicated->buffer == PACKET_BUF && input->handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
    if (packet_failure == PACKET_ALLOC) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    assert(!close(input->fd));
    ++packet_allocations;
    *out = PACKET_MEM;
    return VK_SUCCESS;
}

static void packet_free(VkDevice dev, VkDeviceMemory memory, const VkAllocationCallbacks *allocator) {
    assert(dev == g_dev && !allocator && memory == PACKET_MEM && !packet_buffers && packet_allocations == 1);
    --packet_allocations;
}

static VkResult packet_bind(VkDevice dev, VkBuffer buf, VkDeviceMemory mem, VkDeviceSize offset) {
    assert(dev == g_dev && buf == PACKET_BUF && mem == PACKET_MEM && !offset);
    return packet_failure == PACKET_BIND ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
}

static void packet_barrier(VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                           VkDependencyFlags flags, uint32_t nm, const VkMemoryBarrier *memory,
                           uint32_t nb, const VkBufferMemoryBarrier *barrier,
                           uint32_t ni, const VkImageMemoryBarrier *image) {
    assert(!cmd && !flags && !nm && !memory && nb == 1 && !ni && !image);
    int acquire = !packet_handoffs++;
    assert(barrier->buffer == PACKET_BUF && !barrier->offset && barrier->size == VK_WHOLE_SIZE);
    assert(src == (acquire ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT));
    assert(dst == (acquire ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT));
    assert(barrier->srcQueueFamilyIndex == (acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : 7));
    assert(barrier->dstQueueFamilyIndex == (acquire ? 7 : VK_QUEUE_FAMILY_FOREIGN_EXT));
    assert(barrier->srcAccessMask == (acquire ? 0 : VK_ACCESS_TRANSFER_READ_BIT));
    assert(barrier->dstAccessMask == (acquire ? VK_ACCESS_TRANSFER_READ_BIT : 0));
}

static void test_knot_import(void) {
    const struct vk_api driver = g_vk;
    g_vk.GetMemoryFdPropertiesKHR = packet_fd;
    g_vk.CreateBuffer = packet_create;
    g_vk.DestroyBuffer = packet_destroy;
    g_vk.GetBufferMemoryRequirements = packet_requirements;
    g_vk.AllocateMemory = packet_allocate;
    g_vk.BindBufferMemory = packet_bind;
    g_vk.FreeMemory = packet_free;
    g_vk.CmdPipelineBarrier = packet_barrier;
    const struct zsr_npu_msg layout = {.side=ZSR_KNOTS, .raw_out_off=4096, .mem_size=20480};
    FILE *f = tmpfile();
    assert(f && !ftruncate(fileno(f), 20480));
    packet_handoffs = 0;
    for (packet_failure = PACKET_NONE; packet_failure <= PACKET_BIND; packet_failure++) {
        vkp_effects_knot_buffer(7, packet_query);
        int fd = dup(fileno(f));
        assert(fd >= 0);
        assert(jsr_knot_import(fd, &layout) == (packet_failure == PACKET_NONE));
        assert(fcntl(fd, F_GETFD) < 0 && errno == EBADF);
        if (packet_failure == PACKET_NONE) {
            assert(g_knot_packet.offset == 4096);
            jsr_knot_ownership(VK_NULL_HANDLE, 1);
            jsr_knot_ownership(VK_NULL_HANDLE, 0);
            assert(packet_handoffs == 2);
            fd = dup(fileno(f));
            assert(fd >= 0 && !jsr_knot_import(fd, &layout));
            assert(fcntl(fd, F_GETFD) < 0 && errno == EBADF);
            assert(g_knot_packet.buffer == PACKET_BUF);
        } else assert(!g_knot_packet.buffer && !g_knot_packet.memory);
        jsr_knot_buffer_destroy();
        assert(!packet_buffers && !packet_allocations);
    }
    fclose(f);
    g_vk = driver;
    vkp_effects_knot_buffer(0, NULL);
    assert(g_knot_family == VK_QUEUE_FAMILY_IGNORED);
    puts("PASS private knot buffer import, ownership and fallback");
}
