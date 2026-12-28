/* Linux unit tests for the layer's private state. Only fake driver commands
 * are recorded. See README.md for the separate Vulkan validation run. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../layer/jitter_trial_layer.c"

static int updates, barriers, executions, pool_destroys;
static float value[4];
static char dispatch;
static dkey handles[8];
#define CB(i) ((VkCommandBuffer)&handles[i])
#define DEVICE ((VkDevice)&handles[6])
#define QUEUE ((VkQueue)&handles[7])

static void VKAPI_CALL mock_update(VkCommandBuffer cb, VkBuffer buf, VkDeviceSize offset, VkDeviceSize n, const void *src) {
    assert(buf == (VkBuffer)1 && offset == 0 && n == sizeof(value));
    assert(barriers == updates * 2 + 1);
    memcpy(value, src, sizeof(value));
    updates++;
}
static void VKAPI_CALL mock_barrier(VkCommandBuffer cb, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                                     VkDependencyFlags flags, uint32_t m, const VkMemoryBarrier *mem,
                                     uint32_t n, const VkBufferMemoryBarrier *dep,
                                     uint32_t k, const VkImageMemoryBarrier *images) {
    assert(n == 1 && m == 0 && k == 0 && dep->buffer == (VkBuffer)1 && dep->offset == 0 && dep->size == 16);
    assert(dep->srcQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED && dep->dstQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED);
    if (barriers % 2 == 0) {
        assert(src == (VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT));
        assert(dst == VK_PIPELINE_STAGE_TRANSFER_BIT);
        assert(dep->srcAccessMask == (VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT));
        assert(dep->dstAccessMask == VK_ACCESS_TRANSFER_WRITE_BIT);
    } else {
        assert(src == VK_PIPELINE_STAGE_TRANSFER_BIT && dst == VK_PIPELINE_STAGE_VERTEX_SHADER_BIT);
        assert(dep->srcAccessMask == VK_ACCESS_TRANSFER_WRITE_BIT && dep->dstAccessMask == VK_ACCESS_SHADER_READ_BIT);
    }
    barriers++;
}
static VkResult VKAPI_CALL mock_alloc(VkDevice device, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out) {
    for (uint32_t i = 0; i < info->commandBufferCount; i++) out[i] = CB((uintptr_t)info->commandPool - 1 + i);
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL mock_begin(VkCommandBuffer cb, const VkCommandBufferBeginInfo *info) {
    return VK_SUCCESS;
}
static void VKAPI_CALL mock_free(VkDevice device, VkCommandPool pool, uint32_t count, const VkCommandBuffer *cbs) {}
static void VKAPI_CALL mock_destroy(VkDevice device, VkCommandPool pool, const VkAllocationCallbacks *alloc) {
    pool_destroys++;
}
static void VKAPI_CALL mock_execute(VkCommandBuffer cb, uint32_t count, const VkCommandBuffer *cbs) {
    executions++;
}
static void init_dev(struct dev *d) {
    memset(d, 0, sizeof(*d));
    for (int i = 0; i < 8; ++i) handles[i] = &dispatch;
    d->key = &dispatch;
    set_device_slot(0, d);
    d->handle = DEVICE;
    d->armed = 1;
    d->active_mode = MODE_SPIRV;
    d->has_bda = 1;
    d->bda_stages = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    d->bda_buf = (VkBuffer)1;
    d->barrier = mock_barrier;
    d->update_buf = mock_update;
    d->alloc_cbs = mock_alloc;
    d->begin_cb = mock_begin;
    d->free_cbs = mock_free;
    d->destroy_pool = mock_destroy;
    d->execute = mock_execute;
    at_set(&cfg.mode, MODE_SPIRV);
    at_set(&cfg.pattern, PAT_RGSS4);
    at_set(&cfg.flip_y, FLIP_AUTO);
    at_set(&cfg.w_guard, 1);
    at_set(&cfg.req_depth, 1);
    at_set(&cfg.req_dstate, 1);
    at_set(&cfg.skip, SKIP_SMALL | SKIP_SWAPCHAIN | SKIP_LDR | SKIP_FULLSCREEN);
    at_set(&cfg.auto_skip_scaled, 1);
}

static void map_test(void) {
    struct map m = {0};
    uint64_t v;
    assert(!map_put(&m, 0, 1) && !map_put(&m, TOMB, 2));
    for (uint64_t i = 1; i <= 50000; ++i) {
        assert(map_put(&m, i, 1));
        assert(map_put(&m, i, 42));
        assert(map_get(&m, i, &v) && v == 42 && m.live == 1);
        map_del(&m, i);
        assert(!map_get(&m, i, &v));
    }
    assert(m.cap == 256 && m.live == 0);
    for (uint64_t i = 1; i <= 8192; i++) assert(map_put(&m, i, i % 7));
    map_del_value(&m, 1);
    for (uint64_t i = 1; i <= 8192; i++) {
        if (i % 7 == 1) assert(!map_get(&m, i, &v));
        else assert(map_get(&m, i, &v) && v == i % 7);
    }
    map_free(&m);
}

static void feature_test(void) {
    static const VkPhysicalDeviceBufferDeviceAddressFeatures no_bda = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, NULL, VK_FALSE};
    static const VkPhysicalDeviceVulkan12Features yes_bda = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .bufferDeviceAddress = VK_TRUE};
    VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.features.tessellationShader = VK_TRUE;
    VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkDeviceCreateInfo info = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                               .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue};
    struct requested_features f = requested_features(&info);
    assert(!f.bda_declared && !f.bda_enabled && !f.tessellation && !f.protected_queue);
    info.pEnabledFeatures = &f2.features;
    info.pNext = &no_bda;
    f = requested_features(&info);
    assert(f.bda_declared && !f.bda_enabled && f.tessellation);
    info.pEnabledFeatures = NULL;
    info.pNext = &f2;
    f2.pNext = (void *)&yes_bda;
    queue.flags = VK_DEVICE_QUEUE_CREATE_PROTECTED_BIT;
    f = requested_features(&info);
    assert(f.bda_declared && f.bda_enabled && f.tessellation && f.protected_queue);
    struct dev d = {0};
    d.active_mode = MODE_VIEWPORT;
    assert(!supports_mode(&d, MODE_SPIRV));
    assert(supports_mode(&d, MODE_VIEWPORT));
    int n = 0;
    assert(parse_int("-7", 2, &n) && n == -7);
    assert(!parse_int("265fps", 6, &n));
    assert(!parse_int("2147483648", 10, &n));
    assert(!parse_int("10000000000000000", 17, &n));
}

static void buffer_test(void) {
    struct dev d;
    init_dev(&d);
    VkCommandBufferAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = (VkCommandPool)1, .commandBufferCount = 2};
    VkCommandBuffer cbs[3];
    assert(jt_AllocateCommandBuffers(DEVICE, &alloc, cbs) == VK_SUCCESS);
    alloc.commandPool = (VkCommandPool)3;
    alloc.commandBufferCount = 1;
    assert(jt_AllocateCommandBuffers(DEVICE, &alloc, cbs + 2) == VK_SUCCESS && d.cbs.live == 3);
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    assert(jt_BeginCommandBuffer(cbs[0], &bi) == VK_SUCCESS);
    struct cb_state *st = cb_get(&d, cbs[0], 0);
    struct pass_desc p = {.w = 1280, .h = 720, .has_depth = 1, .colours = 1};
    begin_pass_common(&d, cbs[0], &p);
    assert(!st->pass_eligible && value[0] == 0 && value[1] == 0 && updates == 1);
    at_set(&d.latched_flip_y, 2);
    begin_pass_common(&d, cbs[0], &p);
    assert(st->pass_eligible && value[0] == -0.25f/1280 && value[1] == 0.75f/720 && value[2] == 1);
    begin_pass_common(&d, cbs[0], &p);
    assert(updates == 2 && barriers == 4);
    p.swapchain = 1;
    begin_pass_common(&d, cbs[0], &p);
    assert(updates == 3 && value[0] == 0 && value[1] == 0 && !st->pass_eligible);
    begin_pass_common(&d, cbs[0], &p);
    assert(updates == 3);
    st->in_pass = 0;
    jt_CmdExecuteCommands(cbs[0], 1, cbs + 1);
    begin_pass_common(&d, cbs[0], &p);
    assert(executions == 1 && updates == 4);
    p.resuming = 1;
    begin_pass_common(&d, cbs[0], &p);
    assert(updates == 4 && !st->bda_valid);
    p.resuming = 0;
    assert(jt_BeginCommandBuffer(cbs[0], &bi) == VK_SUCCESS);
    begin_pass_common(&d, cbs[0], &p);
    assert(updates == 5 && st->pool == (VkCommandPool)1);
    jt_FreeCommandBuffers(DEVICE, (VkCommandPool)1, 1, cbs);
    assert(d.cbs.live == 2 && !cb_get(&d, cbs[0], 0));
    jt_DestroyCommandPool(DEVICE, (VkCommandPool)1, NULL);
    assert(d.cbs.live == 1 && !cb_get(&d, cbs[1], 0) && cb_get(&d, cbs[2], 0));
    jt_DestroyCommandPool(DEVICE, (VkCommandPool)3, NULL);
    assert(d.cbs.live == 0 && pool_destroys == 2);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
}

static const uint32_t vert[] = {
#include "geom.vert.inc"
};
#define SM(i) ((VkShaderModule)(uintptr_t)(i))
#define PIPE(i) ((VkPipeline)(uintptr_t)(i))
static unsigned module_ops, destroyed_modules, pipeline_ops, destroyed_pipes;
static VkResult driver_status;
static VkShaderModule expected_module;
static int expect_inline;
static unsigned expected_index;
static VkResult VKAPI_CALL mock_sm(VkDevice device, const VkShaderModuleCreateInfo *ci,
                                   const VkAllocationCallbacks *alloc, VkShaderModule *module) {
    int patched = ci->pCode != vert;
    if (patched) assert(ci->codeSize > sizeof(vert) && !alloc);
    else assert(ci->codeSize == sizeof(vert) && alloc);
    *module = patched ? SM(200 + module_ops) : SM(10);
    module_ops++;
    return VK_SUCCESS;
}
static void VKAPI_CALL destroy_sm(VkDevice device, VkShaderModule module, const VkAllocationCallbacks *alloc) {
    if (module == SM(10)) assert(alloc);
    else assert(!alloc && (module == SM(201) || module == SM(203)));
    ++destroyed_modules;
}
static VkResult VKAPI_CALL mock_gp(VkDevice device, VkPipelineCache cache, uint32_t count,
                                   const VkGraphicsPipelineCreateInfo *infos,
                                   const VkAllocationCallbacks *alloc, VkPipeline *out) {
    if (infos[0].stageCount) {
        const VkPipelineShaderStageCreateInfo *stage = &infos[0].pStages[expected_index];
        assert(stage->module == expected_module);
        if (expected_index > 0) assert(infos[0].pStages[0].module == SM(10));
        if (expect_inline) {
            const VkShaderModuleCreateInfo *ci = stage->pNext;
            assert(ci->pCode != vert && ci->codeSize > sizeof(vert));
        }
    }
    ++pipeline_ops;
    VkResult result = driver_status;
    for (uint32_t i = 0; i < count; i++)
        out[i] = (result == VK_SUCCESS || i) ? PIPE(100 * pipeline_ops + i) : VK_NULL_HANDLE;
    if (result == VK_ERROR_UNKNOWN) {
        driver_status = VK_SUCCESS;
        expected_module = SM(10);
    }
    return result;
}
static void VKAPI_CALL destroy_gp(VkDevice device, VkPipeline pipe, const VkAllocationCallbacks *alloc) {
    ++destroyed_pipes;
}
static struct pipe_info pipeline(struct dev *d, VkPipeline pipe) {
    uint64_t v;
    assert(map_get(&d->pipes, H(pipe), &v));
    return *(struct pipe_info *)(uintptr_t)v;
}

static void pipeline_test(void) {
    struct dev d;
    init_dev(&d);
    d.bda_addr = 0x10000;
    d.create_sm = mock_sm; d.destroy_sm = destroy_sm;
    d.create_gp = mock_gp; d.destroy_pipe = destroy_gp;
    const VkAllocationCallbacks alloc = {0};
    const VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                         .codeSize = sizeof(vert), .pCode = vert};
    VkShaderModule module;
    assert(jt_CreateShaderModule(DEVICE, &ci, &alloc, &module) == VK_SUCCESS && module == SM(10));
    assert(jt_CreateShaderModule(DEVICE, &ci, &alloc, &module) == VK_SUCCESS && d.variants.live == 1);
    assert(module_ops == 4 && destroyed_modules == 1);
    jt_DestroyShaderModule(DEVICE, module, &alloc);
    assert(d.variants.live == 1 && destroyed_modules == 2);

    VkPipelineShaderStageCreateInfo stages[] = {
        {.stage = VK_SHADER_STAGE_VERTEX_BIT, .module = SM(10)},
        {.stage = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, .module = SM(15)},
        {.stage = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, .module = SM(10)},
        {.stage = VK_SHADER_STAGE_GEOMETRY_BIT, .module = SM(30)}
    };
    VkGraphicsPipelineLibraryCreateInfoEXT part = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT
    };
    VkGraphicsPipelineCreateInfo gp = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &part, .stageCount = 1, .pStages = stages, .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR,
        .pDepthStencilState = (const VkPipelineDepthStencilStateCreateInfo *)(uintptr_t)1};
    VkPipeline lib, pipe;
    expected_module = SM(201);
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &lib) == VK_SUCCESS);
    assert(pipeline(&d, lib).patched && stages[0].module == SM(10));
    VkPipelineLibraryCreateInfoKHR link = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
        .libraryCount = 1, .pLibraries = &lib};
    VkGraphicsPipelineCreateInfo executable = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &link, .pDynamicState = (const VkPipelineDynamicStateCreateInfo *)(uintptr_t)1};
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &executable, NULL, &pipe) == VK_SUCCESS);
    assert(pipeline(&d, pipe).patched);
    jt_DestroyPipeline(DEVICE, pipe, NULL);
    jt_DestroyPipeline(DEVICE, lib, NULL);

    /* Only the final position-producing stage can receive an offset. */
    gp.stageCount = 3;
    expected_index = 2;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_SUCCESS);
    assert(pipeline(&d, pipe).patched);
    jt_DestroyPipeline(DEVICE, pipe, NULL);
    gp.stageCount = 4;
    expected_module = SM(10);
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_SUCCESS);
    assert(!pipeline(&d, pipe).patched);
    jt_DestroyPipeline(DEVICE, pipe, NULL);

    expected_index = 0; expected_module = NULL; expect_inline = 1;
    gp.stageCount = 1;
    stages[0].module = NULL; stages[0].pNext = &ci;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_SUCCESS);
    assert(pipeline(&d, pipe).patched && stages[0].pNext == &ci && ci.pCode == vert);
    jt_DestroyPipeline(DEVICE, pipe, NULL);

    /* A shader given only by its fingerprint cannot be patched. Ask for the
     * shader when the game allows that answer, by either kind of flags; else
     * leave the pipeline to the driver. */
    const int driver_calls = pipeline_ops;
    VkPipelineShaderStageModuleIdentifierCreateInfoEXT name = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_MODULE_IDENTIFIER_CREATE_INFO_EXT, .identifierSize = 16};
    expect_inline = 0;
    stages[0].pNext = &name;
    gp.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    pipe = lib;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_PIPELINE_COMPILE_REQUIRED);
    assert(!pipe && pipeline_ops == driver_calls && at_get(&counts.asked) == 1);
