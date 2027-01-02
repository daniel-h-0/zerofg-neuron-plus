// Host proof for the worker's shared motion slot (publication.h). The
// real worker.cpp runs here at 720p. Only the RPC, allocation, pool,
// VTCM, cache and power boundary are doubles, in the manner of
// ../joined/protect/worker/host_test.cpp. Build and run with
// publish_test.sh. Scalar code only: nothing here says what HVX does.
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <malloc.h>
#define REQUIRE(x) do{if(!(x)){fprintf(stderr,"%s:%d: failed: %s\n",__FILE__,__LINE__,#x);exit(1);}}while(0)
using remote_handle64=uint64_t;
using uint64=uint64_t;
using qurt_addr_t=uintptr_t;
struct alignas(128) V {uint8_t v[128];};
void prefetch(const void*,int,int){}
constexpr int AEE_ENOMEMORY=810,AEE_EBADPARM=811;
constexpr int QURT_MEM_CACHE_FLUSH=1,QURT_MEM_CACHE_INVALIDATE=2,QURT_MEM_DCACHE=3;
struct tf_vtcm {int ctx;void* ptr;};
struct tf_pool {int n;};
using tf_task_fn=void(*)(void*,int,int);
namespace test {
constexpr int slot_fd=9,slot_bytes=8192;
void* planes[10];
int maps,leases,pools,votes;
void cleaned(uintptr_t p,int n);
}
uint64 tf_ticks(){static uint64 n=0;return ++n;}
void* tf_alloc(size_t n){
    auto* p=memalign(128,n+256);REQUIRE(p);memset(p,0,n+256);return p;
}
int HAP_mmap_get(int fd,void** p,uint64*){
    REQUIRE(fd>=0 && fd<10);*p=test::planes[fd];++test::maps;return 0;
}
int HAP_mmap_put(int){--test::maps;return 0;}
int qurt_mem_cache_clean(qurt_addr_t p,int n,int op,int kind){
    REQUIRE(!(p&127) && !(n&127) && n>0 && kind==QURT_MEM_DCACHE);
    if(op==QURT_MEM_CACHE_FLUSH)test::cleaned(p,n);
    else REQUIRE(op==QURT_MEM_CACHE_INVALIDATE);
    return 0;
}
extern "C" int tf_power(void*,int enable,int64_t*){test::votes+=enable?1:-1;return 0;}
int tf_vtcm_acquire(tf_vtcm* v,int n,unsigned){
    REQUIRE(!v->ctx);
    v->ptr=memalign(128,n);REQUIRE(v->ptr);memset(v->ptr,0xc5,n);
    v->ctx=1;++test::leases;return 0;
}
int tf_vtcm_release(tf_vtcm* v){REQUIRE(v->ctx);free(v->ptr);*v={};--test::leases;return 0;}
int tf_pool_init(tf_pool* p,int workers,int,int){p->n=workers;++test::pools;return 0;}
void tf_pool_destroy(tf_pool* p){p->n=0;--test::pools;}
int tf_pool_run(tf_pool* p,tf_task_fn f,void* work,int n){
    REQUIRE(p->n==4);
    for(int k=n-1;k>=0;k--)f(work,k,k%4);
    return 0;
}
// The legacy mode 9 x4 routine has no host equivalent. Fail if it runs.
namespace zr { struct Job; void paint_three(Job&,int){std::abort();} }
#include "worker-body.inc"
namespace {
uint8_t* image(int i){return static_cast<uint8_t*>(test::planes[i]);}
uint64_t digest(const uint8_t* p,size_t n){
    uint64_t h=1469598103934665603ull;
    for(size_t i=0;i<n;i++)h=(h^p[i])*1099511628211ull;
    return h;
}
// Whole frames only, and at least five of them.
std::vector<uint8_t> read_stream(const char* path,size_t frame){
    FILE* f=fopen(path,"rb");REQUIRE(f);
    REQUIRE(!fseek(f,0,SEEK_END));
    const long size=ftell(f);
    REQUIRE(size>=5*long(frame) && size%long(frame)==0 && !fseek(f,0,SEEK_SET));
    std::vector<uint8_t> stream(size);
    REQUIRE(fread(stream.data(),1,size,f)==size_t(size));
    fclose(f);
    return stream;
}
}
// publish_size_test.cpp takes only what is above.
#ifndef PUBLISH_SIZE_TEST
#include "neuron_pair.h"

