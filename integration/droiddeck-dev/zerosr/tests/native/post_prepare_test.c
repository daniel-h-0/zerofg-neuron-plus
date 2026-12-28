/* Fake Vulkan device for the optional preparation path. No loader, display
 * or GPU. The renderer builds duplicate immutable objects and owns all
 * merges. Block each call in turn to test switching and shutdown. */
#include <vulkan/vulkan.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HANDLE(type, n) ((type)(uintptr_t)(n))
#define ID(x) ((uintptr_t)(x))
enum { JSR_TARGETS = 5, ACC_POST_TAPS = 13, ACC_POST = 0, ACC_MOTION = 1, ACC_SHARED_LAYOUT = 2 };
static const VkFormat ACC_HALF_FMT[5] = {1}, ACC_POST_FMT[5] = {2}, ACC_F4[3] = {3}, ACC_HIST = 4;
static const uint32_t jsr_acc_quad_code[] = {1}, jsr_acc_half_code[] = {2}, jsr_post_half_code[] = {3},
    upscale_vert_code[] = {4}, jsr_post_code[] = {5}, jsr_decide_code[] = {6}, jsr_pin_code[] = {7}, jsr_register_code[] = {8};
static const VkDevice owner = HANDLE(VkDevice, 100);
static const VkPipelineCache app = HANDLE(VkPipelineCache, 101);
static VkDevice g_dev;
static VkFormat g_fx_fmt = 5;
static VkDescriptorSetLayout g_dsl;
static struct { VkDescriptorSetLayout dsl; } g_zsr;
static struct { VkDescriptorSetLayout dsl; int post, taps; VkPipelineLayout any_pl; VkPipeline pipe[1]; } g_acc_prog;
static struct { int state, requested; } g_acc;
static struct { int enable, mode, pipeline_cache, post_motion; } g_jsr_cfg;
static struct store { VkPipelineCache cache; VkDevice owner; PFN_vkDestroyPipelineCache destroy; } g_jsr_pipelines;
static PFN_vkCreateComputePipelines g_vk_create_compute_pipelines;
static struct {
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr;
    PFN_vkCreateGraphicsPipelines CreateGraphicsPipelines;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout;
    PFN_vkCreatePipelineLayout CreatePipelineLayout;
    PFN_vkDestroyPipeline DestroyPipeline;
    PFN_vkDestroyShaderModule DestroyShaderModule;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout;
    PFN_vkDestroyRenderPass DestroyRenderPass;
} g_vk;
static pthread_t renderer;
static int on_renderer(void) { return pthread_equal(renderer, pthread_self()); }
static struct {
    int post, missing_seed, refuse_thread, refuse_merge, missing_compute, missing_storage;
    int allocations, fail_at, live[32], releases, calls, refuse_call, merges, saves, joins;
    int block, paused, resume, close;
    void *(*start)(void *);
} test;
static int scenarios;
enum { LAYOUT = 100, PASS = 200, SHADER = 300, SCRATCH = 400, PIPE = 500, SET = 600 };
static uintptr_t issue(int kind) {
    int id = ++test.allocations;
    assert(id < 32);
    if (id == test.fail_at) return 0;
    test.live[id] = kind;
    return (uintptr_t)id;
}
static int kind(uintptr_t id) {
    assert(id && id < 32 && test.live[id]);
    return test.live[id];
}
static void drop(uintptr_t id, int expected) {
    assert(kind(id) / 100 == expected / 100);
    test.live[id] = 0;
    ++test.releases;
}

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static void stop_at(int step) {
    assert(!on_renderer());
    if (test.block != step) return;
    pthread_mutex_lock(&mutex);
    test.paused = 1;
    pthread_cond_broadcast(&changed);
    while (!test.resume) pthread_cond_wait(&changed, &mutex);
    pthread_mutex_unlock(&mutex);
}
static void resume(void) {
    assert(on_renderer());
    pthread_mutex_lock(&mutex);
    assert(test.paused && !test.resume);
    test.resume = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&mutex);
}
static void *start(void *arg) {
    stop_at(1);
    return test.start(arg);
}
static int launch(pthread_t *thread, const pthread_attr_t *attr, void *(*routine)(void *), void *arg) {
    assert(on_renderer() && !attr);
    if (test.refuse_thread) return EAGAIN;
    test.start = routine;
    return pthread_create(thread, NULL, start, arg);
}
static int join(pthread_t thread, void **result) {
    assert(on_renderer() && !result && ++test.joins == 1);
    if (test.close) resume();
    return pthread_join(thread, result);
}
#define pthread_create launch
#define pthread_join join