#ifdef VK_KHR_maintenance5
    VkPipelineCreateFlags2CreateInfoKHR flags2 = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR,
        .pNext = &part, .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT};
    gp.flags = 0; gp.pNext = &flags2;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_PIPELINE_COMPILE_REQUIRED);
    assert(!pipe && pipeline_ops == driver_calls && at_get(&counts.asked) == 2);
    gp.pNext = &part;
#endif
    gp.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
    expected_module = NULL;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_SUCCESS);
    assert(!pipeline(&d, pipe).patched && pipeline_ops == driver_calls + 1);
    jt_DestroyPipeline(DEVICE, pipe, NULL);
    pipeline_ops = driver_calls; --destroyed_pipes;

    expect_inline = 0; expected_module = SM(201);
    stages[0].module = SM(10); stages[0].pNext = NULL;
    driver_status = VK_ERROR_UNKNOWN;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_SUCCESS);
    assert(!pipeline(&d, pipe).patched && pipeline_ops == 7);
    jt_DestroyPipeline(DEVICE, pipe, NULL);
    expected_module = SM(201);
    driver_status = VK_PIPELINE_COMPILE_REQUIRED;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &gp, NULL, &pipe) == VK_PIPELINE_COMPILE_REQUIRED);
    assert(!pipe && pipeline_ops == 8);
    driver_status = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    VkGraphicsPipelineCreateInfo batch[] = {gp, gp};
    VkPipeline pipes[2];
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 2, batch, NULL, pipes) == VK_ERROR_OUT_OF_DEVICE_MEMORY);
    assert(!pipes[0] && pipeline(&d, pipes[1]).patched && pipeline_ops == 9);
    jt_DestroyPipeline(DEVICE, pipes[1], NULL);
    jt_DestroyShaderModule(DEVICE, module, &alloc);
    assert(!d.pipes.live && !d.variants.live && destroyed_pipes == 7 && destroyed_modules == 4);
    map_free_ptrs(&d.pipes);
    map_free_ptrs(&d.variants);
    set_device_slot(0, NULL);
}

