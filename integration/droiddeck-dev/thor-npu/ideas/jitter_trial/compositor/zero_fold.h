/* Optional, presenter-owned split of a queued Neuron+ input. No allocation
 * or new synchronization for a normal frame. Include after vk_loader.h. */
#ifndef DD_ZERO_FOLD_H
#define DD_ZERO_FOLD_H

struct zero_fold_slot {
    VkCommandBuffer tail;
    VkFence ready;
    int disabled;
    VkCommandBuffer motion;
};

struct zero_fold_pass {
    VkCommandBuffer first, tail;
    VkFence ready;
    int sent; /* 0 normal split, 1 prefix already submitted, -1 submission error */
    VkSemaphore host_signal;
    uint64_t host_value;
};

/* The DD engine owns the original feature chain. Preserve every flag,
 * extension and link when adding the one optional bit. Refuse unfamiliar
 * chains rather than adding a duplicate promoted Vulkan feature. */
struct zero_fold_features {
    VkPhysicalDeviceFeatures2 root;
    VkPhysicalDeviceVulkan12Features v12;
};

static inline int zero_fold_timeline(struct zero_fold_features *copy, const void *enabled,
        VkPhysicalDevice pd, PFN_vkGetPhysicalDeviceProperties props,
        PFN_vkGetPhysicalDeviceFeatures2 query) {
    const VkPhysicalDeviceFeatures2 *root = enabled;
    if (!root || !props || !query || root->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 ||
        !root->pNext) return 0;
    const VkPhysicalDeviceVulkan12Features *v12 = root->pNext;
    if (v12->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES ||
        v12->timelineSemaphore) return 0;
    for (const VkBaseInStructure *it = v12->pNext; it; it = it->pNext)
        if (it->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES ||
            it->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) return 0;
    VkPhysicalDeviceProperties p = {0};
    props(pd, &p);
    if (p.apiVersion < VK_API_VERSION_1_2) return 0;
    VkPhysicalDeviceVulkan12Features available = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceFeatures2 f = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &available};
    query(pd, &f);
    if (!available.timelineSemaphore) return 0;
    copy->root = *root;
    copy->v12 = *v12;
    copy->root.pNext = &copy->v12;
    copy->v12.timelineSemaphore = VK_TRUE;
    return 1;
}

/* A pass that may never be submitted cannot own a future wait. */
static inline int zero_fold_wait(struct zero_fold_pass *pass, VkCommandBuffer tail,
        VkSemaphore semaphore, uint64_t value, uint64_t serial, uint64_t *reader) {
    if (pass->sent != 1 || !tail || tail != pass->tail || !semaphore || !value ||
        !serial || !reader || pass->host_signal || pass->host_value) return 0;
    pass->host_signal = semaphore;
    pass->host_value = value;
    *reader = serial;
    return 1;
}

/* A slot follows its parent's full input fence. Its command buffer is
 * allocated from the same pool and destroyed with that pool. */
static inline void zero_fold_destroy(VkDevice device, struct zero_fold_slot *slot) {
    if (slot->ready) g_vk.DestroyFence(device, slot->ready, NULL);
    *slot = (struct zero_fold_slot){0};
}

static inline VkCommandBuffer zero_fold_begin(VkDevice device, VkCommandPool pool,
        struct zero_fold_slot *slot, VkFence retired, struct zero_fold_pass *pass, VkCommandBuffer cmd) {
    if (slot->disabled || pass->first || !cmd || !retired) return cmd;
    if (!slot->tail) {
        const VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT};
        const VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        VkFence ready;
        VkCommandBuffer tail;
        if (g_vk.CreateFence(device, &fi, NULL, &ready) != VK_SUCCESS) goto disable;
        if (g_vk.AllocateCommandBuffers(device, &ai, &tail) != VK_SUCCESS) {
            g_vk.DestroyFence(device, ready, NULL);
            goto disable;
        }
        slot->tail = tail;
        slot->ready = ready;
    }
    const VkFence fences[] = {retired, slot->ready};
    if (g_vk.WaitForFences(device, 2, fences, VK_TRUE, 0) != VK_SUCCESS) return cmd;
    const VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    if (g_vk.ResetCommandBuffer(slot->tail, 0) != VK_SUCCESS ||
        g_vk.BeginCommandBuffer(slot->tail, &bi) != VK_SUCCESS) goto disable;

    /* Keep all ordinary dependencies across the split. The fold itself
     * already recorded its shader-write to host-read memory barrier. */
    const VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                            0, 1, &mb, 0, NULL, 0, NULL);
    *pass = (struct zero_fold_pass){.first = cmd, .tail = slot->tail, .ready = slot->ready};
    return slot->tail;
