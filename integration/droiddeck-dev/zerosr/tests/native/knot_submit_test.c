/* One queue submission, two batches. Inject Vulkan failures without a driver. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <vulkan/vulkan.h>

static const VkDevice dev = (VkDevice)1;
static const VkCommandPool pool = (VkCommandPool)2;
static const VkCommandBuffer first = (VkCommandBuffer)3, tail = (VkCommandBuffer)4;
static const VkQueue queue = (VkQueue)5;
static const VkSemaphore ready = (VkSemaphore)6, acquire = (VkSemaphore)7, present = (VkSemaphore)8;
static const VkFence full = (VkFence)9;
static const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
enum fault { NONE, LOOKUP, CREATE, ALLOC, RESET, BEGIN, END, SUBMIT, TIMEOUT };
static enum fault fail;
static unsigned int creates, destroys, barriers, submits, waits;
static uint64_t expected;
static const VkSubmitInfo *original;

static VkResult wait_for(VkDevice d, const VkSemaphoreWaitInfo *info, uint64_t timeout) {
    assert(d == dev && timeout && timeout < 100000000);
    assert(info->sType == VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO && info->semaphoreCount == 1);
    assert(*info->pSemaphores == ready && *info->pValues == expected);
    ++waits;
    return fail == TIMEOUT ? VK_TIMEOUT : VK_SUCCESS;
}

static PFN_vkVoidFunction lookup(VkDevice d, const char *name) {
    assert(d == dev && !strcmp(name, "vkWaitSemaphores"));
    return fail == LOOKUP ? NULL : (PFN_vkVoidFunction)wait_for;
}

static VkResult create(VkDevice d, const VkSemaphoreCreateInfo *info,
                       const VkAllocationCallbacks *cb, VkSemaphore *out) {
    assert(d == dev && !cb && info->sType == VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    const VkSemaphoreTypeCreateInfo *type = info->pNext;
    assert(type->sType == VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO &&
           type->semaphoreType == VK_SEMAPHORE_TYPE_TIMELINE && !type->initialValue);
    *out = (VkSemaphore)10; /* invalid on failure */
    if (fail == CREATE) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    ++creates;
    *out = ready;
    return VK_SUCCESS;
}

static void destroy(VkDevice d, VkSemaphore sem, const VkAllocationCallbacks *cb) {
    assert(d == dev && sem == ready && !cb);
    ++destroys;
}