static unsigned forwarded;
static int recycle_on_submit;
static VkResult VKAPI_CALL mock_submit(VkQueue q, uint32_t count, const VkSubmitInfo *s, VkFence fence) {
    if (recycle_on_submit) {
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        assert(jt_BeginCommandBuffer(s[0].pCommandBuffers[0], &bi) == VK_SUCCESS);
    }
    return driver_status;
}
static VkResult VKAPI_CALL mock_submit2(VkQueue q, uint32_t count, const VkSubmitInfo2 *s, VkFence fence) {
    return driver_status;
}
static VkResult VKAPI_CALL mock_present(VkQueue q, const VkPresentInfoKHR *pi) {
    return VK_SUCCESS;
}
static void VKAPI_CALL mock_draw(VkCommandBuffer cb, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi) {
    ++forwarded;
}
static void record_primary(struct dev *d, VkCommandBuffer cb, const VkCommandBuffer *secondary,
                           uint32_t w, uint32_t h, int patched) {
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    assert(jt_BeginCommandBuffer(cb, &bi) == VK_SUCCESS);
    struct pass_desc p = {.w = w, .h = h, .has_depth = 1, .colours = 1};
    begin_pass_common(d, cb, &p);
    struct cb_state *st = cb_get(d, cb, 0);
    st->has_pipe = 1;
    st->pipe.patched = patched;
    jt_CmdDraw(cb, 10, 0, 0, 0);
    jt_CmdDraw(cb, 0, 1, 0, 0);
    jt_CmdDraw(cb, 10, 1, 0, 0);
    if (secondary) jt_CmdExecuteCommands(cb, 1, secondary);
    st->in_pass = 0;
}
static void check_ledger(uint64_t frame, int x, int y, unsigned passes, unsigned draws) {
    const struct jitter_shm_state *s = &cfg.shm_buf;
    const struct jitter_shm_slot *slot = &s->slots[frame % JITTER_SHM_RING];
    assert(sizeof(*s) == 384 && s->magic == JITTER_SHM_MAGIC && s->version == 1);
    assert(s->seq_begin && s->seq_begin == s->seq_end && !(s->seq_begin & 1));
    assert(!!(s->flags & JITTER_SHM_FLAG_ACTIVE) == !!draws);
    assert(s->head_frame_idx == frame && slot->frame_idx == frame && slot->timestamp_ns);
    assert(slot->pid == frame % 4 && slot->period == 4);
    assert(slot->jx_q16 == x && slot->jy_q16 == y);
    assert(slot->applied_passes == passes && slot->applied_draws == draws);
    assert(s->target_w == (draws ? 1280u : 0) && s->target_h == (draws ? 720u : 0));
}

