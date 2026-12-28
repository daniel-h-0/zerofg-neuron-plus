/* A private Vulkan pipeline cache, loaded once on first pipeline construction
 * with checkpoints and a final save on normal teardown. Keep
 * the path local to this installation, never in a profile or game folder. */
#ifndef JSR_PIPELINE_CACHE_H
#define JSR_PIPELINE_CACHE_H
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { JSR_PIPELINE_MAX = 4 * 1024 * 1024 };
#define JSR_PIPELINE_FILE "zerosr-pipelines-v1.bin"
struct jsr_pipeline_blob {
    uint32_t version, driver, abi, bytes;
    uint64_t fingerprint;
};
struct jsr_pipeline_store {
    VkPipelineCache cache;
    VkDevice owner;
    PFN_vkGetPipelineCacheData fetch;
    PFN_vkDestroyPipelineCache destroy;
    uint8_t uuid[VK_UUID_SIZE];
    uint32_t vendor, device, driver;
    int tried;
    uint64_t loaded;
};
/* Detect partial writes or accidental corruption in addition to comparing
 * the embedded Vulkan header. The cache directory must be trusted. */
static uint64_t jsr_pipeline_fingerprint(const void *data, size_t size) {
    const unsigned char *p = (const unsigned char *)data;
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; i++) h = (h ^ p[i]) * UINT64_C(1099511628211);
    return h;
}
static int jsr_pipeline_valid(const struct jsr_pipeline_store *s, const void *p, size_t bytes) {
    VkPipelineCacheHeaderVersionOne h;
    if (bytes < sizeof(h) || bytes > JSR_PIPELINE_MAX) return 0;
    memcpy(&h, p, sizeof(h));
    return h.headerSize == sizeof(h) && h.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           h.vendorID == s->vendor && h.deviceID == s->device &&
           !memcmp(h.pipelineCacheUUID, s->uuid, sizeof(s->uuid));
}
static int jsr_pipeline_io(int fd, void *data, size_t n, int save) {
    unsigned char *p = (unsigned char *)data;
    while (n) {
        ssize_t r = save ? write(fd, p, n) : read(fd, p, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return 0;
        p += r;
        n -= (size_t)r;
    }
    return 1;
}
static int jsr_pipeline_dir(const char *dir) {
    int fd = open(dir, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) || st.st_uid != geteuid() || (st.st_mode & 0022)) {
        close(fd);
        return -1;
    }
    return fd;
}
static void *jsr_pipeline_load(struct jsr_pipeline_store *s, int dir, size_t *size) {
    *size = 0;
    int fd = openat(dir, JSR_PIPELINE_FILE, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) return NULL;
    struct stat st;
    struct jsr_pipeline_blob h;
    void *data = NULL;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
        !(st.st_mode & 0077) && st.st_nlink == 1 && jsr_pipeline_io(fd, &h, sizeof(h), 0) &&
        h.version == 1 && h.abi == sizeof(void *) && h.driver == s->driver &&
        h.bytes >= sizeof(VkPipelineCacheHeaderVersionOne) && h.bytes <= JSR_PIPELINE_MAX &&
        st.st_size == (off_t)(sizeof(h) + h.bytes)) {
        data = malloc(h.bytes);
        if (data && jsr_pipeline_io(fd, data, h.bytes, 0) && jsr_pipeline_valid(s, data, h.bytes) &&
            h.fingerprint == jsr_pipeline_fingerprint(data, h.bytes)) {
            s->loaded = h.fingerprint;
            *size = h.bytes;
        } else {
            free(data);
            data = NULL;
        }
    }
    close(fd);
    return data;
}
static void jsr_pipeline_save(struct jsr_pipeline_store *s, int dir, void *data, size_t n) {
    if (!jsr_pipeline_valid(s, data, n)) return;
    struct jsr_pipeline_blob h = {1, s->driver, sizeof(void *), (uint32_t)n, jsr_pipeline_fingerprint(data, n)};
    if (s->loaded == h.fingerprint) return;
    char tmp[96];
    snprintf(tmp, sizeof(tmp), JSR_PIPELINE_FILE ".%ld.tmp", (long)getpid());
    int fd = openat(dir, tmp, O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0) return;
    int ok = jsr_pipeline_io(fd, &h, sizeof(h), 1) && jsr_pipeline_io(fd, data, n, 1);
    if (close(fd) || !ok || renameat(dir, tmp, dir, JSR_PIPELINE_FILE)) unlinkat(dir, tmp, 0);
    else s->loaded = h.fingerprint;
}
static VkPipelineCache jsr_pipeline_begin(struct jsr_pipeline_store *s, const char *root, VkDevice dev,
                                         PFN_vkGetDeviceProcAddr get, const VkPhysicalDeviceProperties *p) {
    if (s->tried) return dev && dev == s->owner ? s->cache : VK_NULL_HANDLE;
    s->tried = 1;
    if (!get || !p || !dev) return VK_NULL_HANDLE;
    s->owner = dev;
    PFN_vkCreatePipelineCache create = (PFN_vkCreatePipelineCache)get(dev, "vkCreatePipelineCache");
    s->fetch = (PFN_vkGetPipelineCacheData)get(dev, "vkGetPipelineCacheData");
    s->destroy = (PFN_vkDestroyPipelineCache)get(dev, "vkDestroyPipelineCache");
    if (!create || !s->fetch || !s->destroy) return VK_NULL_HANDLE;
    int dir = jsr_pipeline_dir(root);
    if (dir < 0) return VK_NULL_HANDLE;
    s->vendor = p->vendorID;
    s->device = p->deviceID;
    s->driver = p->driverVersion;
    memcpy(s->uuid, p->pipelineCacheUUID, sizeof(s->uuid));
    VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    void *data = jsr_pipeline_load(s, dir, &ci.initialDataSize);
    close(dir);
    ci.pInitialData = data;
    if (create(dev, &ci, NULL, &s->cache) != VK_SUCCESS) s->cache = VK_NULL_HANDLE;
    free(data);
    return s->cache;
}
/* Fetch on the render thread. A short or failed driver read never replaces
 * a working cache. The caller owns the complete byte array on success. */
static void *jsr_pipeline_snapshot(struct jsr_pipeline_store *s, VkDevice dev, size_t *n) {
    *n = 0;
    if (s->fetch(dev, s->cache, n, NULL) != VK_SUCCESS ||
        *n < sizeof(VkPipelineCacheHeaderVersionOne) || *n > JSR_PIPELINE_MAX) return NULL;
    void *data = malloc(*n);
    size_t written = *n;
    if (data && s->fetch(dev, s->cache, &written, data) == VK_SUCCESS && written == *n)
        return data;
    free(data);
    return NULL;
}
static void jsr_pipeline_write(struct jsr_pipeline_store *s, const char *root, void *data, size_t n) {
    int dir = jsr_pipeline_dir(root);
    if (dir < 0) return;
    jsr_pipeline_save(s, dir, data, n);
    close(dir);
}
static void jsr_pipeline_end(struct jsr_pipeline_store *s, const char *root, VkDevice dev, int save) {
    if (s->cache) {
        if (s->owner != dev) return;
        if (save) {
            size_t n;
            void *data = jsr_pipeline_snapshot(s, dev, &n);
            if (data) {
                jsr_pipeline_write(s, root, data, n);
                free(data);
            }
        }
        s->destroy(dev, s->cache, NULL);
    }
    memset(s, 0, sizeof(*s));
}
#endif
