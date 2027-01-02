// Host check of cdsprpc_dl.c. See check_cdsprpc_dl.sh. With MOCK this file
// is the stand-in libcdsprpc.so, and PARTIAL leaves two symbols out of it.
#undef NDEBUG
#include "AEEStdErr.h"
#include "remote.h"
#include "rpcmem.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { refused = 0x4e };

#ifdef MOCK
// A partial library must never be entered, not even through a symbol it has.
#ifdef PARTIAL
enum { partial = 1 };
#else
enum { partial = 0 };
#endif
#define CALL(ok) assert(!partial && (ok))
int remote_session_control(uint32_t req, void* data, uint32_t datalen) {
    CALL(req == 2 && datalen == sizeof(int));
    ++*(int*)data;
    return refused;
}
int remote_handle64_open(const char* name, remote_handle64* ph) {
    CALL(!strcmp(name, "file:///mock"));
    *ph = UINT64_C(0x1234567890);
    return 11;
}
int remote_handle64_close(remote_handle64 h) {
    CALL(h == UINT64_C(0x1234567890));
    return 12;
}
int remote_handle64_invoke(remote_handle64 h, uint32_t dwScalars, remote_arg* pra) {
    CALL(h == UINT64_C(0x1234567890) && dwScalars == 0x02010000 && pra->buf.nLen == 5);
    return 13;
}
int fastrpc_munmap(int domain, int fd, void* addr, size_t length) {
    CALL(domain == 3 && fd == 21 && !addr && length == 65536);
    return 15;
}
void* rpcmem_alloc(int heapid, uint32 flags, int size) {
    static int block;
    CALL(heapid == RPCMEM_HEAP_ID_SYSTEM && flags == RPCMEM_DEFAULT_FLAGS && size == 4096);
    return &block;
}
int rpcmem_to_fd(void* po) {
    CALL(po);
    return 16;
}
#ifndef PARTIAL
int fastrpc_mmap(int domain, int fd, void* addr, int offset, size_t length, enum fastrpc_map_flags flags) {
    CALL(domain == 3 && fd == 21 && !addr && offset == 7 && length == 65536 && flags == FASTRPC_MAP_FD);
    return 14;
}
void rpcmem_free(void* po) {
    *(int*)po = 17;
}
#endif
#else
static void expect_unavailable(void) {
    int calls = 0;
    remote_handle64 h = 99;
    remote_arg arg = {0};
    assert(remote_session_control(2, &calls, sizeof calls) == AEE_EUNSUPPORTED && !calls);
    assert(remote_handle64_open("file:///mock", &h) == AEE_EUNSUPPORTED && h == 99);
    assert(remote_handle64_invoke(h, 0, &arg) == AEE_EUNSUPPORTED);
    assert(remote_handle64_close(h) == AEE_EUNSUPPORTED);
    assert(fastrpc_mmap(3, 21, NULL, 7, 65536, FASTRPC_MAP_FD) == AEE_EUNSUPPORTED);
    assert(fastrpc_munmap(3, 21, NULL, 65536) == AEE_EUNSUPPORTED);
    assert(!rpcmem_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, 4096) && rpcmem_to_fd(&calls) == -1);
    rpcmem_free(&calls);
    assert(!calls);
}
int main(int argc, char** argv) {
    if (argc == 1) {
        // Each call arrives once, with its arguments, and its result comes back.
        int calls = 0;
        remote_handle64 h = 0;
        remote_arg arg = {0};
        arg.buf.nLen = 5;
        assert(remote_session_control(2, &calls, sizeof calls) == refused && calls == 1);
        assert(remote_handle64_open("file:///mock", &h) == 11 && h == UINT64_C(0x1234567890));
        assert(remote_handle64_invoke(h, 0x02010000, &arg) == 13 && remote_handle64_close(h) == 12);
        assert(fastrpc_mmap(3, 21, NULL, 7, 65536, FASTRPC_MAP_FD) == 14);
        assert(fastrpc_munmap(3, 21, NULL, 65536) == 15);
        int* block = rpcmem_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, 4096);
        assert(block && rpcmem_to_fd(block) == 16);
        rpcmem_free(block);
        assert(*block == 17);
        return 0;
    }
    expect_unavailable();
    // A library that turns up later changes nothing: there is one attempt.
    if (argc == 3) {
        assert(!rename(argv[1], argv[2]));
        expect_unavailable();
    }
    return 0;
}
#endif