static void submission_test(void) {
    struct dev d;
    init_dev(&d);
    d.queue_submit = mock_submit;
    d.queue_submit2 = d.queue_submit2_khr = mock_submit2;
    d.present = mock_present;
    d.draw = mock_draw;
    strcpy(cfg.shm_path, "state-ledger.XXXXXX");
    int ledger = mkstemp(cfg.shm_path);
    assert(ledger >= 0 && !close(ledger));
    cfg.shm_fd = -1;
    cfg.last_reload = now_ms();
    at_set(&cfg.step_on, STEP_PRESENT);
    at_set(&cfg.queue_us, 1);
    VkCommandBufferAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = (VkCommandPool)1, .commandBufferCount = 4};
    VkCommandBuffer cbs[4];
    assert(jt_AllocateCommandBuffers(DEVICE, &alloc, cbs) == VK_SUCCESS);
    VkCommandBufferInheritanceInfo ii = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT, .pInheritanceInfo = &ii};
    assert(jt_BeginCommandBuffer(cbs[3], &bi) == VK_SUCCESS);
    struct cb_state *child = cb_get(&d, cbs[3], 0);
    child->has_pipe = child->pipe.patched = 1;
    jt_CmdDraw(cbs[3], 10, 1, 0, 0);
    assert(child->inherited_draws == 1 && !child->recorded.draws_jit);

    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = cbs};
    VkSwapchainKHR test_sc = (VkSwapchainKHR)(uintptr_t)37;
    uint32_t test_image = 0;
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1,
        .pSwapchains = &test_sc, .pImageIndices = &test_image};
    record_primary(&d, cbs[0], &cbs[3], 1280, 720, 1);
    at_set(&d.inferred_flip_y, 2);
    driver_status = VK_SUCCESS;
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS);
    assert(jt_QueuePresentKHR(QUEUE, &pi) == VK_SUCCESS);
    check_ledger(0, 0, 0, 0, 0); /* frame-latched convention still unknown when recorded */
    assert(!cfg.shm_buf.pad0 && forwarded == 4);

    record_primary(&d, cbs[0], &cbs[3], 1280, 720, 1);
    record_primary(&d, cbs[1], NULL, 960, 540, 1); /* discarded */
    driver_status = VK_ERROR_DEVICE_LOST;
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_ERROR_DEVICE_LOST && !d.submitted.draws);
    driver_status = VK_SUCCESS;
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS);
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS);
    assert(jt_QueuePresentKHR(QUEUE, &pi) == VK_SUCCESS);
    check_ledger(1, 6, -2, 2, 4);
    assert(cfg.shm_buf.pad0 == JITTER_QUEUE_REQUEST && (cfg.shm_buf.flags & JITTER_SHM_FLAG_FLIP_Y));

    VkCommandBufferSubmitInfo cb = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cbs[0]};
    VkSubmitInfo2 s2 = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .commandBufferInfoCount = 1, .pCommandBufferInfos = &cb};
    at_set(&cfg.step_on, STEP_SUBMIT);
    assert(jt_QueueSubmit2(QUEUE, 1, &s2, NULL) == VK_SUCCESS);
    check_ledger(2, 0, 0, 0, 0); /* replay carried phase 1 */
    record_primary(&d, cbs[0], &cbs[3], 1280, 720, 0);
    assert(jt_QueueSubmit2KHR(QUEUE, 1, &s2, NULL) == VK_SUCCESS);
    check_ledger(3, 2, 6, 1, 1); /* reused secondary uses parent offset */
    record_primary(&d, cbs[0], NULL, 1280, 720, 0);
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS);
    check_ledger(4, 0, 0, 0, 0); /* unmodified pipeline */
    record_primary(&d, cbs[0], NULL, 1280, 720, 1);
    record_primary(&d, cbs[1], NULL, 960, 540, 1);
    si.commandBufferCount = 2;
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS);
    check_ledger(5, 0, 0, 0, 0); /* incompatible targets */
    si.commandBufferCount = 1;
    record_primary(&d, cbs[0], NULL, 1280, 720, 1);
    recycle_on_submit = 1;
    assert(jt_QueueSubmit(QUEUE, 1, &si, NULL) == VK_SUCCESS);
    check_ledger(6, -6, 2, 1, 1); /* fence released and CB recycled during call */
    recycle_on_submit = 0;
    assert(jt_QueueSubmit(QUEUE, 0, NULL, NULL) == VK_SUCCESS && at_get(&d.frame_seq) == 7);
    at_set(&cfg.step_on, STEP_PRESENT);
    at_set(&cfg.pid_autoskipped, 1);
    assert(jt_QueuePresentKHR(QUEUE, &pi) == VK_SUCCESS);
    check_ledger(7, 0, 0, 0, 0);
    assert(cfg.shm_buf.pad0 == JITTER_QUEUE_REQUEST);
    at_set(&cfg.pid_autoskipped, 0);
    at_set(&cfg.queue_us, 0);
    assert(cfg.shm_fd >= 0 && close(cfg.shm_fd) == 0);
    cfg.shm_fd = -1;
    assert(!unlink(cfg.shm_path));
    cfg.shm_path[0] = 0;
    jt_DestroyCommandPool(DEVICE, alloc.commandPool, NULL);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
}