namespace {
namespace mp=motion_pair;
constexpr unsigned char poison=0xa5;
int outputs_in_use;
bool untouched(){
    for(int k=0;k<outputs_in_use;k++){
        auto* p=image(3+k);
        if(p[0]!=poison || memcmp(p,p+1,zr::bytes-1))return false;
    }
    return true;
}
// The procedure of ideas/neural_upscale/neuron_motion.cpp, pair by pair.
struct Reference {
    std::unique_ptr<zr::State> state=std::make_unique<zr::State>();
    std::unique_ptr<zr::adaptive::Eighth[]> levels=std::make_unique<zr::adaptive::Eighth[]>(2);
    unsigned t=0;
    mp::Record next(const uint8_t* a,const uint8_t* b,int mode,uint32_t first,uint32_t second){
        using namespace neuron_pair;
        Job job{state.get(),a,b,nullptr,0,mode,2,false};
        Work work{job,levels.get(),3};
        estimate(work);
        return describe(work,++t,first,second);
    }
};
}

#ifdef PUBLISH_BASE
void test::cleaned(uintptr_t,int){}
#else
namespace {
namespace stack=zr::adaptive::stack;
// What a second processor can see: only lines the worker has cleaned.
alignas(128) unsigned char memory[test::slot_bytes];
struct Step {
    int offset,bytes;
    uint32_t word;
    stack::Seen cleaned,live;
    bool before_drawing;
};
std::vector<Step> steps;
stack::Expect expect;
// The bytes visible at the final cache clean, before the worker draws.
// Compare them with the post-call read before allowing an offline replay.
mp::Record early;
long long read_ns;
}
void test::cleaned(uintptr_t p,int n){
    auto base=uintptr_t(planes[slot_fd]);
    if(p<base || p>=base+slot_bytes)return;
    REQUIRE(p+n<=base+slot_bytes);
    memcpy(memory+(p-base),reinterpret_cast<const void*>(p),n);
    mp::Record ignored;
    stack::Head head;
    using Clock=std::chrono::steady_clock;
    const auto begin=Clock::now();
    const auto seen=stack::read(memory,expect,early,&head);
    read_ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-begin).count();
    Step s{int(p-base),n,0,seen,stack::read(planes[slot_fd],expect,ignored),untouched()};
    s.word=head.sequence;
    steps.push_back(s);
}
namespace {
// Packing in rows must give the bytes of the serial adapter, also when
// a camera value leaves the signed 16-bit range part of the way through.
int pack_equals_describe(){
    using namespace neuron_pair;
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Job j{state.get(),nullptr,nullptr,nullptr,0,zr::latest_mode,2,false};
    Work w{j,levels.get(),3};
    for(int y=0;y<ny;y++)for(int x=0;x<nx;x++)state->fine[y][x]={(x*7+y*3)%19-9,(x*5+y*11)%13-6,0};
    auto serial=[](tf_task_fn f,void* ctx,int n){for(int i=n-1;i>=0;i--)f(ctx,i,0);return 0;};
    int partial=0,cases=0;
    auto same=[&]{
        mp::Record got;
        memset(static_cast<void*>(&got),0x77,sizeof got);
        stack::Pack pack{w,got,{}};
        REQUIRE(!pack.fill(serial,5));
        auto want=describe(w,5,0,0);
        REQUIRE(!memcmp(&got,&want,sizeof got));
        bool any=false;
        for(auto& row:want.grid)for(auto& s:row)any|=s.camera_x || s.camera_y;
        partial+=any && !(want.flags & mp::camera);
        ++cases;
        return want.flags;
    };
    w.camera.valid=w.camera.guide=true;
    w.camera.model.p[0]=3.25f;
    w.camera.model.p[1]=-2.5f;
    REQUIRE(same()==(mp::local|mp::camera));
    w.camera.guide=false;
    REQUIRE(same()==mp::local);
    w.camera.guide=true;
    w.projected=true;
    w.camera.model.p[0]=60;
    w.camera.model.p[1]=0;
    w.camera.model.p[4]=90;
    REQUIRE(same()==mp::camera);
    for(float turn:{1500.f,1900.f,2000.f,2040.f,2060.f,2100.f,2500.f,6000.f,-2040.f,-2100.f})
        for(float bend:{0.f,90.f,-200.f,400.f})for(float rise:{0.f,700.f,-2050.f}){
            w.camera.model.p[0]=turn;
            w.camera.model.p[1]=rise;
            w.camera.model.p[4]=bend;
            same();
        }
    j.cut=true;
    REQUIRE(same()==mp::reset);
    REQUIRE(partial>0);
    fprintf(stderr,"pack equals describe in %d cases, %d of them end the camera field part way\n",cases,partial);
    return cases;
}
}
#endif

