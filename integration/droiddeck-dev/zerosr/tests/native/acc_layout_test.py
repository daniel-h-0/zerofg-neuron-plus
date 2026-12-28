"""Exercise the real layout selection and allocation code with deterministic Vulkan faults."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2] / "compositor"
START = r"""
#include <vulkan/vulkan.h>
#include <assert.h>
#include <string.h>
#define JSR_TARGETS 5
#define JSR_HIST_N 9
#define JSR_EXTRA_VIEWS 2
#define JSR_KEEP_VIEWS queued
#define droiddeck_log(...) ((void)0)
#define jsr_format_supports(format, flags) ((flags) != 0)
#define NEXT(T) ((T)(uintptr_t)++serial)
struct jsr_img { VkImageView view; };
struct jsr_acc_cursor { int valid; };
static struct {
    int mode, verify, phase_lag, auto_flip_y, post_motion, pipeline_cache;
    float sign;
} g_jsr_cfg;
static struct { VkDescriptorSetLayout dsl; } g_zsr;
static struct { VkDevice owner; VkPipelineCache cache; } g_jsr_pipelines;
static VkDevice g_dev = (VkDevice)1;
static VkPhysicalDevice g_pd = (VkPhysicalDevice)2;
static VkDescriptorSetLayout g_dsl;
static VkSampler g_sampler = (VkSampler)3;
static VkFormat g_fx_fmt = VK_FORMAT_R8G8B8A8_UNORM;
static struct jsr_img g_jsr_hist[JSR_HIST_N], g_res_img;
static int g_jsr_slots, serial, queued, blocked, unknown, waits, attempts;
static unsigned count, max_sets;
"""

FAKES = r"""
enum failure { OK, SAMPLERS, IMAGES, SET_SAMPLERS, SET_IMAGES, RESOURCES,
    DESCRIPTORS, LAYOUT, PASS, SHADER, ANY_LAYOUT, ANY_SHADER, TARGET, POOL,
    FIRST_SET, LAST_SET, REGISTRATION, BOTH };