static enum viewport_command called;
static VkViewport actual[MAX_VPS];
static unsigned vp_calls, actual_count;
static void VKAPI_CALL mock_vp(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkViewport *vp) {
    assert(first + n <= MAX_VPS);
    memcpy(actual + first, vp, n * sizeof(*vp));
    actual_count = n;
    called = VP_RANGE;
    ++vp_calls;
}
static void VKAPI_CALL mock_count(VkCommandBuffer cb, uint32_t n, const VkViewport *vp) {
    mock_vp(cb, 0, n, vp);
    called = VP_COUNT;
}
static void VKAPI_CALL mock_count_ext(VkCommandBuffer cb, uint32_t n, const VkViewport *vp) {
    mock_vp(cb, 0, n, vp);
    called = VP_COUNT_EXT;
}
static void viewport_test(void) {
    struct dev d;
    init_dev(&d);
    d.active_mode = MODE_VIEWPORT;
    d.has_bda = 0;
    d.vp_min = -2048; d.vp_max = 2047;
    d.set_vp = mock_vp;
    d.set_vp_cnt = mock_count;
    d.set_vp_cnt_ext = mock_count_ext;
    at_set(&cfg.mode, MODE_VIEWPORT);
    struct cb_state *st = cb_get(&d, CB(0), 1);
    st->has_pipe = st->pipe.depth_test = st->pipe.dynamic_vp_count = 1;
    const VkViewport scene[2] = {{0, 720, 1280, -720, 0, 1}, {5, 0, 1280, 720, 0, 1}};
    struct pass_desc pass = {.w = 1280, .h = 720, .has_depth = 1, .colours = 1};
    begin_pass_common(&d, CB(0), &pass);
    jt_CmdSetViewportWithCount(CB(0), 2, scene);
    jt_CmdSetViewportWithCount(CB(0), 1, scene);
    prepare_draw(&d, CB(0), 12, 0);
    assert(called == VP_COUNT && actual_count == 1 && actual[0].x == -0.125f && actual[0].y == 719.625f);
    assert(st->recorded.draws_jit == 1 && at_get(&d.inferred_flip_y) == 2);
    end_pass_common(&d, CB(0));
    assert(vp_calls == 4 && called == VP_COUNT && actual[0].x == 0 && actual[0].y == 720);

    begin_pass_common(&d, CB(0), &pass);
    jt_CmdSetViewportWithCountEXT(CB(0), 1, scene);
    prepare_draw(&d, CB(0), 12, 0);
    assert(called == VP_COUNT_EXT && actual[0].x == -0.125f);
    st->pipe.depth_test = 0;
    prepare_draw(&d, CB(0), 12, 0);
    assert(called == VP_COUNT_EXT && actual[0].x == 0 && vp_calls == 7);
    end_pass_common(&d, CB(0));

    st->pipe.dynamic_vp_count = 0;
    st->pipe.dynamic_vp = st->pipe.depth_test = 1;
    begin_pass_common(&d, CB(0), &pass);
    jt_CmdSetViewport(CB(0), 1, 1, &scene[1]);
    prepare_draw(&d, CB(0), 12, 0);
    assert(vp_calls == 8 && !st->vp_jittered); /* never replay an unset slot 0 */
    jt_CmdSetViewport(CB(0), 0, 1, &scene[0]);
    prepare_draw(&d, CB(0), 12, 0);
    assert(st->vp_jittered && actual[0].x == -0.125f && actual[1].x == 4.875f);
    jt_CmdSetViewport(CB(0), 0, 1, &scene[0]);
    assert(!st->vp_jittered && actual[1].x == 5); /* partial update restored untouched slot */
    end_pass_common(&d, CB(0));

    VkViewport small = {0, 0, 32, 32, 0, 1};
    VkViewport edge = {-2048, 0, 1280, 720, 0, 1};
    begin_pass_common(&d, CB(0), &pass);
    jt_CmdSetViewportWithCount(CB(0), 1, &small);
    st->pipe.dynamic_vp_count = 1;
    st->pipe.dynamic_vp = 0;
    prepare_draw(&d, CB(0), 12, 0);
    assert(!st->vp_jittered && actual[0].x == 0);
    jt_CmdSetViewportWithCount(CB(0), 1, &edge);
    prepare_draw(&d, CB(0), 12, 0);
    assert(!st->vp_jittered && actual[0].x == -2048);
    end_pass_common(&d, CB(0));
    pass.all_ldr = 1;
    begin_pass_common(&d, CB(0), &pass);
    jt_CmdSetViewportWithCount(CB(0), 1, &scene[1]);
    prepare_draw(&d, CB(0), 12, 0);
    assert(!st->vp_jittered && at_get(&d.inferred_flip_y) == 2 && st->recorded.draws_jit == 3);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
}

static void VKAPI_CALL mock_bind(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipeline pipe) {
    assert(point == VK_PIPELINE_BIND_POINT_GRAPHICS && pipe);
}

static void static_viewport_storage_test(void) {
    struct dev d;
    init_dev(&d);
    d.create_gp = mock_gp;
    d.destroy_pipe = destroy_gp;
    d.set_vp = mock_vp;
    d.bind_pipe = mock_bind;
    driver_status = VK_SUCCESS;
    VkPipeline lib, executable;
    VkViewport supplied[MAX_VPS], saved[MAX_VPS];
    VkPipelineViewportStateCreateInfo viewport = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .pViewports = supplied};
    VkGraphicsPipelineLibraryCreateInfoEXT pre = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT,
        .flags = VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT};
    VkGraphicsPipelineCreateInfo part = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &pre, .pViewportState = &viewport, .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR};
    VkPipelineLibraryCreateInfoKHR link = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
        .libraryCount = 1, .pLibraries = &lib};
    VkGraphicsPipelineCreateInfo combined = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &link};
    for (uint32_t n = 1; n <= MAX_VPS; ++n) {
        for (uint32_t i = 0; i < n; ++i)
            supplied[i] = saved[i] = (VkViewport){(float)i, 720, 1280, -720, 0, 1};
        viewport.viewportCount = n;
        assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &part, NULL, &lib) == VK_SUCCESS);
        memset(supplied, 0, sizeof(supplied));
        assert(pipeline(&d, lib).static_vp_count == n);
        assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &combined, NULL, &executable) == VK_SUCCESS);
        jt_DestroyPipeline(DEVICE, lib, NULL);
        /* Neither the original application array nor the library is live. */
        actual_count = 0;
        jt_CmdBindPipeline(CB(0), VK_PIPELINE_BIND_POINT_GRAPHICS, executable);
        assert(actual_count == n && !memcmp(actual, saved, n * sizeof(*saved)));
        jt_DestroyPipeline(DEVICE, executable, NULL);
        const struct cb_state *st = cb_get(&d, CB(0), 0);
        assert(st->orig_vp_count == n && !memcmp(st->orig_vps, saved, n * sizeof(*saved)));
    }
    /* A dynamic viewport array is ignored and must never be copied. */
    VkDynamicState dynamic = VK_DYNAMIC_STATE_VIEWPORT;
    VkPipelineDynamicStateCreateInfo states = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 1, .pDynamicStates = &dynamic};
    part.pDynamicState = &states;
    viewport.pViewports = (const VkViewport *)(uintptr_t)1;
    assert(jt_CreateGraphicsPipelines(DEVICE, NULL, 1, &part, NULL, &lib) == VK_SUCCESS);
    assert(pipeline(&d, lib).dynamic_vp && !pipeline(&d, lib).static_vp_count);
    jt_DestroyPipeline(DEVICE, lib, NULL);
    assert(!d.pipes.live && sizeof(struct pipe_info) == 12);
    map_free_ptrs(&d.pipes);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
}

