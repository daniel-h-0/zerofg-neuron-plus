/* Direct, unpaired ZeroSR. The presenter still submits one frame and
 * waits on its usual fence. Only the SR thread waits on the midpoint. */
#pragma once

struct zsr_knot_queue {
    VkCommandPool pool;
    VkCommandBuffer first, tail;
    VkSemaphore ready;
    PFN_vkWaitSemaphores wait;
    uint64_t issued;
    int busy, disabled;
};

static inline void zsr_knot_queue_destroy(VkDevice dev, struct zsr_knot_queue *q) {
    if (q->ready) g_vk.DestroySemaphore(dev, q->ready, NULL);
    *q = (struct zsr_knot_queue){0}; /* the command pool owns tail */
}

/* Called only for a device created with the timeline semaphore feature.
 * An abandoned recording has no signal. Never reuse a submitted tail
 * until the full frame has retired. */
static inline int zsr_knot_split(VkDevice dev, struct zsr_knot_queue *q, VkCommandBuffer cmd) {
    if (!q || !q->pool || !cmd || q->first || q->busy || q->disabled ||
        q->issued == UINT64_MAX || !g_vk.GetDeviceProcAddr)
        return 0;
    if (!q->tail) {
        q->wait = (PFN_vkWaitSemaphores)g_vk.GetDeviceProcAddr(dev, "vkWaitSemaphores");
        if (!q->wait) goto disable;
        const VkSemaphoreTypeCreateInfo type = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE};
        const VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
        VkSemaphore semaphore;
        if (g_vk.CreateSemaphore(dev, &si, NULL, &semaphore) != VK_SUCCESS) goto disable;
        q->ready = semaphore;
        const VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = q->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        VkCommandBuffer tail;
        if (g_vk.AllocateCommandBuffers(dev, &ai, &tail) != VK_SUCCESS) goto disable;
        q->tail = tail;
    }
    const VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    if (g_vk.ResetCommandBuffer(q->tail, 0) != VK_SUCCESS ||
        g_vk.BeginCommandBuffer(q->tail, &bi) != VK_SUCCESS) goto disable;
    /* The first batch includes the host-read barrier on the input and
     * the transfer back to FOREIGN on an imported output. Everything
     * later reads the private image, never the shared packet. */
    const VkMemoryBarrier all = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                            0, 1, &all, 0, NULL, 0, NULL);
    q->first = cmd;
    return 1;
disable:
    q->disabled = 1;
    return 0;
}

static inline VkCommandBuffer zsr_knot_tail(const struct zsr_knot_queue *q, VkCommandBuffer cmd) {
    return cmd && cmd == q->first ? q->tail : cmd;
}

/* Both direct presenters wait on at most one binary acquire semaphore.
 * Leave the present signal and full fence on the last batch. A single
 * submit keeps the luma readback and presentation together on failure. */
static inline VkResult zsr_knot_submit(VkQueue queue, struct zsr_knot_queue *q,
                                       const VkSubmitInfo *input, VkFence full) {
    if (!q->first) return g_vk.QueueSubmit(queue, 1, input, full);
    if (q->busy || !q->tail || !q->ready || input->commandBufferCount != 1 ||
        !input->pCommandBuffers || input->pCommandBuffers[0] != q->tail ||
        input->pNext || input->waitSemaphoreCount > 1 || !full)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkResult rc = g_vk.EndCommandBuffer(q->first);
    if (rc != VK_SUCCESS) return rc;
    const uint64_t next = q->issued + 1, binary = 0;
    const VkTimelineSemaphoreSubmitInfo values = {.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
        .signalSemaphoreValueCount = 1, .pSignalSemaphoreValues = &next,
        .waitSemaphoreValueCount = input->waitSemaphoreCount, .pWaitSemaphoreValues = &binary};
    const VkSubmitInfo batches[] = {
        {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .pNext = &values, .commandBufferCount = 1,
         .pCommandBuffers = &q->first, .waitSemaphoreCount = input->waitSemaphoreCount,
         .pWaitSemaphores = input->pWaitSemaphores, .pWaitDstStageMask = input->pWaitDstStageMask,
         .signalSemaphoreCount = 1, .pSignalSemaphores = &q->ready},
        {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &q->tail,
         .signalSemaphoreCount = input->signalSemaphoreCount, .pSignalSemaphores = input->pSignalSemaphores}
    };
    rc = g_vk.QueueSubmit(queue, 2, batches, full);
    if (rc == VK_SUCCESS) {
        q->issued = next;
        q->busy = 1;
    }
    return rc;
}

/* The presenter can already be recording another frame. The worker
 * receives an immutable value and holds its input slot until it is done. */
static inline int zsr_knot_wait(VkDevice dev, const struct zsr_knot_queue *q, uint64_t value) {
    const VkSemaphoreWaitInfo wi = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
        .semaphoreCount = 1, .pSemaphores = &q->ready, .pValues = &value};
    return q->wait(dev, &wi, 35000000ull) == VK_SUCCESS;
}
