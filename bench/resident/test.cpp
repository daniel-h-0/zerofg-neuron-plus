#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef __hexagon__
#include "qurt.h"
#endif
using namespace zr;
static unsigned hash(const void* data, int n) {
    const uint8_t* p=(const uint8_t*)data;
    unsigned v=1;
    for(int k=0;k<n;k++) v=(v^p[k])*16777619u;
    return v;
}
extern "C" int main(int argc, char** argv) {
    if(argc!=3) return 1;
#ifdef __hexagon__
    auto* s=(State*)memalign(128,sizeof(State));
    auto* mem=(uint8_t*)memalign(128,5*bytes);
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK) return 2;
#else
    auto* s=(State*)aligned_alloc(128,sizeof(State));
    auto* mem=(uint8_t*)aligned_alloc(128,3*bytes);
#endif
    FILE* f=fopen(argv[1],"rb");
    FILE* out=fopen(argv[2],"wb");
    if (!s || !mem || !f || !out) return 3;
    memset(s,0,sizeof(State));
    for(int pair=0;pair<2;pair++) {
        if(!pair && fread(mem,1,bytes,f)!=bytes) return 4;
        if(fseek(f,bytes,SEEK_CUR) || fread(mem+bytes,1,bytes,f)!=bytes) return 5;
        Job job{s,mem,mem+bytes,mem+bytes*2,pair,9,2,false};
        for(int j=0;j<qh;j++) prepare(job,j);
        for(int j=0;j<ny;j++) search(job,j);
        for(int j=0;j<ny;j++) refine(job,j);
        fprintf(out,"%08x %08x %08x\n",hash(s->g,sizeof(s->g)),hash(s->coarse,sizeof(s->coarse)),hash(s->fine,sizeof(s->fine)));
#ifdef __hexagon__
        for(int j=0;j<H/8;j++) paint_three(job,j);
        for(int k=0;k<3;k++) fprintf(out,"%08x\n",hash(job.dest+bytes*k,bytes));
#else
        for(int k=1;k<4;k++) {
            job.phase=k;
            for(int j=0;j<H/8;j++) paint(job,j);
            fprintf(out,"%08x\n",hash(job.dest,bytes));
        }
#endif
        memcpy(mem,mem+bytes,bytes);
    }
    fclose(f);
    fclose(out);
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    free(s);
    free(mem);
    return 0;
}