static void dispatch_test(void) {
    struct dev d, other = {0};
    init_dev(&d);
    char key2;
    other.key = &key2;
    set_device_slot(1, &other);
    assert(dev_of(&other.key) == &other && dev_of(DEVICE) == &d);
    set_device_slot(1, NULL);
    assert(dev_of(&other.key) == NULL && dev_of(DEVICE) == &d);

    /* More dispatchable handles than slots guarantee collisions. Recycle
     * half the addresses in a different pool while the others stay live. */
    dkey objects[1024];
    for (unsigned i = 0; i < 1024; ++i) {
        objects[i] = &dispatch;
        struct cb_state *st = cb_get(&d, (VkCommandBuffer)&objects[i], 1);
        st->pool = (VkCommandPool)(uintptr_t)(1 + (i % 2));
        st->recorded.draws = i + 1;
    }
    jt_DestroyCommandPool(DEVICE, (VkCommandPool)1, NULL);
    assert(d.cbs.live == 512);
    for (unsigned i = 0; i < 1024; ++i) {
        VkCommandBuffer cb = (VkCommandBuffer)&objects[i];
        struct cb_state *st = cb_get(&d, cb, 0);
        if (i % 2) assert(st && st->recorded.draws == i + 1);
        else {
            assert(!st);
            st = cb_get(&d, cb, 1);
            assert(st && !st->recorded.draws);
            st->pool = (VkCommandPool)3;
            jt_FreeCommandBuffers(DEVICE, (VkCommandPool)3, 1, &cb);
            assert(!cb_get(&d, cb, 0));
        }
    }
    jt_DestroyCommandPool(DEVICE, (VkCommandPool)2, NULL);
    assert(!d.cbs.live);
    for (unsigned i = 0; i < 1024; ++i) assert(!cb_get(&d, (VkCommandBuffer)&objects[i], 0));
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
}

static void VKAPI_CALL mock_render(VkCommandBuffer cb, const VkRenderingInfo *ri) {}
static VkResult VKAPI_CALL mock_render_pass(VkDevice device, const VkRenderPassCreateInfo *ci,
                                           const VkAllocationCallbacks *alloc, VkRenderPass *out) {
    *out = (VkRenderPass)1;
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL mock_render_pass2(VkDevice device, const VkRenderPassCreateInfo2 *ci,
                                            const VkAllocationCallbacks *alloc, VkRenderPass *out) {
    *out = (VkRenderPass)2;
    return VK_SUCCESS;
}

static void attachment_test(void) {
    struct dev d;
    init_dev(&d);
    d.begin_rendering = d.begin_rendering_khr = mock_render;
    d.create_rp = mock_render_pass;
    d.create_rp2 = d.create_rp2_khr = mock_render_pass2;
    at_set(&d.latched_flip_y, 1);
    struct cb_state *st = cb_get(&d, CB(0), 1);
    VkRenderingAttachmentInfo color = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = (VkImageView)1, .resolveImageView = (VkImageView)2};
    VkRenderingAttachmentInfo ds = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = (VkImageView)3};
    VkRenderingInfo info = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .colorAttachmentCount = 1,
        .pColorAttachments = &color, .pStencilAttachment = &ds, .renderArea = {{0, 0}, {1280, 720}}};
    assert(map_put(&d.views, 1, (uint64_t)VK_FORMAT_R16G16B16A16_SFLOAT << 8));
    assert(map_put(&d.views, 3, (uint64_t)VK_FORMAT_D32_SFLOAT_S8_UINT << 8));
    jt_CmdBeginRendering(CB(0), &info);
    assert(!st->pass_eligible && value[0] == 0); /* stencil aspect only */
    info.pDepthAttachment = &ds;
    assert(map_put(&d.views, 2, ((uint64_t)VK_FORMAT_B8G8R8A8_UNORM << 8) | 1));
    jt_CmdBeginRenderingKHR(CB(0), &info);
    assert(st->pass_eligible && value[0] != 0); /* ignored resolve field */
    color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    jt_CmdBeginRendering(CB(0), &info);
    assert(!st->pass_eligible && value[0] == 0); /* actual swapchain resolve */
    color.resolveMode = VK_RESOLVE_MODE_NONE;
    color.imageView = (VkImageView)4;
    jt_CmdBeginRendering(CB(0), &info);
    assert(!st->pass_eligible && value[0] == 0); /* untracked color */

    VkAttachmentDescription a = {0};
    VkAttachmentReference ref = {.attachment = 0};
    VkSubpassDescription sub = {.pDepthStencilAttachment = &ref};
    VkRenderPassCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &a, .subpassCount = 1, .pSubpasses = &sub};
    VkAttachmentDescription2 a2 = {.sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2};
    VkAttachmentReference2 ref2 = {.sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2, .attachment = 0};
    VkSubpassDescription2 sub2 = {.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2, .pDepthStencilAttachment = &ref2};
    VkRenderPassCreateInfo2 ci2 = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2,
        .attachmentCount = 1, .pAttachments = &a2, .subpassCount = 1, .pSubpasses = &sub2};
    for (int depth = 0; depth <= 1; ++depth) {
        a.format = a2.format = depth ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_S8_UINT;
        VkRenderPass rp;
        uint64_t bits;
        assert(jt_CreateRenderPass(DEVICE, &ci, NULL, &rp) == VK_SUCCESS);
        assert(map_get(&d.rps, H(rp), &bits) && ((bits >> 9) & 1u) == (unsigned)depth);
        assert(jt_CreateRenderPass2KHR(DEVICE, &ci2, NULL, &rp) == VK_SUCCESS);
        assert(map_get(&d.rps, H(rp), &bits) && ((bits >> 9) & 1u) == (unsigned)depth);
    }
    map_free(&d.rps);
    map_free(&d.views);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
}

#ifdef VK_EXT_shader_object
static unsigned shader_calls;
static void VKAPI_CALL mock_shaders(VkCommandBuffer cb, uint32_t n,
                                    const VkShaderStageFlagBits *stages, const VkShaderEXT *shaders) {
    assert(n == 1 && stages && !shaders);
    shader_calls++;
}
static void shader_object_test(void) {
    struct dev d;
    init_dev(&d);
    d.bind_shaders = mock_shaders;
    const VkShaderStageFlagBits compute = VK_SHADER_STAGE_COMPUTE_BIT, vertex = VK_SHADER_STAGE_VERTEX_BIT;
    struct cb_state *st = cb_get(&d, CB(0), 1);
    struct pass_desc p = {.w = 1280, .h = 720, .has_depth = 1, .colours = 1};
    at_set(&d.latched_flip_y, 1);
    begin_pass_common(&d, CB(0), &p);
    st->has_pipe = st->pipe.patched = 1;
    jt_CmdBindShadersEXT(CB(0), 1, &compute, NULL);
    prepare_draw(&d, CB(0), 30, 0);
    assert(st->has_pipe && st->recorded.draws_jit == 1);
    jt_CmdBindShadersEXT(CB(0), 1, &vertex, NULL);
    prepare_draw(&d, CB(0), 30, 0);
    assert(!st->has_pipe && st->recorded.draws_jit == 1);
    end_pass_common(&d, CB(0));

    at_set(&cfg.mode, MODE_VIEWPORT);
    d.vp_min = -2048;
    d.vp_max = 2047;
    d.set_vp = mock_vp;
    begin_pass_common(&d, CB(0), &p);
    st->has_pipe = st->pipe.depth_write = st->pipe.dynamic_vp = 1;
    VkViewport vp = {0, 0, 1280, 720, 0, 1};
    jt_CmdSetViewport(CB(0), 0, 1, &vp);
    prepare_draw(&d, CB(0), 30, 0);
    assert(st->vp_jittered && actual[0].x != 0);
    jt_CmdBindShadersEXT(CB(0), 1, &vertex, NULL);
    assert(!st->vp_jittered && !st->has_pipe && actual[0].x == 0 && shader_calls == 3);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
}
#endif

