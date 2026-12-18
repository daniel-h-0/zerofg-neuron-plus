// Verify bytes and measure a single isolated worker. This does not time a full pair.
#include "five.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#ifdef __hexagon__
#include "qurt.h"
#else
#include <chrono>
#endif

namespace {
using namespace five;
constexpr int bytes=width*height*4;
void* reserve(int size) {
#ifdef __hexagon__
    return memalign(128,size);
#else
    return aligned_alloc(128,(size+127)&~127);
#endif
}
unsigned long long ticks() {
#ifdef __hexagon__
    return qurt_get_core_pcycles();
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}

// Fold all pixels and history into 32 independent unsigned 32-bit streams.
// Simulator file I/O would otherwise dwarf the cost of the experiment.
bool signature(FILE* file,const void* data,int size){
    if(size%128)return false;
#ifdef __hexagon__
    V h=Q6_V_vsplat_R(1);
    auto* p=static_cast<const V*>(data);
    for(int i=0;i<size/128;i++){
        V v=Q6_V_vxor_VV(h,p[i]);
        h=Q6_Vw_vsub_VwVw(Q6_Vw_vadd_VwVw(Q6_Vw_vasl_VwR(v,16),Q6_Vw_vasl_VwR(v,6)),v);
    }
#else
    uint32_t h[32];
    for(auto& v:h)v=1;
    for(int i=0;i<size/4;i++){
        uint32_t x;
        memcpy(&x,static_cast<const uint8_t*>(data)+4*i,4);
        h[i%32]=(h[i%32]^x)*65599u;
    }
#endif
    return fwrite(&h,1,sizeof(h),file)==sizeof(h);
}

void fill(uint8_t* a,uint8_t* b,uint8_t* m,State& state){
    unsigned seed=7;
    auto random=[&](){seed=seed*1664525u+1013904223u;return seed>>24;};
    constexpr int sample=24;
    for(int i=0;i<width*sample;i++){
        bool match=random()<180;
        for(int k=0;k<3;k++){
            int j=4*i+k;
            a[j]=random();
            b[j]=match?a[j]:random();
            m[j]=random();
        }
        a[4*i+3]=b[4*i+3]=m[4*i+3]=255;
        state.cells[i/width][i%width]=uint8_t(random());
    }
    for(int i=sample;i<height;i+=sample){
        int n=width*sample;
        memcpy(a+i*width*4,a,n*4);
        memcpy(b+i*width*4,b,n*4);
        memcpy(m+i*width*4,m,n*4);
        memcpy(state.cells[i],state.cells,n);
    }
}
}

extern "C" int main(int argc,char** argv){
    if(argc!=2)return 1;
#ifdef __hexagon__
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 2;
#endif
    auto* a=(uint8_t*)reserve(bytes);
    auto* b=(uint8_t*)reserve(bytes);
    auto* m=(uint8_t*)reserve(bytes);
    void* mem=reserve(sizeof(State));
    void* work=reserve(sizeof(Scratch));
    if(!a||!b||!m||!mem||!work)return 3;
    State& state=*new(mem) State;
    Scratch& scratch=*new(work) Scratch;
    state.valid=true;
    state.last=0;
    if(apply(state,scratch,a,b,m,0,true) || state.valid)return 4;
    if(apply(state,scratch,a,b,m+1,1,false) || state.valid)return 5;
    fill(a,b,m,state);
    FILE* f=fopen(argv[1],"wb");
    if(!f)return 6;
    // Prime with a seeded history, then force a discontinuity in the sequence.
    state.valid=true;
    state.last=10;
    for(int pass=0;pass<6;pass++){
        int first=pass?20+pass:10;
        auto start=ticks();
        if(!apply(state,scratch,a,b,m,first,false))return 7;
        auto dt=ticks()-start;
        printf("stroke pass=%d ticks=%llu\n",pass,dt);
        if(pass==0 || pass==1 || pass==4){
            if(!signature(f,m,bytes) || !signature(f,state.cells,sizeof(state.cells)))return 8;
        }
        if(state.last!=uint64_t(first+1))return 9;
    }
    if(fclose(f))return 10;
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    free(work);free(mem);free(m);free(a);free(b);
    return 0;
}