int main(int argc,char** argv){
    if(argc!=8 && argc!=9){
        fprintf(stderr,"usage: test STREAM.rgba MODE COUNT timed|clocked|split CACHE SCHEDULE off|on [REFERENCE.bin] or export NEW.bin\n");
        return 2;
    }
    const int mode=atoi(argv[2]),count=atoi(argv[3]),cache=atoi(argv[5]);
    const std::string entry=argv[4];
    unsigned schedule=unsigned(strtoul(argv[6],nullptr,16));
    const bool exporting=!strcmp(argv[7],"export");
    const bool on=exporting || !strcmp(argv[7],"on");
    REQUIRE(count>=1 && count<=3 && (on || !strcmp(argv[7],"off")));
    REQUIRE(entry=="timed" || entry=="clocked" || entry=="split");
    if(!schedule)schedule=count==1?0x102u:count==2?0x020103u:0x03020104u;
#ifdef PUBLISH_BASE
    REQUIRE(!on);
#endif
    const auto stream=read_stream(argv[1],zr::bytes);
    const int frames=int(stream.size()/zr::bytes);
    std::vector<uint32_t> name(frames);
    for(int i=0;i<frames;i++)name[i]=mp::checksum(stream.data()+size_t(i)*zr::bytes);
    std::vector<mp::Record> tool;
    FILE* output=nullptr;
    if(exporting){
        REQUIRE(argc==9 && mode>=61 && mode<=zr::latest_mode);
        output=fopen(argv[8],"wbx");
        REQUIRE(output);
    }else if(argc==9){
        FILE* f=fopen(argv[8],"rb");REQUIRE(f);
        tool.resize(frames-1);
        REQUIRE(fread(static_cast<void*>(tool.data()),sizeof(mp::Record),frames-1,f)==size_t(frames-1) && fgetc(f)==EOF);
        fclose(f);
    }
    for(int i=0;i<6;i++)test::planes[i]=tf_alloc(zr::bytes);
    test::planes[test::slot_fd]=memalign(128,test::slot_bytes);
    memset(test::planes[test::slot_fd],0xee,test::slot_bytes);

    remote_handle64 h=0;
    REQUIRE(!resident_open(nullptr,&h));
    int fds[6],lengths[6],shape[4];
    for(int i=0;i<6;i++){fds[i]=i;lengths[i]=zr::bytes;}
    REQUIRE(!resident_shape(h,shape,4) && shape[0]==1280 && shape[1]==720 && shape[2]==5120);
    REQUIRE(!resident_attach(h,fds,6,lengths,6,4,1));
    if(cache)REQUIRE(!resident_cache(h,cache));

    int equal=0,equal_tool=0;
#ifndef PUBLISH_BASE
    uint32_t tag=0x5a5a0001,generation=0,serial=0;
    bool armed=false;
    if(on){
        pack_equals_describe();
        memset(memory,0xee,sizeof memory);
        REQUIRE(resident_publish(h,test::slot_fd,100,tag)==AEE_EBADPARM);
        REQUIRE(resident_publish(h,2,test::slot_bytes,tag)==AEE_EBADPARM);
        REQUIRE(resident_publish(h,-1,4,0)==AEE_EBADPARM);
        REQUIRE(test::maps==6 && steps.empty());
        expect={tag,0,0,0,1,0,0};
        REQUIRE(!resident_publish(h,test::slot_fd,test::slot_bytes,tag));
        REQUIRE(test::maps==7 && steps.size()==1 && steps[0].offset==0 &&
                steps[0].bytes==int(sizeof(stack::Publication)) && steps[0].cleaned==stack::Seen::absent);
        armed=true;
    }
#endif
    auto load=[&](int frame,int plane){
        memcpy(image(plane),stream.data()+size_t(frame)*zr::bytes,zr::bytes);
    };
    // One real pair: frame `fa` is already in plane slot%3.
    auto pair=[&](int chain,int slot,int fa,int fb,Reference& reference,const mp::Record* file){
        load(fb,(slot+1)%3);
        outputs_in_use=count;
        for(int k=0;k<count;k++)memset(image(3+k),poison,zr::bytes);
        int order[5]={slot%3,(slot+1)%3,3,4,5},ticks[11];
#ifndef PUBLISH_BASE
        mp::Record want{};
        const bool shared=armed && mode>=stack::first_mode;
        if(armed){
            if(!slot)++generation;
            expect={tag,generation,uint32_t(slot),uint32_t(order[0]),uint32_t(order[1]),name[fa],name[fb]};
            if(shared)want=reference.next(image(order[0]),image(order[1]),mode,name[fa],name[fb]);
        }
        steps.clear();
#else
        (void)reference;(void)file;(void)fa;
#endif
        int rc;
        if(entry=="timed")rc=resident_timed(h,slot,mode,schedule,order,count+2,ticks,11);
        else rc=resident_clocked(h,slot,mode,schedule,16666667u,entry=="split",order,count+2,ticks,11);
        REQUIRE(!rc);
#ifndef PUBLISH_BASE
        if(shared){
            // Odd word alone, then the whole slot, then the even word.
            // No output byte had been written at any of the three.
            REQUIRE(steps.size()==3);
            for(auto& s:steps)REQUIRE(s.offset==0 && s.before_drawing);
            REQUIRE(steps[0].bytes==128 && steps[1].bytes==int(sizeof(stack::Publication)) && steps[2].bytes==128);
            REQUIRE(steps[0].word==serial+1 && steps[1].word==serial+1 && steps[2].word==serial+2);
            REQUIRE(steps[0].cleaned==stack::Seen::busy && steps[0].live==stack::Seen::busy);
            REQUIRE(steps[1].cleaned==stack::Seen::busy && steps[1].live==stack::Seen::busy);
            REQUIRE(steps[2].cleaned==stack::Seen::complete && steps[2].live==stack::Seen::complete);
            serial+=2;
            mp::Record got{};
            stack::Head head{};
            REQUIRE(stack::read(memory,expect,got,&head)==stack::Seen::complete);
            REQUIRE(head.sequence==serial && head.mode==uint32_t(mode) && head.count==uint32_t(count) &&
                    head.ready>0 && head.spent>0 && head.spent<head.ready && head.ready<uint32_t(ticks[3]));
            if(memcmp(&got,&want,sizeof got)){
                int cells=0;
                for(int y=0;y<mp::rows;y++)for(int x=0;x<mp::columns;x++)
                    cells+=memcmp(&got.grid[y][x],&want.grid[y][x],sizeof(mp::Sample))!=0;
                fprintf(stderr,"record %d.%d differs: flags %u against %u, %d cells\n",chain,slot,got.flags,want.flags,cells);
                exit(1);
            }
            REQUIRE(!memcmp(&early,&got,sizeof got));
            if(output && chain==0){
                REQUIRE(fwrite(&early,sizeof early,1,output)==1);
                fprintf(stderr,"early pair=%d flags=%u read_ns=%lld\n",slot,early.flags,read_ns);
            }
            ++equal;
            if(file){
                REQUIRE(!memcmp(&got,file,sizeof got));
                ++equal_tool;
            }
            // Another pair's request must not take this record.
            auto other=expect;
            other.slot++;
            REQUIRE(stack::read(memory,other,got)==stack::Seen::stale);
            other=expect;
            other.generation++;
            REQUIRE(stack::read(memory,other,got)==stack::Seen::stale);
            other=expect;
            other.first=expect.second;
            REQUIRE(stack::read(memory,other,got)==stack::Seen::stale);
            fprintf(stderr,"record %d.%d flags %u equal\n",chain,slot,want.flags);
        }else REQUIRE(steps.empty());
#endif
        if(entry=="split"){
            int later[11];
            REQUIRE(!resident_remaining(h,later,11));
        }
        printf("pair %d.%d cut %d",chain,slot,ticks[10]);
        for(int k=0;k<count;k++)printf(" %016llx",(unsigned long long)digest(image(3+k),zr::bytes));
        printf("\n");
    };
    Reference first;
    load(0,0);
    for(int i=0;i+1<frames;i++)pair(0,i,i,i+1,first,tool.empty() || mode!=69?nullptr:&tool[i]);
    // The client starts a new source sequence at slot zero.
    Reference second;
    load(0,0);
    pair(1,0,0,2,second,nullptr);
#ifndef PUBLISH_BASE
    if(on){
        // A new word from the host starts again from an empty slot.
        mp::Record got{};
        tag=0x5a5a0002;
        steps.clear();
        REQUIRE(!resident_publish(h,test::slot_fd,test::slot_bytes,tag) && test::maps==7);
        REQUIRE(stack::read(memory,expect,got)==stack::Seen::stale);
        expect.tag=tag;
        REQUIRE(stack::read(memory,expect,got)==stack::Seen::absent);
        generation=serial=0;
    }
#endif
    pair(2,1,2,3,second,nullptr);
#ifndef PUBLISH_BASE
    if(on){
        steps.clear();
        REQUIRE(!resident_publish(h,-1,0,0) && test::maps==6 && steps.empty());
        armed=false;
    }
#endif
    pair(3,2,3,4,second,nullptr);
#ifndef PUBLISH_BASE
    if(on){
        mp::Record got{};
        // Disarmed: the slot keeps the previous pair, or nothing below first_mode.
        expect.slot=2;
        REQUIRE(steps.empty() && stack::read(memory,expect,got)==
                (mode>=stack::first_mode?stack::Seen::stale:stack::Seen::absent));
    }
#endif
    REQUIRE(!resident_close(h));
    if(output)REQUIRE(!fclose(output));
    REQUIRE(!test::maps && !test::pools && !test::leases && !test::votes);
    if(on)fprintf(stderr,"records equal %d, of them against the tool's file %d\n",equal,equal_tool);
    return 0;
}
#endif