static int jsr_pipeline_active(void) {
    assert(on_renderer());
    return g_jsr_cfg.pipeline_cache == 1 && g_jsr_pipelines.owner == g_dev && g_jsr_pipelines.cache;
}
static void jsr_pipeline_built(void) {
    assert(jsr_pipeline_active() && g_jsr_pipelines.cache == app && test.merges == 1 && !test.refuse_merge);
    assert(++test.saves == 1);
}
static void *jsr_pipeline_snapshot(struct store *s, VkDevice dev, size_t *n) {
    assert(on_renderer() && s == &g_jsr_pipelines && s->cache == app && dev == owner);
    if (test.missing_seed) return NULL;
    *n = 32;
    return memset(malloc(*n), 0xa7, *n);
}
static int jsr_compute_available(void) { assert(on_renderer()); return !test.missing_compute; }
static int jsr_format_supports(VkFormat format, VkFormatFeatureFlags flags) {
    assert(on_renderer() && format == VK_FORMAT_R16G16B16A16_SFLOAT && flags == VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT);
    return !test.missing_storage;
}
static int jsr_acc_layout(const VkDescriptorSetLayout *sets, uint32_t n, VkPipelineLayout *out) {
    assert(on_renderer() && (n == 1 || n == 3));
    for (uint32_t i = 0; i < n; i++) assert(ID(sets[i]) == 120u + i);
    *out = HANDLE(VkPipelineLayout, issue(LAYOUT + n));
    if (*out) return 1;
    *out = HANDLE(VkPipelineLayout, 0xbad);
    return 0;
}
static int jsr_color_passes(const VkFormat *fmt, int n, int stages, VkRenderPass *out) {
    assert(on_renderer());
    assert((n == 5 && !stages && fmt == (test.post ? ACC_HALF_FMT : ACC_POST_FMT)) ||
           (n == 2 && fmt[0] == g_fx_fmt && fmt[1] == ACC_HIST && stages == VK_PIPELINE_STAGE_TRANSFER_BIT) ||
           (fmt == ACC_F4 && ((n == 3 && !stages) || (n == 1 && stages == VK_PIPELINE_STAGE_VERTEX_SHADER_BIT))));
    *out = HANDLE(VkRenderPass, issue(PASS + n));
    return *out != NULL;
}
static VkShaderModule shader(const uint32_t *code, size_t len) {
    assert(on_renderer() && len == 4 && *code && *code <= 8);
    return HANDLE(VkShaderModule, issue(SHADER + *code));
}
static VkResult create_set(VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci,
                           const VkAllocationCallbacks *a, VkDescriptorSetLayout *out) {
    assert(on_renderer() && dev == owner && !a && ci->bindingCount == 7);
    for (unsigned i = 0; i < 7; i++) {
        const VkDescriptorSetLayoutBinding *b = &ci->pBindings[i];
        assert(b->binding == i && b->descriptorCount == 1 && b->stageFlags == VK_SHADER_STAGE_COMPUTE_BIT);
        assert(b->descriptorType == (i == 4 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER));
    }
    *out = HANDLE(VkDescriptorSetLayout, issue(SET));
    if (*out) return VK_SUCCESS;
    *out = HANDLE(VkDescriptorSetLayout, 0xbad);
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}
static VkResult create_layout(VkDevice dev, const VkPipelineLayoutCreateInfo *ci,
                              const VkAllocationCallbacks *a, VkPipelineLayout *out) {
    assert(on_renderer() && dev == owner && !a && ci->setLayoutCount == 1 && kind(ID(*ci->pSetLayouts)) == SET);
    assert(ci->pushConstantRangeCount == 1 && ci->pPushConstantRanges->size == 32 &&
           ci->pPushConstantRanges->stageFlags == VK_SHADER_STAGE_COMPUTE_BIT);
    *out = HANDLE(VkPipelineLayout, issue(LAYOUT + 7));
    if (*out) return VK_SUCCESS;
    *out = HANDLE(VkPipelineLayout, 0xbad);
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}
static VkResult create_cache(VkDevice dev, const VkPipelineCacheCreateInfo *ci,
                             const VkAllocationCallbacks *a, VkPipelineCache *out) {
    assert(!on_renderer() && dev == owner && !a && ci->initialDataSize == 32 && !ci->flags);
    for (int i = 0; i < 32; i++) assert(((const uint8_t *)ci->pInitialData)[i] == 0xa7);
    stop_at(2);
    *out = HANDLE(VkPipelineCache, issue(SCRATCH));
    if (*out) return VK_SUCCESS;
    *out = HANDLE(VkPipelineCache, 0xbad);
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}
static VkResult finish_pipeline(VkPipeline *out) {
    stop_at(2 + ++test.calls);
    *out = HANDLE(VkPipeline, issue(PIPE));
    return !*out || test.calls == test.refuse_call ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static VkResult compute(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkComputePipelineCreateInfo *ci,
                        const VkAllocationCallbacks *a, VkPipeline *out) {
    assert(!on_renderer() && dev == owner && kind(ID(cache)) == SCRATCH && n == 1 && !a);
    assert(test.calls == 0 && !test.post && kind(ID(ci->layout)) == LAYOUT + 7);
    assert(ci->stage.stage == VK_SHADER_STAGE_COMPUTE_BIT && kind(ID(ci->stage.module)) == SHADER + 8);
    return finish_pipeline(out);
}
static VkResult graphics(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkGraphicsPipelineCreateInfo *ci,
                         const VkAllocationCallbacks *a, VkPipeline *out) {
    assert(!on_renderer() && dev == owner && kind(ID(cache)) == SCRATCH && n == 1 && !a);
    /* Ordinary half going back. Otherwise registration precedes pin, half, decide, post. */
    int i = test.calls;
    assert(test.post ? i == 0 : i >= 1 && i <= 4);
    int targets = (int[]){5, 3, 5, 1, 2}[i], frag = (int[]){2, 7, 3, 6, 5}[i];
    assert(ci->stageCount == 2 && ci->pColorBlendState->attachmentCount == (uint32_t)targets);
    assert(kind(ID(ci->pStages[0].module)) == SHADER + ((i == 1 || i == 3) ? 4 : 1));
    assert(kind(ID(ci->pStages[1].module)) == SHADER + frag);
    assert(kind(ID(ci->renderPass)) == PASS + targets && kind(ID(ci->layout)) == LAYOUT + (i == 4 ? 3 : 1));
    return finish_pipeline(out);
}
static VkResult merge(VkDevice dev, VkPipelineCache dest, uint32_t n, const VkPipelineCache *src) {
    assert(on_renderer() && dev == owner && dest == app && n == 1 && kind(ID(*src)) == SCRATCH);
    assert(test.calls == (test.post ? 1 : 5) && ++test.merges == 1);
    return test.refuse_merge ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS;
}
static PFN_vkVoidFunction resolve(VkDevice dev, const char *name) {
    assert(on_renderer() && dev == owner);
    if (!strcmp(name, "vkCreatePipelineCache")) return (PFN_vkVoidFunction)create_cache;
    assert(!strcmp(name, "vkMergePipelineCaches"));
    return (PFN_vkVoidFunction)merge;
}
#define DESTROY(name, type, k, main_thread) \
    static void name(VkDevice dev, type obj, const VkAllocationCallbacks *a) { \
        assert(on_renderer() == (main_thread) && dev == owner && !a); drop(ID(obj), k); \
    }
DESTROY(destroy_pass, VkRenderPass, PASS, 1)
DESTROY(destroy_layout, VkPipelineLayout, LAYOUT, 1)
DESTROY(destroy_shader, VkShaderModule, SHADER, 1)
DESTROY(destroy_set, VkDescriptorSetLayout, SET, 1)
DESTROY(destroy_cache, VkPipelineCache, SCRATCH, 1)
DESTROY(destroy_pipeline, VkPipeline, PIPE, 0)

#include "prepare_helpers.inc"
#include "jsr_post_prepare.h"

#define JOB g_jsr_preparation
static void reset(int post) {
    assert(on_renderer() && !JOB.attempted);
    ++scenarios;
    memset(&test, 0, sizeof(test));
    test.post = post;
    g_dev = owner;
    g_jsr_pipelines = (struct store){app, owner, destroy_cache};
    g_acc_prog.dsl = HANDLE(VkDescriptorSetLayout, 120);
    g_zsr.dsl = HANDLE(VkDescriptorSetLayout, 121);
    g_dsl = HANDLE(VkDescriptorSetLayout, 122);
    g_acc_prog.taps = ACC_POST_TAPS;
    g_acc_prog.any_pl = HANDLE(VkPipelineLayout, 128);
    g_acc_prog.pipe[ACC_POST] = post ? HANDLE(VkPipeline, 129) : VK_NULL_HANDLE;
    g_jsr_cfg.enable = g_jsr_cfg.mode = g_jsr_cfg.pipeline_cache = 1;
    g_jsr_cfg.post_motion = g_acc_prog.post = post;
    g_acc.requested = post ? ACC_MOTION : ACC_SHARED_LAYOUT;
    g_acc.state = 1;
    g_vk_create_compute_pipelines = compute;
    g_vk.GetDeviceProcAddr = resolve;
    g_vk.CreateGraphicsPipelines = graphics;
    g_vk.CreateDescriptorSetLayout = create_set;
    g_vk.CreatePipelineLayout = create_layout;
    g_vk.DestroyShaderModule = destroy_shader;
    g_vk.DestroyDescriptorSetLayout = destroy_set;
    g_vk.DestroyPipelineLayout = destroy_layout;
    g_vk.DestroyRenderPass = destroy_pass;
    g_vk.DestroyPipeline = destroy_pipeline;
}

static void finish(int saved) {
    int launched = JOB.launched;
    jsr_prepare_finish();
    jsr_prepare_finish();
    jsr_prepare_poll();
    assert(test.saves == saved && test.joins == launched && !JOB.attempted);
    for (int i = 0; i < 32; i++) assert(!test.live[i]);
}
static void wait_done(void) {
    assert(JOB.launched);
    while (!__atomic_load_n(&JOB.done, __ATOMIC_ACQUIRE)) sched_yield();
}
static void expect(int save, int attempted_merge) {
    if (JOB.launched) wait_done();
    jsr_prepare_poll();
    jsr_prepare_poll();
    assert(test.merges == attempted_merge && JOB.retired == JOB.attempted);
    if (save) assert(JOB.complete && !JOB.cancel);
    if (JOB.attempted) jsr_prepare_begin();
    finish(save);
}

static void check_failures(int post) {
    reset(post);
    jsr_prepare_begin();
    expect(1, 1);
    int objects = test.allocations;
    assert(objects == test.releases);
    for (int n = 1; n <= objects; n++) {
        reset(post);
        test.fail_at = n;
        jsr_prepare_begin();
        expect(0, 0);
        assert(test.allocations == test.releases + 1 && test.allocations >= n);
    }
    for (int i = 1; i <= (post ? 1 : 5); i++) {
        reset(post);
        test.refuse_call = i;
        jsr_prepare_begin();
        expect(0, 0);
        assert(test.calls == i);
    }
    reset(post);
    test.refuse_merge = 1;
    jsr_prepare_begin();
    expect(0, 1);

    for (int fault = 0; fault < 16; fault++) {
        reset(post);
        switch (fault) {
        case 0: g_jsr_cfg.enable = 0; break;
        case 1: g_jsr_cfg.mode = 2; break;
        case 2: g_jsr_cfg.pipeline_cache = 0; break;
        case 3: g_jsr_cfg.pipeline_cache = 2; break;
        case 4: g_jsr_pipelines.cache = VK_NULL_HANDLE; break;
        case 5: g_jsr_pipelines.owner = VK_NULL_HANDLE; break;
        case 6: g_acc_prog.taps = 10; break;
        case 7: g_acc.requested = 0; break;
        case 8: g_jsr_cfg.post_motion = !post; break;
        case 9: g_acc_prog.any_pl = VK_NULL_HANDLE; break;
        case 10: g_vk.GetDeviceProcAddr = NULL; break;
        case 11: g_vk.DestroyRenderPass = NULL; break;
        case 12: test.missing_seed = 1; break;
        case 13: test.refuse_thread = 1; break;
        case 14:
            if (post) g_acc_prog.pipe[ACC_POST] = VK_NULL_HANDLE;
            else test.missing_compute = 1;
            break;
        case 15:
            if (post) g_acc.state = -1;
            else test.missing_storage = 1;
            break;
        }
        jsr_prepare_begin();
        assert(!JOB.launched);
        expect(0, 0);
    }
}

static void pause_in_worker(int step) {
    test.block = step;
    jsr_prepare_begin();
    assert(JOB.launched);
    pthread_mutex_lock(&mutex);
    while (!test.paused) pthread_cond_wait(&changed, &mutex);
    pthread_mutex_unlock(&mutex);
    int released = test.releases;
    for (int i = 0; i < 512; i++) jsr_prepare_poll();
    assert(!JOB.retired && !JOB.cancel && test.releases == released && !test.joins && !test.merges);
}
static void check_interruption(int post) {
    /* Stop before startup, inside cache creation and inside each pipeline call.
     * A completed worker can merge on request. A late worker cannot. */
    for (int step = 1; step <= (post ? 3 : 7); step++) {
        reset(post);
        pause_in_worker(step);
        resume();
        wait_done();
        g_jsr_cfg.post_motion = !post;
        expect(1, 1);

        reset(post);
        pause_in_worker(step);
        g_jsr_cfg.post_motion = !post;
        jsr_prepare_poll();
        g_jsr_cfg.post_motion = post;
        assert(JOB.cancel && !JOB.retired);
        resume();
        expect(0, 0);
        assert(test.calls == (step < 3 ? 0 : step - 2));

        reset(post);
        pause_in_worker(step);
        test.close = 1;  /* only the join releases this driver call */
        finish(0);
        assert(!test.merges && test.calls == (step < 3 ? 0 : step - 2));
    }
    for (int state = 0; state < 6; state++) {
        reset(post);
        pause_in_worker(1);
        /* Foreground layouts and dispatch can be replaced independently. */
        memset(&g_vk, 0, sizeof(g_vk));
        g_vk_create_compute_pipelines = NULL;
        g_acc_prog.dsl = g_zsr.dsl = g_dsl = VK_NULL_HANDLE;
        if (state == 1) g_jsr_pipelines.cache = HANDLE(VkPipelineCache, 130);
        if (state == 2) g_jsr_pipelines.owner = g_dev = HANDLE(VkDevice, 131);
        if (state == 3) g_jsr_cfg.pipeline_cache = 2;
        if (state == 4) g_jsr_cfg.enable = 0;
        if (state == 5) {
            g_jsr_cfg.mode = 0;
            jsr_prepare_poll();
            g_jsr_cfg.mode = 1;
        }
        resume();
        expect(state == 0, state == 0);
    }
    for (int i = 0; i < 64; i++) {
        reset(post);
        jsr_prepare_begin();
        if (i % 3 == 0) sched_yield();
        if (i % 2) g_jsr_cfg.post_motion = !post;
        for (int n = 0; n < i; n++) jsr_prepare_poll();
        assert(!JOB.cancel || !test.merges);
        finish(test.saves);
        assert(test.merges == test.saves);
    }
}
int main(void) {
    alarm(30);
    renderer = pthread_self();
    for (int post = 0; post <= 1; post++) {
        check_failures(post);
        check_interruption(post);
    }
    printf("passed %d preparation scenarios\n", scenarios);
    return 0;
}
