/* No Vulkan loader. Exercise the production split, including partial submission. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <vulkan/vulkan.h>

enum fail_at { NONE, FENCE, ALLOC, BUSY, RESET_CMD, BEGIN, END_FIRST, END_TAIL,
               RESET_FENCES, SUBMIT_FIRST, SUBMIT_TAIL };
static enum fail_at fail;
enum kick_fault { ORDINARY, PLAIN, OVERLAP, EXTRA_ALLOC, EXTRA_BEGIN, EXTRA_END, EXTRA_SUBMIT,
                  FIRST_END, FIRST_RESET, FIRST_SUBMIT, LAST_END, LAST_RESET, LAST_SUBMIT };
static enum kick_fault kick;
static const VkCommandBuffer motion = (VkCommandBuffer)8;
static unsigned motions, motion_submits;
static unsigned allocs, destroyed, barriers, checked, ends, submits;
static const VkCommandBuffer first = (VkCommandBuffer)1, tail = (VkCommandBuffer)2;
static const VkFence ready = (VkFence)3, full = (VkFence)4;
static const VkDevice device = (VkDevice)5;
static const VkCommandPool pool = (VkCommandPool)6;
static const VkQueue queue = (VkQueue)7;
static const VkSemaphore sem = (VkSemaphore)12;
static int expect_wait;

static VkResult create(VkDevice d, const VkFenceCreateInfo *info,
                       const VkAllocationCallbacks *cb, VkFence *out) {
    assert(d == device && !cb && info->flags == VK_FENCE_CREATE_SIGNALED_BIT);
    *out = fail == FENCE ? (VkFence)99 : ready;
    return fail == FENCE ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
}
static void destroy(VkDevice d, VkFence fence, const VkAllocationCallbacks *cb) {
    assert(d == device && fence == ready && !cb);
    ++destroyed;
}
static VkResult allocate(VkDevice d, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out) {
    assert(d == device && info->commandPool == pool && info->level == VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    assert(info->commandBufferCount == 1);
    if (++allocs > 1 && kick) {
        *out = kick == EXTRA_ALLOC ? (VkCommandBuffer)99 : motion;
        return kick == EXTRA_ALLOC ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
    }
    *out = fail == ALLOC ? (VkCommandBuffer)99 : tail;
    return fail == ALLOC ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static VkResult check(VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t ns) {
    assert(d == device && n == 2 && f[0] == full && f[1] == ready && all && !ns);
    ++checked;
    return fail == BUSY ? VK_TIMEOUT : VK_SUCCESS;
}
static VkResult reset_cmd(VkCommandBuffer cmd, VkCommandBufferResetFlags flags) {
    if (kick && cmd == motion) return VK_SUCCESS;
    assert(cmd == tail && !flags && checked > barriers);
    return fail == RESET_CMD ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static VkResult begin(VkCommandBuffer cmd, const VkCommandBufferBeginInfo *info) {
    if (kick && cmd == motion) return kick == EXTRA_BEGIN ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
    assert(cmd == tail && info->flags == VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
    return fail == BEGIN ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static void barrier(VkCommandBuffer cmd, VkPipelineStageFlags from, VkPipelineStageFlags to,
                    VkDependencyFlags flags, uint32_t n, const VkMemoryBarrier *b,
                    uint32_t nb, const VkBufferMemoryBarrier *buf,
                    uint32_t ni, const VkImageMemoryBarrier *img) {
    assert((cmd == first || (kick && cmd == motion)) && from == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT && to == from);
    assert(!flags && n == 1 && b->srcAccessMask == VK_ACCESS_MEMORY_WRITE_BIT);
    assert(b->dstAccessMask == (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT));
    assert(!nb && !buf && !ni && !img);
    ++barriers;
}
static VkResult end(VkCommandBuffer cmd) {
    if (kick) {
        if (cmd == motion) {
            assert(ends == 1 && motions == 1);
            return kick == EXTRA_END ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
        }
        assert(cmd == (ends ? tail : first));
        ++ends;
        if (kick == (cmd == first ? FIRST_END : LAST_END)) return VK_ERROR_OUT_OF_HOST_MEMORY;
        return VK_SUCCESS;
    }
    assert(cmd == (ends ? tail : first));
    ++ends;
    return fail == (cmd == first ? END_FIRST : END_TAIL) ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static VkResult reset_fences(VkDevice d, uint32_t n, const VkFence *f) {
    if (kick) {
        assert(d == device && n == 1 && *f == (ends == 1 ? ready : full));
        if (kick == (*f == ready ? FIRST_RESET : LAST_RESET)) return VK_ERROR_OUT_OF_HOST_MEMORY;
        return VK_SUCCESS;
    }
    assert(d == device && n == 2 && f[0] == ready && f[1] == full && ends == 2);
    return fail == RESET_FENCES ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static VkResult submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence fence) {
    if (expect_wait) {
        assert(fence == full && s->waitSemaphoreCount == 1 && *s->pWaitSemaphores == sem);
        assert(*s->pWaitDstStageMask == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        const VkTimelineSemaphoreSubmitInfo *t = s->pNext;
        assert(t && t->sType == VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO);
        assert(t->waitSemaphoreValueCount == 1 && *t->pWaitSemaphoreValues == 92);
    } else assert(!s->waitSemaphoreCount && !s->pNext);
    if (kick) {
        assert(q == queue && n == 1 && s->commandBufferCount == 1);
        if (*s->pCommandBuffers == motion) {
            assert(!fence && submits == 1 && motions == 1 && !motion_submits);
            ++motion_submits;
            return kick == EXTRA_SUBMIT ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
        }
        assert(*s->pCommandBuffers == (submits ? tail : first) && fence == (submits ? full : ready));
        ++submits;
        return kick == (fence == ready ? FIRST_SUBMIT : LAST_SUBMIT) ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
    }
    assert(q == queue && n == 1 && s->commandBufferCount == 1 && ends == 2);
    assert(*s->pCommandBuffers == (submits ? tail : first) && fence == (submits ? full : ready));
    ++submits;
    return fail == (fence == ready ? SUBMIT_FIRST : SUBMIT_TAIL) ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}

static const struct {
    PFN_vkCreateFence CreateFence;
    PFN_vkDestroyFence DestroyFence;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkWaitForFences WaitForFences;
    PFN_vkResetCommandBuffer ResetCommandBuffer;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkResetFences ResetFences;
    PFN_vkQueueSubmit QueueSubmit;
} g_vk = {create, destroy, allocate, check, reset_cmd, begin, barrier, end, reset_fences, submit};

#include "../../compositor/zero_fold.h"

static void record_motion(VkCommandBuffer cmd) {
    assert(cmd == motion && !motions && submits == 1);
    ++motions;
}

static void exercise_current(void) {
    for (int i = PLAIN; i <= LAST_SUBMIT; ++i) {
        kick = (enum kick_fault)i;
        expect_wait = 0;
        fail = NONE;
        allocs = destroyed = barriers = checked = ends = submits = motions = motion_submits = 0;
        struct zero_fold_slot slot = {0};
        struct zero_fold_pass split = {0};
        assert(zero_fold_begin(device, pool, &slot, full, &split, first) == tail);
        uint64_t reader = 0;
        assert(!zero_fold_wait(&split, tail, sem, 92, 32, &reader));
        int unsettled = 0;
        VkResult rc = zero_fold_kick(device, queue, pool, &slot, &split, &unsettled,
                                     kick == PLAIN ? NULL : record_motion);
        int early_failure = kick >= FIRST_END && kick <= FIRST_SUBMIT;
        int motion_failure = kick == EXTRA_END || kick == EXTRA_SUBMIT;
        assert((rc != VK_SUCCESS) == (early_failure || motion_failure));
        assert(unsettled == !early_failure && split.sent == (rc == VK_SUCCESS ? 1 : -1));
        assert(zero_fold_kick(device, queue, pool, &slot, &split, &unsettled, NULL) != VK_SUCCESS);
        if (kick == EXTRA_ALLOC) assert(!slot.motion);
        if (rc == VK_SUCCESS) {
            assert(motions == (kick == OVERLAP || kick >= LAST_END));
            assert(motion_submits == motions);
            assert(submits == 1 && ends == 1);
            assert(!zero_fold_wait(&split, first, sem, 92, 32, &reader));
            assert(!zero_fold_wait(&split, tail, sem, 0, 32, &reader));
            assert(!zero_fold_wait(&split, tail, VK_NULL_HANDLE, 92, 32, &reader));
            assert(!reader && !split.host_signal && !split.host_value);
            if (kick != PLAIN) {
                expect_wait = 1;
                assert(zero_fold_wait(&split, tail, sem, 92, 32, &reader));
                assert(!zero_fold_wait(&split, tail, sem, 93, 33, &reader));
                assert(reader == 32);
            }
            rc = zero_fold_submit(device, queue, &split, full, &unsettled);
            assert((rc == VK_SUCCESS) == (kick < LAST_END));
            assert(unsettled && ends == 2);
            assert(submits == ((kick == LAST_END || kick == LAST_RESET) ? 1u : 2u));
        } else {
            assert(zero_fold_submit(device, queue, &split, full, &unsettled) != VK_SUCCESS);
        }
        zero_fold_destroy(device, &slot);
        assert(destroyed == 1 && !slot.motion);
    }
}

static uint32_t api;
static int probes;
static void props(VkPhysicalDevice pd, VkPhysicalDeviceProperties *out) {
    (void)pd;
    out->apiVersion = api;
}
static void query(VkPhysicalDevice pd, VkPhysicalDeviceFeatures2 *out) {
    (void)pd;
    assert(out->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
    VkPhysicalDeviceVulkan12Features *v12 = out->pNext;
    assert(v12->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
    v12->timelineSemaphore = ++probes > 1;
}
static void exercise_features(void) {
    struct zero_fold_features f;
    VkPhysicalDeviceVulkan13Features v13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features v12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = &v13, .vulkanMemoryModel = VK_TRUE};
    VkPhysicalDeviceFeatures2 root = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    const VkPhysicalDevice pd = (VkPhysicalDevice)17;
    assert(!zero_fold_timeline(&f, NULL, pd, props, query));
    assert(!zero_fold_timeline(&f, &root, pd, props, query));
    root.pNext = &v12;
    api = VK_API_VERSION_1_1;
    assert(!zero_fold_timeline(&f, &root, pd, props, query));
    api = VK_API_VERSION_1_2;
    assert(!zero_fold_timeline(&f, &root, pd, props, NULL) && !probes);
    assert(!zero_fold_timeline(&f, &root, pd, props, query) && probes == 1);
    assert(zero_fold_timeline(&f, &root, pd, props, query) && probes == 2);
    assert(v12.timelineSemaphore == VK_FALSE && root.pNext == &v12);
    assert(f.root.pNext == &f.v12 && f.v12.timelineSemaphore && f.v12.vulkanMemoryModel);
    assert(f.v12.pNext == &v13 && !zero_fold_timeline(&f, &f.root, pd, props, query));
}

int main(void) {
    exercise_features();
    for (int i = NONE; i <= SUBMIT_TAIL; ++i) {
        fail = (enum fail_at)i;
        allocs = destroyed = barriers = checked = ends = submits = 0;
        struct zero_fold_slot slot = {0};
        struct zero_fold_pass split = {0};
        assert(zero_fold_begin(device, pool, &slot, VK_NULL_HANDLE, &split, first) == first);
        assert(!allocs && !split.first);
        VkCommandBuffer draw = zero_fold_begin(device, pool, &slot, full, &split, first);
        if (fail >= FENCE && fail <= BEGIN) {
            assert(draw == first && !split.first && !barriers);
            if (fail == BUSY) {
                /* A busy flight can be retried without waiting or allocating again. */
                fail = NONE;
                assert(!slot.disabled && checked == 1);
                assert(zero_fold_begin(device, pool, &slot, full, &split, first) == tail);
                assert(allocs == 1 && checked == 2);
            } else {
                assert(slot.disabled);
                assert(zero_fold_begin(device, pool, &slot, full, &split, first) == first);
                assert(allocs == (fail != FENCE));
                if (fail == FENCE || fail == ALLOC) assert(!slot.ready && !slot.tail);
            }
        } else {
            assert(draw == tail && split.first == first && split.ready == ready);
            assert(zero_fold_begin(device, pool, &slot, full, &split, draw) == draw);
            assert(allocs == 1 && barriers == 1 && checked == 1);
            int unsettled = 0;
            VkResult result = zero_fold_submit(device, queue, &split, full, &unsettled);
            assert((result == VK_SUCCESS) == (fail == NONE));
            assert(unsettled == (fail == NONE || fail == SUBMIT_TAIL));
            assert(submits == (unsettled ? 2u : fail == SUBMIT_FIRST));
        }
        zero_fold_destroy(device, &slot);
        zero_fold_destroy(device, &slot);
        assert(destroyed == (i != FENCE) && !slot.disabled && !slot.tail && !slot.ready);
    }
    exercise_current();
    puts("PASS delayed and current fold allocation, retirement, command and partial-submit failures");
}