static unsigned at_gp_calls, at_gp_destroys;
static VkShaderModule at_last_vs;
static VkPipeline at_last_linked_pre;
static VkResult VKAPI_CALL at_mock_sm(VkDevice device, const VkShaderModuleCreateInfo *ci,
                                      const VkAllocationCallbacks *alloc, VkShaderModule *module) {
    static uintptr_t seq = 500;
    *module = SM(++seq);
    return VK_SUCCESS;
}
static void VKAPI_CALL at_destroy_sm(VkDevice device, VkShaderModule module, const VkAllocationCallbacks *alloc) {}
static VkResult VKAPI_CALL at_mock_gp(VkDevice device, VkPipelineCache cache, uint32_t count,
                                      const VkGraphicsPipelineCreateInfo *infos,
                                      const VkAllocationCallbacks *alloc, VkPipeline *out) {
    at_last_vs = VK_NULL_HANDLE;
    at_last_linked_pre = VK_NULL_HANDLE;
    for (uint32_t s = 0; s < infos[0].stageCount; ++s)
        if (infos[0].pStages[s].stage == VK_SHADER_STAGE_VERTEX_BIT) at_last_vs = infos[0].pStages[s].module;
    for (const VkBaseInStructure *p = infos[0].pNext; p; p = p->pNext) {
        if (p->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) {
            const VkPipelineLibraryCreateInfoKHR *pl = (const VkPipelineLibraryCreateInfoKHR *)p;
            if (pl->libraryCount >= 1) at_last_linked_pre = pl->pLibraries[0];
        }
    }
    for (uint32_t i = 0; i < count; ++i) out[i] = PIPE(900 + (++at_gp_calls));
    return VK_SUCCESS;
}
static void VKAPI_CALL at_destroy_gp(VkDevice device, VkPipeline pipe, const VkAllocationCallbacks *alloc) {
    ++at_gp_destroys;
}

static void alpha_test_skip_test(void) {
    /* Minimal synthetic SPIR-V fragment modules for opaque, OpKill, OpDemote, OpTerminate */
    static const uint32_t frag_opaque[] = {
        SPV_MAGIC, 0x00010000u, 0, 4, 0,
        SPV_WORD(SPV_OP_ENTRY_POINT, 4), SPV_EXEC_FRAGMENT, 1, 0x00006e61u,
        SPV_WORD(SPV_OP_RETURN, 1),
    };
    static const uint32_t frag_kill[] = {
        SPV_MAGIC, 0x00010000u, 0, 4, 0,
        SPV_WORD(SPV_OP_ENTRY_POINT, 4), SPV_EXEC_FRAGMENT, 1, 0x00006e61u,
        SPV_WORD(SPV_OP_KILL, 1),
    };
    static const uint32_t frag_demote[] = {
        SPV_MAGIC, 0x00010000u, 0, 4, 0,
        SPV_WORD(SPV_OP_ENTRY_POINT, 4), SPV_EXEC_FRAGMENT, 1, 0x00006e61u,
        SPV_WORD(SPV_OP_DEMOTE_TO_HELPER_INVOCATION, 1),
        SPV_WORD(SPV_OP_RETURN, 1),
    };
    static const uint32_t frag_term[] = {
        SPV_MAGIC, 0x00010000u, 0, 4, 0,
        SPV_WORD(SPV_OP_ENTRY_POINT, 4), SPV_EXEC_FRAGMENT, 1, 0x00006e61u,
        SPV_WORD(SPV_OP_TERMINATE_INVOCATION, 1),
    };
    assert(!spv_frag_has_discard(vert, sizeof(vert) / 4));
    assert(!spv_frag_has_discard(frag_opaque, sizeof(frag_opaque) / 4));
    assert(spv_frag_has_discard(frag_kill, sizeof(frag_kill) / 4));
    assert(spv_frag_has_discard(frag_demote, sizeof(frag_demote) / 4));
    assert(spv_frag_has_discard(frag_term, sizeof(frag_term) / 4));

    struct dev d;
    init_dev(&d);
    d.has_bda = 1;
    d.bda_addr = 0x1000;
    d.create_sm = at_mock_sm;
    d.destroy_sm = at_destroy_sm;
    d.create_gp = at_mock_gp;
    d.destroy_pipe = at_destroy_gp;
    at_gp_calls = at_gp_destroys = 0;

    VkShaderModule vs = 0, fs_op = 0, fs_dm = 0;
    VkShaderModuleCreateInfo ci_vs = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(vert), vert };
    VkShaderModuleCreateInfo ci_op = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(frag_opaque), frag_opaque };
    VkShaderModuleCreateInfo ci_dm = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(frag_demote), frag_demote };
    assert(jt_CreateShaderModule(DEVICE, &ci_vs, NULL, &vs) == VK_SUCCESS);
    assert(jt_CreateShaderModule(DEVICE, &ci_op, NULL, &fs_op) == VK_SUCCESS);
    assert(jt_CreateShaderModule(DEVICE, &ci_dm, NULL, &fs_dm) == VK_SUCCESS);
    assert(d.variants.live == 1 && d.frag_discard.live == 1);

    /* 0. With default skip_alpha_test=0, alpha-tested pipeline still gets patched VS (Z-prepass safe) */
    VkPipelineShaderStageCreateInfo stages_op[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", NULL },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs_op, "main", NULL },
    };
    VkPipelineShaderStageCreateInfo stages_at[2] = { stages_op[0], stages_op[1] };
    stages_at[1].module = fs_dm;
    VkGraphicsPipelineCreateInfo gp = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gp.stageCount = 2; gp.pStages = stages_at;
    VkPipeline p_def = 0, p_op = 0, p_at = 0, p_a2c = 0;
    at_set(&cfg.skip_alpha_test, 0);
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp, NULL, &p_def) == VK_SUCCESS);
    assert(at_last_vs != vs && pipeline(&d, p_def).patched && pipeline(&d, p_def).alpha_test);
    jt_DestroyPipeline(DEVICE, p_def, NULL);
    at_gp_destroys = 0;

    /* 1. Opt-in skip_alpha_test=1: monolithic opaque pipeline still gets patched VS */
    at_set(&cfg.skip_alpha_test, 1);
    gp.pStages = stages_op;
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp, NULL, &p_op) == VK_SUCCESS);
    assert(at_last_vs != vs && pipeline(&d, p_op).patched && !pipeline(&d, p_op).alpha_test);

    /* 2. Monolithic alpha-tested (OpDemoteToHelperInvocation) pipeline stays unpatched */
    gp.pStages = stages_at;
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp, NULL, &p_at) == VK_SUCCESS);
    assert(at_last_vs == vs && !pipeline(&d, p_at).patched && pipeline(&d, p_at).alpha_test);

    /* 3. Monolithic alphaToCoverage pipeline stays unpatched even with opaque FS */
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.alphaToCoverageEnable = VK_TRUE;
    gp.pStages = stages_op;
    gp.pMultisampleState = &ms;
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp, NULL, &p_a2c) == VK_SUCCESS);
    assert(at_last_vs == vs && !pipeline(&d, p_a2c).patched && pipeline(&d, p_a2c).alpha_test);

    /* 4. DXVK GPL: PRE_RASTERIZATION lib creates companion unpatched_lib; linking with
     * alpha-tested FRAGMENT lib swaps to unpatched_lib, while opaque FRAGMENT lib keeps patched lib. */
    VkGraphicsPipelineLibraryCreateInfoEXT pre_part = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, NULL,
        VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT
    };
    VkGraphicsPipelineCreateInfo gp_pre = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &pre_part };
    gp_pre.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
    gp_pre.stageCount = 1; gp_pre.pStages = &stages_op[0];
    VkPipeline lib_pre = 0;
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp_pre, NULL, &lib_pre) == VK_SUCCESS);
    assert(d.unpatched_libs.live == 1 && pipeline(&d, lib_pre).patched);
    uint64_t ulib = 0;
    assert(map_get(&d.unpatched_libs, H(lib_pre), &ulib) && ulib != H(lib_pre));
