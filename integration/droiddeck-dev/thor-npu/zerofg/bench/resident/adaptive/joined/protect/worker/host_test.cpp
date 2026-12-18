// Execute the generated worker control flow on a host with only the RPC,
// allocation, threads, DMA and power boundary replaced by test doubles.
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include <algorithm>
#include <string>
#include <new>
#include <malloc.h>
using remote_handle64=uint64_t;
using uint64=uint64_t;
using qurt_addr_t=uintptr_t;
struct alignas(128) V {uint8_t v[128];};
void prefetch(const void*,int,int){}
constexpr int AEE_ENOMEMORY=810,AEE_EBADPARM=811,broken=812;
constexpr int QURT_MEM_CACHE_FLUSH=1,QURT_MEM_CACHE_INVALIDATE=2,QURT_MEM_DCACHE=3;
struct tf_vtcm {int ctx;void* ptr;};
struct tf_pool {int n;};
using tf_task_fn=void(*)(void*,int,int);
namespace test {
void* planes[9];
int maps,leases,pools,votes,invalidated,flushed,passes;
bool fail_alloc,fail_flush,fail_acquire,fail_release,fail_pool;
}
uint64 tf_ticks(){static uint64 n=0;return ++n;}
void* tf_alloc(size_t n){
    if(test::fail_alloc)return nullptr;
    auto* p=memalign(128,n+256);assert(p);memset(p,0,n+256);return p;
}
int HAP_mmap_get(int fd,void** p,uint64*){*p=test::planes[fd];++test::maps;return 0;}
int HAP_mmap_put(int){--test::maps;return 0;}
int qurt_mem_cache_clean(qurt_addr_t p,int n,int op,int kind){
    assert(!(p&127) && n==8294400 && kind==QURT_MEM_DCACHE);
    if(op==QURT_MEM_CACHE_INVALIDATE){++test::invalidated;return 0;}
    assert(op==QURT_MEM_CACHE_FLUSH);++test::flushed;
    return test::fail_flush?broken:0;
}
extern "C" int tf_power(void*,int enable,int64_t*){test::votes+=enable?1:-1;return 0;}
int tf_vtcm_acquire(tf_vtcm* v,int n,unsigned){
    if(test::fail_acquire)return broken;
    assert(!v->ctx);
    v->ptr=memalign(128,n);assert(v->ptr);memset(v->ptr,0xc5,n);
    v->ctx=1;++test::leases;return 0;
}
int tf_vtcm_release(tf_vtcm* v){
    assert(v->ctx);free(v->ptr);*v={};--test::leases;
    return test::fail_release?broken:0;
}
int tf_pool_init(tf_pool* p,int workers,int,int){p->n=workers;++test::pools;return 0;}
void tf_pool_destroy(tf_pool* p){p->n=0;--test::pools;}
int tf_pool_run(tf_pool*,tf_task_fn,void*,int);
// The legacy mode 9 x4 routine has no host equivalent. Fail if it runs.
namespace zr { struct Job; void paint_three(Job&,int){std::abort();} }
#include "worker-body.inc"
#include "adaptive/joined/protect/five.h"
#ifdef EXPERIMENT
namespace protect { const unsigned enabled=EXPERIMENT; }
#endif
int tf_pool_run(tf_pool* p,tf_task_fn f,void* work,int n){
    assert(p->n==4);
    for(int k=n-1;k>=0;k--){
        f(work,k,k%4);
#ifdef EXPERIMENT
        if(f==protect::Run::task && k==2){
            ++test::passes;
            if(test::fail_pool)return broken;
        }
#endif
    }
    return 0;
}

static remote_handle64 attach(int cache){
    remote_handle64 h=0;
    assert(!resident_open(nullptr,&h));
    int fds[9],lengths[9],shape[4];
    for(int i=0;i<9;i++){fds[i]=i;lengths[i]=zr::bytes;}
    assert(!resident_shape(h,shape,4) && shape[0]==1920 && shape[1]==1080 && shape[2]==7680);
    assert(!resident_attach(h,fds,9,lengths,9,4,1));
    if(cache)assert(!resident_cache(h,cache));
    return h;
}
static void close_session(remote_handle64 h){
    assert(!resident_close(h));
    assert(!test::pools && !test::leases && !test::votes && !test::maps);
}
static uint8_t* image(int i){return static_cast<uint8_t*>(test::planes[i]);}
static int request(remote_handle64 h,int i,int mode=70,unsigned schedule=0x102){
    int order[]={i%3,(i+1)%3,3+(i&1)*3},ticks[11];
    return resident_timed(h,i,mode,schedule,order,3,ticks,11);
}

