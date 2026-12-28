/* Optional second-mode preparation. Included after jsr_acc.h for a build with
 * JSR_POST_SHARED_LAYOUT=1 and JSR_POST_PREPARE=1. All control and destruction
 * stay on the compositor thread. The single worker sees a snapshot, duplicate
 * Vulkan objects and copied device dispatch only. It never borrows the live
 * cache, submits to a queue, touches a frame or writes a file. */
#include <pthread.h>
#include <sys/resource.h>

struct jsr_preparation {
    VkDevice device;
    VkPipelineCache current, scratch;
    PFN_vkCreatePipelineCache create;
    PFN_vkMergePipelineCaches merge;
    PFN_vkDestroyPipelineCache release;
    PFN_vkCreateGraphicsPipelines compile;
    PFN_vkCreateComputePipelines compute;
    PFN_vkDestroyDescriptorSetLayout drop_set;
    VkDescriptorSetLayout register_set;
    VkPipelineLayout register_layout;
    VkShaderModule registration;
    PFN_vkDestroyPipeline discard;
    PFN_vkDestroyRenderPass drop_pass;
    PFN_vkDestroyPipelineLayout drop_layout;
    PFN_vkDestroyShaderModule drop_module;
    VkShaderModule vertex[2], fragment[4];
    VkPipelineLayout base, any;
    VkRenderPass pass[4];
    void *seed;
    size_t bytes;
    pthread_t thread;
    int attempted, launched, retired, from_post;
    int cancel, done, complete;
};
static struct jsr_preparation g_jsr_preparation;

static void *jsr_prepare_worker(void *arg) {
    struct jsr_preparation *p = arg;
    /* Linux and Android apply this to the calling thread only. */
    if (getpriority(PRIO_PROCESS, 0) < 10) (void)setpriority(PRIO_PROCESS, 0, 10);
    VkPipelineCacheCreateInfo info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
        .initialDataSize = p->bytes, .pInitialData = p->seed};
    VkPipelineCache cache = VK_NULL_HANDLE;
    if (__atomic_load_n(&p->cancel, __ATOMIC_ACQUIRE) ||
        p->create(p->device, &info, NULL, &cache) != VK_SUCCESS || !cache) goto done;
    p->scratch = cache;
    /* Start with shorter calls. A switch can cancel between them, but the
     * driver must finish a call in progress. Only half differs going back. */
    enum { RESOLVE, DECIDE, PIN, HALF, REGISTER };
    const int order[] = {REGISTER, PIN, HALF, DECIDE, RESOLVE};
    const uint32_t targets[] = {2, 1, 3, 5};
    for (int k = 0; k < (p->from_post ? 1 : 5); k++) {
        if (__atomic_load_n(&p->cancel, __ATOMIC_ACQUIRE)) goto done;
        VkPipeline pipeline = VK_NULL_HANDLE;
        const int i = p->from_post ? HALF : order[k];
        VkResult result;
        if (i == REGISTER)
            result = jsr_compile_compute(p->device, p->compute, cache, p->registration, p->register_layout, NULL, &pipeline);
        else
            result = jsr_compile_targets(p->device, p->compile, cache, p->vertex[i == DECIDE || i == PIN],
                p->fragment[i], p->pass[i], i == RESOLVE ? p->any : p->base, targets[i], &pipeline);
        if (pipeline) p->discard(p->device, pipeline, NULL);
        if (result != VK_SUCCESS || !pipeline) goto done;
    }
    p->complete = 1;
done:
    __atomic_store_n(&p->done, 1, __ATOMIC_RELEASE);
    return NULL;
}

/* The caller has either never started the worker, acquired its last store,
 * or joined it. No compositor state is needed to release the duplicates. */
static void jsr_prepare_retire(struct jsr_preparation *p) {
    if (p->scratch) p->release(p->device, p->scratch, NULL);
    for (int i = 0; i < 4; i++) {
        if (p->pass[i]) p->drop_pass(p->device, p->pass[i], NULL);
        if (p->fragment[i]) p->drop_module(p->device, p->fragment[i], NULL);
    }
    for (int i = 0; i < 2; i++)
        if (p->vertex[i]) p->drop_module(p->device, p->vertex[i], NULL);
    if (p->base) p->drop_layout(p->device, p->base, NULL);
    if (p->any) p->drop_layout(p->device, p->any, NULL);
    if (p->registration) p->drop_module(p->device, p->registration, NULL);
    if (p->register_layout) p->drop_layout(p->device, p->register_layout, NULL);
    if (p->register_set) p->drop_set(p->device, p->register_set, NULL);
    free(p->seed);
    p->retired = 1;
}

