/* Exercise the cache without a driver. Run inside an empty temporary directory. */
#include <assert.h>
#include <vulkan/vulkan.h>
#include "jsr_pipeline_cache.h"

static const VkDevice dev = (VkDevice)1;
static const VkPipelineCache handle = (VkPipelineCache)2;
static struct jsr_pipeline_store store;
static struct {
    VkPipelineCacheHeaderVersionOne header;
    uint32_t payload;
} token = {{sizeof(VkPipelineCacheHeaderVersionOne), VK_PIPELINE_CACHE_HEADER_VERSION_ONE, 9, 2, {42}}, 123};
static VkPhysicalDeviceProperties props = {
    .driverVersion = 107, .vendorID = 9, .deviceID = 2, .pipelineCacheUUID = {42},
};
static unsigned made, freed;
static int failed, incomplete, expected;
static VKAPI_ATTR VkResult VKAPI_CALL create(VkDevice d, const VkPipelineCacheCreateInfo *ci,
                                             const VkAllocationCallbacks *a, VkPipelineCache *out) {
    assert(d == dev && !a && ci->sType == VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
    assert(!ci->pNext && !ci->flags);
    if (expected) {
        assert(ci->initialDataSize == sizeof(token));
        assert(memcmp(ci->pInitialData, &token, sizeof(token)) == 0);
    } else assert(!ci->initialDataSize && !ci->pInitialData);
    *out = handle;
    if (failed) return VK_ERROR_OUT_OF_HOST_MEMORY;
    made++;
    return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL fetch(VkDevice d, VkPipelineCache h, size_t *n, void *out) {
    assert(h == handle && d == dev);
    if (!out) *n = incomplete == 2 ? JSR_PIPELINE_MAX + 1 : sizeof(token);
    else {
        assert(*n == sizeof(token));
        if (incomplete) return VK_INCOMPLETE;
        memcpy(out, &token, sizeof(token));
    }
    return VK_SUCCESS;
}
static VKAPI_ATTR void VKAPI_CALL destroy(VkDevice d, VkPipelineCache h, const VkAllocationCallbacks *a) {
    assert(d == dev && h == handle && !a);
    freed++;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL lookup(VkDevice d, const char *name) {
    assert(d == dev);
    if (strcmp(name, "vkCreatePipelineCache") == 0) return (PFN_vkVoidFunction)create;
    if (strcmp(name, "vkGetPipelineCacheData") == 0) return (PFN_vkVoidFunction)fetch;
    if (strcmp(name, "vkDestroyPipelineCache") == 0) return (PFN_vkVoidFunction)destroy;
    assert(0);
    return NULL;
}
static void session(int warm, int save) {
    expected = warm;
    unsigned n = made;
    for (int k = 0; k < 4; k++)
        assert(jsr_pipeline_begin(&store, ".", dev, lookup, &props) == (failed ? VK_NULL_HANDLE : handle));
    assert(made == n + !failed);
    assert(!jsr_pipeline_begin(&store, ".", (VkDevice)8, lookup, &props));
    assert(!jsr_pipeline_begin(&store, ".", VK_NULL_HANDLE, lookup, &props));
    if (!failed) {
        jsr_pipeline_end(&store, ".", (VkDevice)8, 1);
        assert(store.cache == handle && store.owner == dev && freed == n);
    }
    jsr_pipeline_end(&store, ".", dev, save);
    jsr_pipeline_end(&store, ".", dev, save);
    assert(!store.tried && made == freed);
}
int main(void) {
    assert(access(JSR_PIPELINE_FILE, F_OK));
    assert(!jsr_pipeline_begin(&store, "absent", dev, lookup, &props));
    jsr_pipeline_end(&store, "absent", dev, 1);
    assert(!jsr_pipeline_begin(&store, ".", dev, NULL, &props));
    jsr_pipeline_end(&store, ".", dev, 1);
    assert(!mkdir("untrusted", 0700) && !chmod("untrusted", 0777));
    assert(!jsr_pipeline_begin(&store, "untrusted", dev, lookup, &props));
    jsr_pipeline_end(&store, "untrusted", dev, 1);
    assert(!symlink(".", "link") && jsr_pipeline_dir("link") == -1);
    session(0, 0);
    incomplete = 1;
    session(0, 1);
    incomplete = 2;
    session(0, 1);
    incomplete = 0;
    session(0, 1);
    struct stat st;
    assert(!stat(JSR_PIPELINE_FILE, &st) && (st.st_mode & 0777) == 0600);
    session(1, 1);
    failed = 1;
    session(1, 1);
    failed = 0;
    props.driverVersion++; session(0, 0); props.driverVersion--;
    props.deviceID++; session(0, 0); props.deviceID--;
    props.vendorID++; session(0, 0); props.vendorID--;
    props.pipelineCacheUUID[2]++; session(0, 0); props.pipelineCacheUUID[2]--;
    session(1, 1);
    assert(!chmod(JSR_PIPELINE_FILE, 0644)); session(0, 0);
    assert(!chmod(JSR_PIPELINE_FILE, 0600)); session(1, 0);
    int fd = open(JSR_PIPELINE_FILE, O_WRONLY);
    assert(fd >= 0 && pwrite(fd, "\x01", 1, st.st_size - 1) == 1 && !close(fd));
    session(0, 1);
    assert(!truncate(JSR_PIPELINE_FILE, st.st_size - 1));
    session(0, 1);
    assert(!rename(JSR_PIPELINE_FILE, "original"));
    assert(!symlink("original", JSR_PIPELINE_FILE)); session(0, 1);
    assert(!stat("original", &st) && st.st_nlink == 1);
    assert(!unlink(JSR_PIPELINE_FILE) && !mkfifo(JSR_PIPELINE_FILE, 0600));
    session(0, 1);
    session(1, 1);
    return 0;
}