static void replay(const char* root,int cache,const char* dest,bool sequence){
    auto h=attach(cache);
    test::invalidated=test::flushed=0;
    auto input=[&](int i){
        FILE* f=fopen((std::string(root)+"/frame"+std::to_string(i)).c_str(),"rb");
        assert(f && !fseek(f,1280*720,SEEK_SET));
        assert(fread(image(i%3),1,zr::bytes,f)==zr::bytes);
        fclose(f);
    };
    input(0);
    FILE* out=fopen(dest,"wb");assert(out);
    for(int i=0;i<(sequence?23:8);i++){
        input(i+1);
        assert(!request(h,i));
        assert(test::flushed==i+1 && test::invalidated==i+2);
        assert(get(h)->next==i+1);
        if(cache==32)assert(!test::leases && !get(h)->band && !get(h)->local);
        auto* m=image(3+(i&1)*3);
        if(sequence && i<11)continue;
        assert(fwrite(m,1,zr::bytes,out)==zr::bytes);
    }
    // Same buffers, different pair IDs. The client restarts at slot zero.
    // Rendering must have exactly the same bytes as a freshly opened stream.
    input(0);input(1);
    assert(!request(h,0));
    std::vector<uint8_t> first(image(3),image(3)+zr::bytes);
    fclose(out);
    close_session(h);
    h=attach(cache);
    assert(!request(h,0));
    assert(!memcmp(first.data(),image(3),zr::bytes));
    close_session(h);
}

#if EXPERIMENT
static void errors(){
    using namespace test;
    auto h=attach(32);
    int order[]={0,1,3,4},ticks[11];
    assert(resident_timed(h,0,70,0,order,3,ticks,11)==AEE_EBADPARM);
    assert(!get(h)->guard && !leases);
    fail_alloc=true;assert(request(h,0)==AEE_ENOMEMORY);fail_alloc=false;
    assert(!leases && !get(h)->guard && get(h)->next==-1);
    assert(!request(h,0));
    auto* ctx=get(h)->guard;assert(ctx && ctx->history.valid);
    assert(resident_timed(h,1,70,0x102,order,3,ticks,11)==AEE_EBADPARM);
    assert(!ctx->history.valid && !leases);
    assert(!request(h,0));
    fail_acquire=true;assert(request(h,1)==broken);fail_acquire=false;
    assert(!ctx->history.valid && !leases);
    assert(!request(h,0));
    fail_pool=true;assert(request(h,1)==broken);fail_pool=false;
    assert(!ctx->history.valid && !leases && get(h)->next==-1);
    assert(request(h,2)==AEE_EBADPARM);
    assert(!request(h,0));
    fail_flush=true;assert(request(h,1)==broken);fail_flush=false;
    assert(!ctx->history.valid && !leases && get(h)->next==-1);
    assert(!request(h,0));
    fail_release=true;assert(request(h,1)==broken);fail_release=false;
    assert(!ctx->history.valid && !leases);
    int old=passes;
    assert(!request(h,0,69) && !request(h,1,70,0x104));
    assert(!resident_timed(h,0,70,0x020103,order,4,ticks,11));
    assert(!resident_process(h,0,70,order,3,ticks,11));
    assert(old==passes && !ctx->history.valid);
    assert(!request(h,0));
    old=passes;
    protect::Ticket cut(ctx,1);
    assert(!cut.finish(cut.draw(get(h)->guard,get(h)->pool,70,0x102,order,1,true,image(0),image(1),image(3))));
    assert(passes==old && !ctx->history.valid);
    close_session(h);
    h=attach(0);assert(!get(h)->guard);close_session(h);
}
#endif

int main(int argc,char** argv){
    if(argc!=4 && (argc!=5 || strcmp(argv[4],"sequence")))return 2;
    for(auto& p:test::planes)p=tf_alloc(zr::bytes);
    replay(argv[1],atoi(argv[2]),argv[3],argc==5);
#if EXPERIMENT
    if(atoi(argv[2])==32)errors();
#else
    assert(!test::passes);
#endif
    for(auto* p:test::planes)free(p);
    puts("worker replay passed");
}