static int jsr_prepare_inputs(struct jsr_preparation *p) {
    p->device = g_dev;
    p->current = g_jsr_pipelines.cache;
    p->from_post = g_acc_prog.post;
    p->create = (PFN_vkCreatePipelineCache)g_vk.GetDeviceProcAddr(g_dev, "vkCreatePipelineCache");
    p->merge = (PFN_vkMergePipelineCaches)g_vk.GetDeviceProcAddr(g_dev, "vkMergePipelineCaches");
    p->release = g_jsr_pipelines.destroy;
    p->compile = g_vk.CreateGraphicsPipelines;
    p->discard = g_vk.DestroyPipeline;
    p->drop_pass = g_vk.DestroyRenderPass;
    p->drop_layout = g_vk.DestroyPipelineLayout;
    p->drop_module = g_vk.DestroyShaderModule;
    if (!p->create || !p->merge || !p->release || !p->compile || !p->discard ||
        !p->drop_pass || !p->drop_layout || !p->drop_module) return 0;
    p->seed = jsr_pipeline_snapshot(&g_jsr_pipelines, g_dev, &p->bytes);
    if (!p->seed) return 0;

    /* A failed layout creation need not preserve its output argument. */
    VkPipelineLayout layout;
    if (!jsr_acc_layout(&g_acc_prog.dsl, 1, &layout)) return 0;
    p->base = layout;
    if (!jsr_color_passes(p->from_post ? ACC_HALF_FMT : ACC_POST_FMT, 5, 0, &p->pass[3])) return 0;
    p->vertex[0] = shader(jsr_acc_quad_code, sizeof(jsr_acc_quad_code));
    p->fragment[3] = p->from_post ? shader(jsr_acc_half_code, sizeof(jsr_acc_half_code)) :
                                   shader(jsr_post_half_code, sizeof(jsr_post_half_code));
    if (!p->vertex[0] || !p->fragment[3]) return 0;
    if (p->from_post) return 1;

    if (!jsr_compute_available() ||
        !jsr_format_supports(VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) return 0;
    p->compute = g_vk_create_compute_pipelines;
    p->drop_set = g_vk.DestroyDescriptorSetLayout;
    VkDescriptorSetLayoutBinding bindings[7];
    if (!p->compute || !p->drop_set ||
        !jsr_registration_layout(&p->register_set, &p->register_layout, bindings)) return 0;
    p->registration = shader(jsr_register_code, sizeof(jsr_register_code));
    if (!p->registration) return 0;
    if (!jsr_acc_layout((VkDescriptorSetLayout[]){g_acc_prog.dsl, g_zsr.dsl, g_dsl}, 3, &layout)) return 0;
    p->any = layout;
    if (!jsr_color_passes((VkFormat[]){g_fx_fmt, ACC_HIST}, 2, VK_PIPELINE_STAGE_TRANSFER_BIT, &p->pass[0]) ||
        !jsr_color_passes(ACC_F4, 1, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, &p->pass[1]) ||
        !jsr_color_passes(ACC_F4, 3, 0, &p->pass[2])) return 0;
    p->vertex[1] = shader(upscale_vert_code, sizeof(upscale_vert_code));
    p->fragment[0] = shader(jsr_post_code, sizeof(jsr_post_code));
    p->fragment[1] = shader(jsr_decide_code, sizeof(jsr_decide_code));
    p->fragment[2] = shader(jsr_pin_code, sizeof(jsr_pin_code));
    return p->vertex[1] && p->fragment[0] && p->fragment[1] && p->fragment[2];
}

/* One attempt per cache lifetime, and only after a real continuous draw.
 * The ten-binding fallback and cache policy "fg" do no preparation. */
static void jsr_prepare_begin(void) {
    struct jsr_preparation *p = &g_jsr_preparation;
    if (p->attempted || !g_jsr_cfg.enable || g_jsr_cfg.mode != 1 ||
        !jsr_pipeline_active() || !g_vk.GetDeviceProcAddr ||
        !!g_jsr_cfg.post_motion != g_acc_prog.post || (g_acc_prog.post && !g_acc_prog.pipe[ACC_POST]) ||
        !g_zsr.dsl || !g_dsl || !g_acc_prog.dsl || !g_acc_prog.any_pl ||
        g_acc.state <= 0 || g_acc_prog.taps != ACC_POST_TAPS ||
        g_acc.requested != (g_acc_prog.post ? ACC_MOTION : ACC_SHARED_LAYOUT)) return;
    p->attempted = 1;
    if (jsr_prepare_inputs(p) && !pthread_create(&p->thread, NULL, jsr_prepare_worker, p))
        p->launched = 1;
    else jsr_prepare_retire(p);
}

/* An unfinished switch uses ordinary foreground pipeline creation. Never
 * wait in the frame path, and never publish a partial or cancelled cache. */
static void jsr_prepare_poll(void) {
    struct jsr_preparation *p = &g_jsr_preparation;
    if (!p->launched || p->retired) return;
    int active = g_jsr_cfg.enable && g_jsr_cfg.mode == 1 && jsr_pipeline_active() &&
                 g_dev == p->device && g_jsr_pipelines.cache == p->current;
    if (__atomic_load_n(&p->done, __ATOMIC_ACQUIRE)) {
        if (active && p->complete && !__atomic_load_n(&p->cancel, __ATOMIC_ACQUIRE) &&
            p->merge(p->device, p->current, 1, &p->scratch) == VK_SUCCESS)
            jsr_pipeline_built();
        jsr_prepare_retire(p);
    } else if (!active || !!g_jsr_cfg.post_motion != p->from_post) {
        __atomic_store_n(&p->cancel, 1, __ATOMIC_RELEASE);
    }
}

/* A driver call cannot be interrupted. Join only before normal teardown
 * destroys the cache or device, even if the last render poll saw completion. */
static void jsr_prepare_finish(void) {
    struct jsr_preparation *p = &g_jsr_preparation;
    if (p->launched) {
        __atomic_store_n(&p->cancel, 1, __ATOMIC_RELEASE);
        pthread_join(p->thread, NULL);
        if (!p->retired) jsr_prepare_retire(p);
    }
    memset(p, 0, sizeof(*p));
}
