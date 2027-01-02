// The owner's FastRPC calls, bound on first use and not through DT_NEEDED.
// With a direct dependency, a phone whose linker cannot resolve the vendor
// library ends the owner before main. Here the same phone gets an error
// code and a reason on stderr, before any DSP session is requested.
#include "AEEStdErr.h"
#include "remote.h"
#include "rpcmem.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#ifdef __ANDROID__
#include <android/dlext.h>
#endif

// Every FastRPC import of owner.cpp and the generated stub.
#define SYMBOLS(X) \
    X(remote_session_control) X(remote_handle64_open) X(remote_handle64_close) \
    X(remote_handle64_invoke) X(fastrpc_mmap) X(fastrpc_munmap) \
    X(rpcmem_alloc) X(rpcmem_to_fd) X(rpcmem_free)

// The types are the SDK's own. A changed prototype does not compile.
static struct {
#define FIELD(name) __typeof__(&name) name;
    SYMBOLS(FIELD)
} rpc;
static int bound;

#ifdef __ANDROID__
static void* open_sphal_cdsprpc(const char** sphal_reason) {
    // An executable launched from /data/app/.../lib/arm64 runs in linkerconfig's
    // isolated [system] default namespace, which does not search /vendor/lib64.
    // Loading through the exported "sphal" namespace resolves libcdsprpc.so and
    // its vendor/VNDK dependencies without putting /vendor/lib64 in LD_LIBRARY_PATH.
    typedef struct android_namespace_t* (*get_exported_ns_fn)(const char*);
    void* dla = dlopen("libdl_android.so", RTLD_NOW | RTLD_LOCAL);
    if (!dla) {
        *sphal_reason = dlerror();
        return NULL;
    }
    get_exported_ns_fn get_ns = (get_exported_ns_fn)dlsym(dla, "android_get_exported_namespace");
    if (!get_ns) {
        *sphal_reason = dlerror();
        return NULL;
    }
    struct android_namespace_t* sphal = get_ns("sphal");
    if (!sphal) {
        *sphal_reason = "sphal namespace unavailable";
        return NULL;
    }
    android_dlextinfo ext = {0};
    ext.flags = ANDROID_DLEXT_USE_NAMESPACE;
    ext.library_namespace = sphal;
    void* library = android_dlopen_ext("libcdsprpc.so", RTLD_NOW | RTLD_LOCAL, &ext);
    if (!library) *sphal_reason = dlerror();
    return library;
}
#endif

static void bind_library(void) {
    // Never closed: the library keeps threads and exit handlers of its own.
    void* library = dlopen("libcdsprpc.so", RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char* first_reason = dlerror();
        char first_copy[256];
        snprintf(first_copy, sizeof first_copy, "%s",
                 first_reason ? first_reason : "cannot load libcdsprpc.so");
#ifdef __ANDROID__
        const char* sphal_reason = NULL;
        library = open_sphal_cdsprpc(&sphal_reason);
        if (!library) {
            fprintf(stderr, "FastRPC unavailable: %s (sphal: %s)\n",
                    first_copy, sphal_reason ? sphal_reason : "cannot load libcdsprpc.so");
            return;
        }
#else
        fprintf(stderr, "FastRPC unavailable: %s\n", first_copy);
        return;
#endif
    }
    int missing = 0;
#define BIND(name) \
    rpc.name = (__typeof__(&name))dlsym(library, #name); \
    if (!rpc.name) { \
        fprintf(stderr, "FastRPC unavailable: libcdsprpc.so has no " #name "\n"); \
        ++missing; \
    }
    SYMBOLS(BIND)
    bound = !missing;
}

// One attempt for the process. All nine symbols or none, so a partial
// library can never begin a session that it could not finish or close.
static int ready(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, bind_library);
    return bound;
}

// Each call passes through once and returns the library's own result.
// A refused DSP start must never be repeated from here.
int remote_session_control(uint32_t req, void* data, uint32_t datalen) {
    return ready() ? rpc.remote_session_control(req, data, datalen) : AEE_EUNSUPPORTED;
}
int remote_handle64_open(const char* name, remote_handle64* ph) {
    return ready() ? rpc.remote_handle64_open(name, ph) : AEE_EUNSUPPORTED;
}
int remote_handle64_close(remote_handle64 h) {
    return ready() ? rpc.remote_handle64_close(h) : AEE_EUNSUPPORTED;
}
int remote_handle64_invoke(remote_handle64 h, uint32_t dwScalars, remote_arg* pra) {
    return ready() ? rpc.remote_handle64_invoke(h, dwScalars, pra) : AEE_EUNSUPPORTED;
}
int fastrpc_mmap(int domain, int fd, void* addr, int offset, size_t length, enum fastrpc_map_flags flags) {
    return ready() ? rpc.fastrpc_mmap(domain, fd, addr, offset, length, flags) : AEE_EUNSUPPORTED;
}
int fastrpc_munmap(int domain, int fd, void* addr, size_t length) {
    return ready() ? rpc.fastrpc_munmap(domain, fd, addr, length) : AEE_EUNSUPPORTED;
}
void* rpcmem_alloc(int heapid, uint32 flags, int size) {
    return ready() ? rpc.rpcmem_alloc(heapid, flags, size) : NULL;
}
int rpcmem_to_fd(void* po) {
    return ready() ? rpc.rpcmem_to_fd(po) : -1;
}
void rpcmem_free(void* po) {
    if (ready()) rpc.rpcmem_free(po);
}
