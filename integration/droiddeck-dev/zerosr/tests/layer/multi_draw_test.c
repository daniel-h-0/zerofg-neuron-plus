/* VK_EXT_multi_draw with a fake device. Check the recording before the driver sees each call. */
#include <assert.h>
#include <stdio.h>
#include "../../layer/jitter_trial_layer.c"

static char dispatch;
static dkey key = &dispatch;
static struct dev d;
static struct cb_state *state;
static const int32_t vertex_offset = -7;
static unsigned forwarded;
static PFN_vkCmdDrawMultiEXT multi;
static PFN_vkCmdDrawMultiIndexedEXT idx;
static struct {
    const void *info;
    uint32_t count, instances, stride, draws;
    int indexed;
    const int32_t *offset;
} expected;

static void check(VkCommandBuffer cb, uint32_t count, const void *info, uint32_t instances,
                  uint32_t first, uint32_t stride, int indexed, const int32_t *offset) {
    assert(cb == (VkCommandBuffer)&key && count == expected.count && info == expected.info);
    assert(instances == expected.instances && first == 19 && stride == expected.stride);
    assert(indexed == expected.indexed && offset == expected.offset);
    assert(state->recorded.draws == expected.draws);
    ++forwarded;
}

static void VKAPI_CALL draw(VkCommandBuffer cb, uint32_t count, const VkMultiDrawInfoEXT *info,
                             uint32_t instances, uint32_t first, uint32_t stride) {
    check(cb, count, info, instances, first, stride, 0, NULL);
}
static void VKAPI_CALL indexed(VkCommandBuffer cb, uint32_t count, const VkMultiDrawIndexedInfoEXT *info,
                                uint32_t instances, uint32_t first, uint32_t stride, const int32_t *offset) {
    check(cb, count, info, instances, first, stride, 1, offset);
}
static PFN_vkVoidFunction VKAPI_CALL lookup(VkDevice device, const char *name) {
    assert(device == d.handle);
    if (!strcmp(name, "vkCmdDrawMultiEXT")) return (PFN_vkVoidFunction)d.draw_multi;
    if (!strcmp(name, "vkCmdDrawMultiIndexedEXT")) return (PFN_vkVoidFunction)d.draw_multi_idx;
    return NULL;
}

static void issue(int is_indexed, const void *info, uint32_t count, uint32_t instances,
                  uint32_t stride, uint32_t total, const int32_t *offset) {
    VkCommandBuffer cb = (VkCommandBuffer)&key;
    expected.info = info;
    expected.count = count;
    expected.instances = instances;
    expected.stride = stride;
    expected.draws += total > 0;
    expected.indexed = is_indexed;
    expected.offset = offset;
    if (instances) assert(multi_draw_count(info, count, stride, is_indexed) == total);
    unsigned before = forwarded;
    if (is_indexed) idx(cb, count, info, instances, 19, stride, offset);
    else multi(cb, count, info, instances, 19, stride);
    assert(forwarded == before + 1);
}

int main(void) {
    d.key = &dispatch;
    d.handle = (VkDevice)&d.key;
    d.gdpa = lookup;
    d.active_mode = MODE_SPIRV;
    set_device_slot(0, &d);
    assert(!vkGetDeviceProcAddr(d.handle, "vkCmdDrawMultiEXT"));
    assert(!vkGetDeviceProcAddr(d.handle, "vkCmdDrawMultiIndexedEXT"));
    d.draw_multi = draw;
    d.draw_multi_idx = indexed;
    d.active_mode = MODE_OFF;
    assert(vkGetDeviceProcAddr(d.handle, "vkCmdDrawMultiEXT") == (PFN_vkVoidFunction)draw);
    assert(vkGetDeviceProcAddr(d.handle, "vkCmdDrawMultiIndexedEXT") == (PFN_vkVoidFunction)indexed);
    d.active_mode = MODE_SPIRV;
    multi = (PFN_vkCmdDrawMultiEXT)vkGetDeviceProcAddr(d.handle, "vkCmdDrawMultiEXT");
    idx = (PFN_vkCmdDrawMultiIndexedEXT)vkGetDeviceProcAddr(d.handle, "vkCmdDrawMultiIndexedEXT");
    assert(multi == jt_CmdDrawMultiEXT && idx == jt_CmdDrawMultiIndexedEXT);
    state = cb_get(&d, (VkCommandBuffer)&key, 1);
    state->in_pass = state->has_pipe = state->pipe.patched = state->pass_eligible = 1;
    state->current = (struct phase){.mode = MODE_SPIRV, .period = 4, .w = 1280, .h = 720, .ix = -2, .iy = -6};

    for (int i = 0; i < 2; ++i) {
        struct { VkMultiDrawInfoEXT v; uint32_t pad[2]; } vertices[] = {{{7, 1}, {42, 42}}, {{8, 2}, {0}}};
        struct { VkMultiDrawIndexedInfoEXT i; uint32_t pad; } indices[] = {{{9, 1, 5}, 42}, {{7, 2, 3}, 0}};
        const void *info = i ? (const void *)&indices[0].i : (const void *)&vertices[0].v;
        uint32_t stride = i ? sizeof(indices[0]) : sizeof(vertices[0]);
        uint32_t size = i ? sizeof(indices[0].i) : sizeof(vertices[0].v);
        const int32_t *offset = i ? &vertex_offset : NULL;
        issue(i, info, 1, 2, 0, 1, NULL);
        issue(i, info, 2, 4, stride, 3, offset);
        issue(i, info, 2, 0, stride, 0, offset);
        issue(i, NULL, 0, 1, 0, 0, NULL);
        issue(i, NULL, 1, 1, 0, 0, NULL);
        issue(i, info, 2, 1, size - 4, 0, offset);
        issue(i, info, 2, 1, size + 1, 0, offset);
        vertices[0].v.vertexCount = vertices[1].v.vertexCount = 0;
        indices[0].i.indexCount = indices[1].i.indexCount = 0;
        issue(i, info, 2, 1, stride, 0, offset);
        vertices[0].v.vertexCount = indices[0].i.indexCount = UINT32_MAX - 1;
        vertices[1].v.vertexCount = indices[1].i.indexCount = 4;
        issue(i, info, 2, 1, stride, UINT32_MAX, offset);
        assert(state->recorded.draws_jit == (unsigned)(3 * (i + 1)));

        // A triangle assembled from two records only counts as fullscreen when non-indexed.
        state->current.mode = MODE_VIEWPORT;
        at_set(&cfg.skip, SKIP_FULLSCREEN);
        at_set(&cfg.req_dstate, 0);
        vertices[0].v.vertexCount = indices[0].i.indexCount = 1;
        vertices[1].v.vertexCount = indices[1].i.indexCount = 2;
        issue(i, info, 2, 1, stride, 3, offset);
        assert(state->recorded.skip_fs == 1);
        state->current.mode = MODE_SPIRV;
    }
    assert(state->recorded.passes_jit == 1 && state->recorded.draws_jit == 6);
    map_free_ptrs(&d.cbs);
    set_device_slot(0, NULL);
    puts("Multi-draw dispatch, stride, saturation and jitter recording passed");
}