static VkResult allocate(VkDevice d, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out) {
    assert(d == dev && info->commandPool == pool && info->level == VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    assert(info->commandBufferCount == 1);
    *out = tail;
    return fail == ALLOC ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
}

static VkResult reset(VkCommandBuffer c, VkCommandBufferResetFlags flags) {
    assert(c == tail && !flags);
    return fail == RESET ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}

static VkResult begin(VkCommandBuffer c, const VkCommandBufferBeginInfo *info) {
    assert(c == tail && info->flags == VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
    return fail == BEGIN ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}

static void barrier(VkCommandBuffer c, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                    VkDependencyFlags flags, uint32_t count, const VkMemoryBarrier *memory,
                    uint32_t buffers, const VkBufferMemoryBarrier *buffer,
                    uint32_t images, const VkImageMemoryBarrier *image) {
    assert(c == first && src == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT && dst == src && !flags);
    assert(count == 1 && memory->srcAccessMask == VK_ACCESS_MEMORY_WRITE_BIT &&
           (memory->dstAccessMask & VK_ACCESS_MEMORY_READ_BIT));
    assert(!buffers && !buffer && !images && !image);
    ++barriers;
}

static VkResult end(VkCommandBuffer c) {
    assert(c == first);
    return fail == END ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}

static VkResult submit(VkQueue q, uint32_t count, const VkSubmitInfo *batch, VkFence fence) {
    assert(q == queue && fence == full);
    ++submits;
    if (count == 1) {
        assert(batch == original);
        return VK_SUCCESS;
    }
    assert(count == 2 && batch[0].commandBufferCount == 1 && batch[1].commandBufferCount == 1);
    assert(*batch[0].pCommandBuffers == first && *batch[1].pCommandBuffers == tail);
    assert(batch[0].waitSemaphoreCount == original->waitSemaphoreCount && !batch[1].waitSemaphoreCount);
    const VkTimelineSemaphoreSubmitInfo *info = batch[0].pNext;
    assert(info->sType == VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO && !batch[1].pNext);
    assert(info->waitSemaphoreValueCount == batch[0].waitSemaphoreCount);
    if (batch[0].waitSemaphoreCount)
        assert(*batch[0].pWaitSemaphores == acquire && *batch[0].pWaitDstStageMask == stage);
    assert(batch[0].signalSemaphoreCount == 1 && *batch[0].pSignalSemaphores == ready);
    assert(info->signalSemaphoreValueCount == 1 && *info->pSignalSemaphoreValues == expected);
    assert(batch[1].signalSemaphoreCount == original->signalSemaphoreCount);
    if (batch[1].signalSemaphoreCount) assert(*batch[1].pSignalSemaphores == present);
    return fail == SUBMIT ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}

static struct {
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr;
    PFN_vkCreateSemaphore CreateSemaphore;
    PFN_vkDestroySemaphore DestroySemaphore;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkResetCommandBuffer ResetCommandBuffer;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkQueueSubmit QueueSubmit;
} g_vk = {lookup, create, destroy, allocate, reset, begin, barrier, end, submit};
#include "../../compositor/zsr_knot_submit.h"

int main(void) {
    struct zsr_knot_queue q = {0};
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
        .pCommandBuffers = &first};
    original = &si;
    assert(!zsr_knot_split(dev, NULL, first) && !zsr_knot_split(dev, &q, first));
    assert(zsr_knot_submit(queue, &q, &si, full) == VK_SUCCESS && submits == 1);
    q.pool = pool;
    g_vk.GetDeviceProcAddr = NULL;
    assert(!zsr_knot_split(dev, &q, first));
    g_vk.GetDeviceProcAddr = lookup;
    for (fail = LOOKUP; fail <= BEGIN; ++fail) {
        q.pool = pool;
        assert(!zsr_knot_split(dev, &q, first) && q.disabled);
        assert(!zsr_knot_split(dev, &q, first) && !q.first && !q.busy && !q.issued);
        assert(zsr_knot_tail(&q, first) == first);
        zsr_knot_queue_destroy(dev, &q);
        assert(creates == destroys && !q.ready && !q.tail);
    }
    assert(!barriers && submits == 1);
    q.pool = pool;
    fail = NONE;
    assert(zsr_knot_split(dev, &q, first));
    q.first = VK_NULL_HANDLE; /* abandoned before submission */
    assert(!q.issued && !q.busy && zsr_knot_split(dev, &q, first));
    assert(!zsr_knot_split(dev, &q, first) && barriers == 2);
    assert(zsr_knot_tail(&q, first) == tail && !zsr_knot_tail(&q, VK_NULL_HANDLE));
    assert(zsr_knot_submit(queue, &q, &si, full) != VK_SUCCESS);
    si.pCommandBuffers = &tail;
    si.pNext = &q;
    assert(zsr_knot_submit(queue, &q, &si, full) != VK_SUCCESS);
    si.pNext = NULL;
    si.waitSemaphoreCount = 2;
    assert(zsr_knot_submit(queue, &q, &si, full) != VK_SUCCESS);
    si.waitSemaphoreCount = 0;
    assert(zsr_knot_submit(queue, &q, &si, VK_NULL_HANDLE) != VK_SUCCESS);
    expected = 1;
    fail = END;
    assert(zsr_knot_submit(queue, &q, &si, full) == VK_ERROR_OUT_OF_HOST_MEMORY);
    assert(!q.busy && !q.issued && submits == 1);
    fail = SUBMIT;
    assert(zsr_knot_submit(queue, &q, &si, full) == VK_ERROR_DEVICE_LOST);
    assert(!q.busy && !q.issued && submits == 2);
    fail = NONE;
    for (unsigned mode = 0; mode < 3; ++mode) {
        q.first = VK_NULL_HANDLE;
        assert(zsr_knot_split(dev, &q, first));
        si.waitSemaphoreCount = mode != 0;
        si.pWaitSemaphores = &acquire;
        si.pWaitDstStageMask = &stage;
        si.signalSemaphoreCount = mode == 2;
        si.pSignalSemaphores = &present;
        assert(zsr_knot_submit(queue, &q, &si, full) == VK_SUCCESS);
        assert(q.busy && q.issued == expected && submits == mode + 3);
        assert(zsr_knot_submit(queue, &q, &si, full) != VK_SUCCESS);
        q.first = VK_NULL_HANDLE;
        assert(!zsr_knot_split(dev, &q, first));
        assert(zsr_knot_wait(dev, &q, q.issued));
        q.busy = 0; /* full fence */
        ++expected;
    }
    --expected;
    fail = TIMEOUT;
    assert(!zsr_knot_wait(dev, &q, q.issued) && waits == 4);
    q.issued = UINT64_MAX;
    assert(!zsr_knot_split(dev, &q, first));
    zsr_knot_queue_destroy(dev, &q);
    assert(creates == destroys);
}
