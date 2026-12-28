/* Exercise the cache without a driver. Run inside an empty temporary directory. */
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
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
static unsigned made, freed, fetches;
static pthread_t renderer;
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
    assert(h == handle && d == dev && pthread_equal(renderer, pthread_self()));
    fetches++;
    if (!out) *n = incomplete == 2 ? JSR_PIPELINE_MAX + 1 : sizeof(token);
    else {
        assert(*n == sizeof(token));
        if (incomplete == 3) { --*n; return VK_SUCCESS; }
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
/* Block the disk write without blocking the renderer or calling the driver
 * from the writer. A replaced pending snapshot must release its storage. */
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int pause_write, entered, completed, no_thread;
static void controlled_write(struct jsr_pipeline_store *s, const char *root, void *p, size_t n) {
    assert(!pthread_equal(renderer, pthread_self()));
    pthread_mutex_lock(&gate);
    entered++;
    pthread_cond_signal(&changed);
    while (pause_write) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    jsr_pipeline_write(s, root, p, n);
    pthread_mutex_lock(&gate);
    completed++;
    pthread_cond_signal(&changed);
    pthread_mutex_unlock(&gate);
}
static int start_writer(pthread_t *id, const pthread_attr_t *attr, void *(*fn)(void *), void *arg) {
    return no_thread ? EAGAIN : pthread_create(id, attr, fn, arg);
}
#define jsr_pipeline_write controlled_write
#define pthread_create start_writer
#include "jsr_pipeline_checkpoint.h"
#undef pthread_create
#undef jsr_pipeline_write

static void interrupt_session(int before_write) {
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        renderer = pthread_self();
        struct jsr_pipeline_writer w = JSR_PIPELINE_WRITER_INIT;
        pause_write = before_write;
        entered = completed = 0;
        expected = 1;
        assert(jsr_pipeline_begin(&store, ".", dev, lookup, &props) == handle);
        token.payload++;
        jsr_pipeline_checkpoint(&w, &store, ".", dev);
        pthread_mutex_lock(&gate);
        while (!(before_write ? entered : completed)) pthread_cond_wait(&changed, &gate);
        _exit(0);  /* Android may kill an idle app without a compositor teardown. */
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
    if (!before_write) token.payload++;
    session(1, 0);
}

/* Permit the wrapper header, then fail in the middle of the payload.
 * Constrain only a child in this temporary test directory. */
static void short_write(void) {
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        renderer = pthread_self();
        struct jsr_pipeline_writer w = JSR_PIPELINE_WRITER_INIT;
        expected = 1;
        assert(jsr_pipeline_begin(&store, ".", dev, lookup, &props) == handle);
        uint64_t previous = store.loaded;
        struct rlimit limit;
        assert(!getrlimit(RLIMIT_FSIZE, &limit));
        limit.rlim_cur = sizeof(struct jsr_pipeline_blob) + 1;
        assert(signal(SIGXFSZ, SIG_IGN) != SIG_ERR && !setrlimit(RLIMIT_FSIZE, &limit));
        token.payload++;
        jsr_pipeline_checkpoint(&w, &store, ".", dev);
        assert(w.active);
        jsr_pipeline_finish(&w);
        assert(store.loaded == previous && store.cache == handle);
        char tmp[96];
        snprintf(tmp, sizeof(tmp), JSR_PIPELINE_FILE ".%ld.tmp", (long)getpid());
        assert(access(tmp, F_OK) && errno == ENOENT);
        jsr_pipeline_end(&store, ".", dev, 0);
        _exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
    session(1, 0);
}
static void checkpoints(void) {
    struct jsr_pipeline_writer w = JSR_PIPELINE_WRITER_INIT;
    expected = 1;
    assert(jsr_pipeline_begin(&store, ".", dev, lookup, &props) == handle);
    unsigned before = fetches;
    jsr_pipeline_checkpoint(&w, &store, ".", (VkDevice)7);
    assert(fetches == before);
    token.payload++;
    for (incomplete = 1; incomplete <= 3; incomplete++)
        jsr_pipeline_checkpoint(&w, &store, ".", dev);
    incomplete = 0;
    no_thread = 1;
    jsr_pipeline_checkpoint(&w, &store, ".", dev);
    no_thread = 0;
    assert(!w.active);
    jsr_pipeline_end(&store, ".", dev, 0);
    token.payload--;
    session(1, 0);

    assert(jsr_pipeline_begin(&store, ".", dev, lookup, &props) == handle);
    pause_write = 1;
    entered = completed = 0;
    token.payload++;
    jsr_pipeline_checkpoint(&w, &store, ".", dev);
    pthread_mutex_lock(&gate);
    while (!entered) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    for (int i = 0; i < 5; i++) {
        token.payload++;
        jsr_pipeline_checkpoint(&w, &store, ".", dev);
    }
    assert(store.cache == handle && made == freed + 1);
    pthread_mutex_lock(&gate);
    pause_write = 0;
    pthread_cond_signal(&changed);
    pthread_mutex_unlock(&gate);
    jsr_pipeline_finish(&w);
    assert(!w.active && entered == 2 && completed == 2);
    struct stat a, b;
    assert(!stat(JSR_PIPELINE_FILE, &a));
    jsr_pipeline_end(&store, ".", dev, 1);
    assert(!stat(JSR_PIPELINE_FILE, &b) && a.st_ino == b.st_ino);
    session(1, 0);
    interrupt_session(1);
    interrupt_session(0);
    short_write();

    /* The private directory must still be trusted at write time. A later
     * clean teardown retries the rejected write using the live cache. */
    assert(jsr_pipeline_begin(&store, ".", dev, lookup, &props) == handle);
    token.payload++;
    uint64_t previous = store.loaded;
    assert(!chmod(".", 0777));
    jsr_pipeline_checkpoint(&w, &store, ".", dev);
    jsr_pipeline_finish(&w);
    assert(store.loaded == previous && !chmod(".", 0700));
    jsr_pipeline_end(&store, ".", dev, 1);
    session(1, 0);
}
int main(void) {
    renderer = pthread_self();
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
    checkpoints();
    return 0;
}
