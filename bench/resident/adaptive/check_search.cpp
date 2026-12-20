// Hash the intermediate data too, so address, search and warp failures
// can be distinguished without exporting a recording from the simulator.
#include <stdio.h>
#include <stdlib.h>
#ifdef __hexagon__
#include "qurt.h"
#endif
#include "pipeline.h"
using namespace zr;
using namespace zr::adaptive;
static unsigned hash(const void* data,int n){
    const uint8_t* p=(const uint8_t*)data;
    unsigned v=1;
    for(int k=0;k<n;k+=4){
        uint32_t word;
        memcpy(&word,p+k,4);
        v=(v^word)*16777619u;
    }
    return v;
}
static void* allocate(int size){
#ifdef __hexagon__
    return memalign(128,size);
#else
    return aligned_alloc(128,size);
#endif
}
// Compare each nested interval with the host scalar scan. Saturation
// forces a tie at every displacement, including the padded HVX lanes.
static bool turn_intervals(Eighth* levels,FILE* out,bool saturated){
    constexpr int wide=H==720?60:96;
    constexpr int peak=32*4*Turn::half*Turn::half;
    for(int k=0;k<4;k++){
        Turn t(levels,k&1);
        t.beyond=k>0;
        t.wide_turn=k>=2;
        t.off_axis=k==3;
        for(int j=View::jobs;j-->0;)Turn::match(&t,j,0);
        if(saturated){
            if(t.still!=peak)return false;
            const int radius=k==0?Turn::radius:k==2?wide:60;
            for(int y=-t.extent();y<=t.extent();y++){
                auto v=t.row[Turn::extra+y];
                if(v.x!=-radius || v.y!=y || v.cost!=peak)return false;
            }
            if(t.beyond)for(auto v:t.local)if(v.x!=-Turn::radius || v.cost!=peak)return false;
            if(k==2)for(auto v:t.usual)if(v.x!=-60 || v.cost!=peak)return false;
        }
        fprintf(out,"turn %d %d %08x %08x %08x\n",k,t.still,hash(t.row,sizeof(t.row)),
                hash(t.local,sizeof(t.local)),hash(t.usual,sizeof(t.usual)));
        if(k==2){
            // Test both tangential directions, even if the original
            // motion happens to explain the center better than either.
            for(auto& v:t.row)v.cost=1<<28;
            for(int j=0;j<View::jobs;j++)Bank::another(&t,j,0);
            if(saturated)for(auto v:t.row)if(v.x!=-wide || v.cost!=peak)return false;
            fprintf(out,"roll %08x\n",hash(t.row,sizeof(t.row)));
        }
    }
    return true;
}

// The sparse search reaches into both sides of the padded rows.
// Compare all winners with the scalar scan, including rows clamped
// at either edge. A saturated pair has identical SAD at every offset.
static bool coarse_windows(Eighth* levels,Field& field,FILE* out,bool saturated){
    for(int j=0;j<ny;j++)anchored<true>(levels[0],levels[1],field,j);
    if(saturated)for(auto& row:field)for(auto m:row)
        if(m.x || m.y || m.cost!=2*4*4*255*2)return false;
    return fprintf(out,"coarse %08x\n",hash(field,sizeof(Field)))>0;
}

// Standalone search fixture. Requires no frame capture or precomputed fields.
extern "C" int main(int argc,char** argv){
    if(argc>2)return 1;
#ifdef __hexagon__
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 2;
#endif
    auto s=static_cast<State*>(allocate(sizeof(State)));
    auto e=static_cast<Eighth*>(allocate(2*sizeof(Eighth)));
    FILE* out=argc==2?fopen(argv[1],"wb"):stdout;
    if(!s || !e || !out)return 3;
    memset(e,0,sizeof(Eighth));
    memset(e+1,255,sizeof(Eighth));
    if(!turn_intervals(e,out,true))return 31;
    if(!coarse_windows(e,s->coarse,out,true))return 32;
    unsigned random=596021u;
    for(int k=0;k<2;k++){
        memset(e+k,k?255:0,sizeof(Eighth));
        for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
            random=random*1664525u+1013904223u;
            e[k].y[y][128+x]=uint8_t(random>>24);
        }
    }
    if(!turn_intervals(e,out,false))return 31;
    if(!coarse_windows(e,s->coarse,out,false))return 32;
    free(s);
    free(e);
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    return (argc==2?fclose(out):fflush(out))?4:0;
}