static enum failure fault;
static int reject(enum failure at) { return fault == at && g_acc_prog.taps == ACC_POST_TAPS; }
static int vkp_completion_unknown(void) { return unknown; }
static int vkp_framegen_wait_idle(void) { ++waits; return !blocked; }
static void props(VkPhysicalDevice pd, VkPhysicalDeviceProperties *p) {
    assert(pd == g_pd);
    ++attempts;
    *p = (VkPhysicalDeviceProperties){.limits = {
        .maxColorAttachments = 8,
        .maxPerStageDescriptorSamplers = reject(SAMPLERS) ? 13 : 16,
        .maxPerStageDescriptorSampledImages = reject(IMAGES) ? 13 : 16,
        .maxDescriptorSetSamplers = reject(SET_SAMPLERS) ? 13 : 96,
        .maxDescriptorSetSampledImages = reject(SET_IMAGES) ? 13 : 96,
        .maxPerStageResources = reject(RESOURCES) ? 17 : 128}};
}
static VkResult descriptors(VkDevice d, const VkDescriptorSetLayoutCreateInfo *i,
                            const VkAllocationCallbacks *a, VkDescriptorSetLayout *out) {
    assert(d == g_dev && !a && i->bindingCount == (unsigned)g_acc_prog.taps);
    if (reject(DESCRIPTORS) || fault == BOTH) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *out = NEXT(VkDescriptorSetLayout);
    return VK_SUCCESS;
}
static VkResult pool(VkDevice d, const VkDescriptorPoolCreateInfo *p,
                     const VkAllocationCallbacks *a, VkDescriptorPool *out) {
    assert(d == g_dev && !a && p->poolSizeCount == 1);
    assert(p->pPoolSizes->descriptorCount == p->maxSets * g_acc_prog.taps);
    if (reject(POOL)) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    max_sets = p->maxSets;
    count = 0;
    *out = NEXT(VkDescriptorPool);
    return VK_SUCCESS;
}
static VkResult allocate(VkDevice d, const VkDescriptorSetAllocateInfo *i, VkDescriptorSet *out) {
    assert(d == g_dev && i->descriptorPool == g_acc.pool && *i->pSetLayouts == g_acc_prog.dsl);
    assert(++count <= max_sets);
    if ((count == 1 && reject(FIRST_SET)) || (count == max_sets && reject(LAST_SET)))
        return VK_ERROR_OUT_OF_POOL_MEMORY;
    *out = NEXT(VkDescriptorSet);
    return VK_SUCCESS;
}
static void update(VkDevice d, unsigned n, const VkWriteDescriptorSet *w, unsigned copies,
                   const VkCopyDescriptorSet *copy) {
    assert(d == g_dev && n == 1 && !copies && !copy && w->descriptorCount == (unsigned)g_acc_prog.taps);
    for (unsigned i = 0; i < w->descriptorCount; i++) {
        const VkDescriptorImageInfo *x = &w->pImageInfo[i];
        assert(x->imageView && x->sampler == g_sampler);
        if (!g_acc_prog.post && i >= ACC_TAPS) assert(x->imageView == w->pImageInfo[0].imageView);
    }
}
static void drop(VkDevice d, VkFramebuffer fb, const VkAllocationCallbacks *a) {
    assert(!unknown && !blocked && d == g_dev && fb && !a);
}
static struct {
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout;
    PFN_vkCreateDescriptorPool CreateDescriptorPool;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
    PFN_vkDestroyFramebuffer DestroyFramebuffer;
} g_vk = {props, descriptors, pool, allocate, update, drop};
static int jsr_acc_layout(const VkDescriptorSetLayout *sets, unsigned n, VkPipelineLayout *out) {
    assert(n > 0 && n <= 3 && sets[0] == g_acc_prog.dsl);
    if (n == 3) assert(sets[1] == g_zsr.dsl && sets[2] == g_dsl);
    if (reject(n == 3 ? ANY_LAYOUT : LAYOUT)) return 0;
    *out = NEXT(VkPipelineLayout);
    return 1;
}
static int jsr_color_passes(const VkFormat *fmt, int n, unsigned flags, VkRenderPass *out) {
    (void)flags;
    if (n == 5) assert(fmt == (g_acc_prog.post ? ACC_POST_FMT : ACC_HALF_FMT));
    if (reject(PASS)) return 0;
    *out = NEXT(VkRenderPass);
    return 1;
}
static int jsr_acc_pipes(int first, int last, VkPipelineLayout layout) {
    assert(layout);
    if (reject(first == ACC_MAIN_ANY ? ANY_SHADER : SHADER)) return 0;
    for (int i = first; i <= last; ++i) g_acc_prog.pipe[i] = NEXT(VkPipeline);
    return 1;
}
static int jsr_acc_targets(VkFramebuffer *fb, VkRenderPass rp, int w, int h, int n,
                           struct jsr_img *const *images, const VkFormat *formats) {
    assert(w > 0 && h > 0 && formats && (!fb || rp));
    if (reject(TARGET)) return 0;
    if (fb) *fb = NEXT(VkFramebuffer);
    for (int i = 0; i < n; ++i) images[i]->view = NEXT(VkImageView);
    return 1;
}
static int jsr_registration_open(struct jsr_acc_images *m) {
    assert(g_acc_prog.post);
    if (reject(REGISTRATION)) return 0;
    for (int i = 0; i < 2; ++i) m->reg[i].view = NEXT(VkImageView);
    return 1;
}
static int jsr_acc_views(VkFramebuffer *fb, VkRenderPass rp, int w, int h, unsigned n,
                         const VkImageView *views) {
    assert(w && h && rp && n == 2 && views[0] && views[1]);
    *fb = NEXT(VkFramebuffer);
    return 1;
}
static void jsr_acc_release(void) {
    assert(!unknown && !blocked);
    memset(&g_acc, 0, sizeof(g_acc));
}
static void jsr_acc_destroy(void) {
    assert(!unknown && !blocked);
    memset(&g_acc_prog, 0, sizeof(g_acc_prog));
}
"""

CHECKS = r"""
static void gates(void) {
    for (int flags = 0; flags < 256; ++flags)
    for (int post = 0; post <= 1; ++post)
    for (int policy = 0; policy < 3; ++policy)
    for (int absent = 4; absent >= 0; --absent) {
        g_jsr_cfg.mode = (flags >> 2) & 3;
        g_jsr_cfg.verify = !!(flags & 2);
        g_jsr_cfg.phase_lag = flags & 16;
        g_jsr_cfg.sign = flags & 32 ? -1 : 1;
        g_jsr_cfg.auto_flip_y = !!(flags & 64);
        g_jsr_cfg.post_motion = post;
        g_jsr_cfg.pipeline_cache = policy;
        g_jsr_pipelines.owner = absent == 1 ? (VkDevice)5 : g_dev;
        g_jsr_pipelines.cache = absent == 2 ? VK_NULL_HANDLE : (VkPipelineCache)6;
        g_zsr.dsl = absent == 3 ? VK_NULL_HANDLE : (VkDescriptorSetLayout)7;
        g_dsl = absent == 4 ? VK_NULL_HANDLE : (VkDescriptorSetLayout)8;
        assert(jsr_pipeline_active() == (policy == 1 && absent != 1 && absent != 2));
        int wide = JSR_POST_SHARED_LAYOUT && policy == 1 && !absent;
        int expected = flags != (1 + 2 + 4 + 64 + 128) ? ACC_ORDINARY :
                       post ? ACC_MOTION : wide ? ACC_SHARED_LAYOUT : ACC_ORDINARY;
        assert(jsr_acc_request(flags & 1, flags & 128 ? 1 : 2) == expected);
    }
}
static void build(int request, int taps, int post, int height) {
    assert(jsr_acc_ensure(960, height, 1920, 1080, request));
    assert(g_acc.state == 1 && g_acc.requested == request && g_acc.post == post);
    assert(count == max_sets && g_acc_prog.state == 1 && g_acc_prog.taps == taps && g_acc_prog.post == post);
    assert(!!g_acc.i.screen[0].view == post && !!g_acc.i.pin[0].view == post);
}
static void collision(int request) {
    for (int i = 0; i < (queued ? ACC_VIEWS : 1); ++i) assert(jsr_acc_draws_into((VkImageView)(uintptr_t)(i+1)));
    struct jsr_acc_state old = g_acc;
    VkDescriptorSetLayout layout = g_acc_prog.dsl;
    int before = waits;
    for (unknown = 1; unknown >= 0; --unknown) {
        blocked = 1;
        assert(!jsr_acc_draws_into((VkImageView)9));
        assert(!jsr_acc_ensure(960, 540, 1920, 1080, request));
        assert(!memcmp(&old, &g_acc, sizeof(old)) && g_acc_prog.dsl == layout);
        assert(waits == before + (unknown ? 0 : 2));
    }
    unknown = blocked = 0;
    assert(jsr_acc_draws_into((VkImageView)9));
    jsr_target_gone((VkImageView)9);
    assert(!g_acc.main[g_acc.selected].view);
}
int main(void) {
    gates();
    for (int i = 0; i < JSR_HIST_N; ++i) g_jsr_hist[i].view = NEXT(VkImageView);
    g_res_img.view = NEXT(VkImageView);
    for (g_jsr_slots = 8; g_jsr_slots <= 9; g_jsr_slots++)
    for (queued = 0; queued <= 1; ++queued) {
        const int ordinary = JSR_POST_SHARED_LAYOUT ? ACC_SHARED_LAYOUT : ACC_ORDINARY;
        const int taps = JSR_POST_SHARED_LAYOUT ? ACC_POST_TAPS : ACC_TAPS;
        build(ACC_ORDINARY, 10, 0, 540);
        assert(jsr_acc_cells_ensure((VkDescriptorSetLayout)9));
        build(ordinary, taps, 0, 540);
        collision(ACC_MOTION);
        build(ACC_MOTION, 13, 1, 540);
        assert(jsr_acc_any_ensure() && g_acc_prog.pipe[ACC_POST]);
        collision(ordinary);
        build(ordinary, taps, 0, 540);
        build(ACC_ORDINARY, 10, 0, 540);
        jsr_acc_release(); jsr_acc_destroy();
        for (fault = SAMPLERS; fault <= REGISTRATION; fault++) {
            int request = fault == REGISTRATION ? ACC_MOTION : ACC_SHARED_LAYOUT;
            if (!JSR_POST_SHARED_LAYOUT && request == ACC_SHARED_LAYOUT) continue;
            attempts = 0;
            build(request, 10, 0, 540);
            assert(attempts == 2);
            build(request, 10, 0, 540);
            assert(attempts == 2);
            if (request == ACC_SHARED_LAYOUT) {
                build(request, 10, 0, 541);
                assert(attempts == 2);
            }
            jsr_acc_release(); jsr_acc_destroy();
        }
        fault = BOTH;
        assert(!jsr_acc_ensure(960, 540, 1920, 1080, ordinary));
        assert(g_acc.state == -1 && g_acc_prog.state == -1);
        int before = attempts;
        assert(!jsr_acc_ensure(960, 540, 1920, 1080, ordinary) && before == attempts);
        /* Unsupported regular pipelines should not retry at every DRS size. */
        assert(!jsr_acc_ensure(960, 541, 1920, 1080, ordinary) && before == attempts);
        jsr_acc_release();
        assert(!jsr_acc_ensure(960, 541, 1920, 1080, ordinary) && before == attempts);
        jsr_acc_release(); jsr_acc_destroy();
        fault = OK;
    }
    return 0;
}
"""


def section(source, begin, end):
    start = source.index(begin)
    return source[start:source.index(end, start)]


def fixture():
    acc = (ROOT / "jsr_acc.h").read_text()
    hook = (ROOT / "jitter_sr_hook.h").read_text()
    sequence = (ROOT / "jitter_sequence.h").read_text()
    return "\n".join([
        START,
        section(hook, "static int jsr_pipeline_active(", "static void jsr_pipeline_built("),
        section(sequence, "static inline int jsr_history_slot(", "/* The CPU may"),
        section(acc, "enum { ACC_PYR,", '#include "jsr_register.h"'),
        section(acc, "static const VkFormat ACC_F4", "/* Pipelines "),
        FAKES,
        section(acc, "static void jsr_acc_drop_main(", "static void jsr_acc_release("),
        section(acc, "enum { ACC_ORDINARY,", "/* n images of a size"),
        section(acc, "static int jsr_acc_set(", "static void jsr_acc_begin("),
        section(acc, "static int jsr_acc_draws_into(", "/* Source slot "),
        CHECKS,
    ])


class Layout(unittest.TestCase):
    def test_requests_and_failures(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "layout"
            for shared in (0, 1):
                subprocess.run([os.environ.get("HOST_CC", "cc"), "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                                f"-DJSR_POST_SHARED_LAYOUT={shared}", "-x", "c", "-", "-o", out],
                               input=fixture(), text=True, check=True)
                subprocess.run([out], check=True, cwd=tmp, timeout=10)


if __name__ == "__main__":
    unittest.main()