#ifdef VK_KHR_maintenance5
    /* The library bit may also come in the flags2 structure, which replaces the plain flags. */
    VkPipelineCreateFlags2CreateInfoKHR flags2 = {
        VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR, &pre_part, VK_PIPELINE_CREATE_LIBRARY_BIT_KHR };
    VkGraphicsPipelineCreateInfo gp_pre2 = gp_pre;
    VkPipeline lib_pre2 = 0;
    gp_pre2.pNext = &flags2; gp_pre2.flags = 0;
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp_pre2, NULL, &lib_pre2) == VK_SUCCESS);
    assert(d.unpatched_libs.live == 2 && pipeline(&d, lib_pre2).patched);
    jt_DestroyPipeline(DEVICE, lib_pre2, NULL);
    assert(d.unpatched_libs.live == 1);
    at_gp_destroys = 0;
#endif

    VkGraphicsPipelineLibraryCreateInfoEXT frag_part = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, NULL,
        VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT
    };
    VkGraphicsPipelineCreateInfo gp_fop = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &frag_part };
    gp_fop.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
    gp_fop.stageCount = 1; gp_fop.pStages = &stages_op[1];
    VkPipeline lib_fop = 0, lib_fat = 0;
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp_fop, NULL, &lib_fop) == VK_SUCCESS);
    assert(!pipeline(&d, lib_fop).alpha_test);

    VkGraphicsPipelineCreateInfo gp_fat = gp_fop;
    gp_fat.pStages = &stages_at[1];
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp_fat, NULL, &lib_fat) == VK_SUCCESS);
    assert(pipeline(&d, lib_fat).alpha_test);

    VkPipeline pair_op[2] = { lib_pre, lib_fop };
    VkPipelineLibraryCreateInfoKHR link_op = { VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR, NULL, 2, pair_op };
    VkGraphicsPipelineCreateInfo gp_link_op = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &link_op };
    VkPipeline linked_op = 0, linked_at = 0;
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp_link_op, NULL, &linked_op) == VK_SUCCESS);
    assert(at_last_linked_pre == lib_pre && pipeline(&d, linked_op).patched && !pipeline(&d, linked_op).alpha_test);

    VkPipeline pair_at[2] = { lib_pre, lib_fat };
    VkPipelineLibraryCreateInfoKHR link_at = { VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR, NULL, 2, pair_at };
    VkGraphicsPipelineCreateInfo gp_link_at = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &link_at };
    assert(jt_CreateGraphicsPipelines(DEVICE, VK_NULL_HANDLE, 1, &gp_link_at, NULL, &linked_at) == VK_SUCCESS);
    assert(at_last_linked_pre == (VkPipeline)(uintptr_t)ulib && !pipeline(&d, linked_at).patched && pipeline(&d, linked_at).alpha_test);

    /* Clean destroy including companion unpatched_lib */
    jt_DestroyPipeline(DEVICE, linked_at, NULL);
    jt_DestroyPipeline(DEVICE, linked_op, NULL);
    jt_DestroyPipeline(DEVICE, lib_fat, NULL);
    jt_DestroyPipeline(DEVICE, lib_fop, NULL);
    jt_DestroyPipeline(DEVICE, lib_pre, NULL);
    jt_DestroyPipeline(DEVICE, p_a2c, NULL);
    jt_DestroyPipeline(DEVICE, p_at, NULL);
    jt_DestroyPipeline(DEVICE, p_op, NULL);
    assert(d.pipes.live == 0 && d.unpatched_libs.live == 0 && at_gp_destroys == 9);
    jt_DestroyShaderModule(DEVICE, fs_dm, NULL);
    jt_DestroyShaderModule(DEVICE, fs_op, NULL);
    jt_DestroyShaderModule(DEVICE, vs, NULL);
    assert(d.variants.live == 0 && d.frag_discard.live == 0);
    map_free_ptrs(&d.variants);
    map_free(&d.frag_discard);
    map_free_ptrs(&d.pipes);
    map_free(&d.unpatched_libs);
    at_set(&cfg.skip_alpha_test, 0);
    set_device_slot(0, NULL);
}

int main(void) {
    map_test();
    feature_test();
    buffer_test();
    pipeline_test();
    alpha_test_skip_test();
    submission_test();
    viewport_test();
    static_viewport_storage_test();
    dispatch_test();
    attachment_test();
#ifdef VK_EXT_shader_object
    shader_object_test();
#endif
    puts("Jitter layer state checks passed");
    return 0;
}