disable:
    slot->disabled = 1;
    return cmd;
}

/* Optional current-source path. Keep the same two input fences as Early.
 * The first fence covers only the luma fold. Any motion commands in between
 * retire with the full fence. All commands use the same queue and pool. */
static inline VkResult zero_fold_kick(VkDevice device, VkQueue queue, VkCommandPool pool,
        struct zero_fold_slot *slot, struct zero_fold_pass *pass, int *unsettled,
        void (*motion)(VkCommandBuffer)) {
    if (pass->sent || !pass->first || !pass->tail || pass->tail != slot->tail ||
        !pass->ready || pass->ready != slot->ready) return VK_ERROR_INITIALIZATION_FAILED;
    pass->sent = -1;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
        .pCommandBuffers = &pass->first};
    VkResult rc = g_vk.EndCommandBuffer(pass->first);
    if (rc == VK_SUCCESS) rc = g_vk.ResetFences(device, 1, &pass->ready);
    if (rc == VK_SUCCESS) rc = g_vk.QueueSubmit(queue, 1, &si, pass->ready);
    if (rc != VK_SUCCESS) return rc;
    *unsettled = 1;
    if (motion) {
        /* An unavailable extra command buffer leaves the camera update on
         * the tail. Once recorded, its state must be submitted or discarded. */
        const VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (!slot->motion) {
            const VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
            VkCommandBuffer fresh;
            if (g_vk.AllocateCommandBuffers(device, &ai, &fresh) == VK_SUCCESS) slot->motion = fresh;
        }
        if (slot->motion && g_vk.ResetCommandBuffer(slot->motion, 0) == VK_SUCCESS &&
            g_vk.BeginCommandBuffer(slot->motion, &bi) == VK_SUCCESS) {
            motion(slot->motion);
            const VkMemoryBarrier mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
            g_vk.CmdPipelineBarrier(slot->motion, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
            si.pCommandBuffers = &slot->motion;
            rc = g_vk.EndCommandBuffer(slot->motion);
            if (rc == VK_SUCCESS) rc = g_vk.QueueSubmit(queue, 1, &si, VK_NULL_HANDLE);
            if (rc != VK_SUCCESS) return rc;
        }
    }
    pass->sent = 1;
    return VK_SUCCESS;
}

/* Never expose the early fence to a worker until both submissions succeed.
 * If only the first one succeeds, the presenter must settle the queue before
 * reusing anything. Clearing pending work on that path would race the GPU. */
static inline VkResult zero_fold_submit(VkDevice device, VkQueue queue,
        const struct zero_fold_pass *pass, VkFence full, int *unsettled) {
    const VkFence fences[] = {pass->ready, full};
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
        .pCommandBuffers = &pass->first};
    if (pass->sent < 0 || ((pass->host_signal || pass->host_value) &&
        (!pass->sent || !pass->host_signal || !pass->host_value))) return VK_ERROR_INITIALIZATION_FAILED;
    if (pass->sent) {
        si.pCommandBuffers = &pass->tail;
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        const VkTimelineSemaphoreSubmitInfo timeline = {
            .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
            .waitSemaphoreValueCount = 1, .pWaitSemaphoreValues = &pass->host_value};
        if (pass->host_signal) {
            si.pNext = &timeline;
            si.waitSemaphoreCount = 1;
            si.pWaitSemaphores = &pass->host_signal;
            si.pWaitDstStageMask = &stage;
        }
        VkResult rc = g_vk.EndCommandBuffer(pass->tail);
        if (rc == VK_SUCCESS) rc = g_vk.ResetFences(device, 1, &full);
        if (rc == VK_SUCCESS) rc = g_vk.QueueSubmit(queue, 1, &si, full);
        if (rc == VK_SUCCESS) *unsettled = 1;
        return rc;
    }
    VkResult rc = g_vk.EndCommandBuffer(pass->first);
    if (rc == VK_SUCCESS) rc = g_vk.EndCommandBuffer(pass->tail);
    if (rc == VK_SUCCESS) rc = g_vk.ResetFences(device, 2, fences);
    if (rc == VK_SUCCESS) rc = g_vk.QueueSubmit(queue, 1, &si, pass->ready);
    if (rc != VK_SUCCESS) return rc;
    *unsettled = 1;
    si.pCommandBuffers = &pass->tail;
    return g_vk.QueueSubmit(queue, 1, &si, full);
}

#endif
