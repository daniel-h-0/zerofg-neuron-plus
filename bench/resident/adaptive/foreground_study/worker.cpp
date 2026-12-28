// Compile once per tree under distinct namespace and entry point names.
// Never hand either worker the missing pictures or the scoring labels.
#include <cstdio>
#include <cstring>
#include "pipeline.h"
using namespace zr;
using namespace zr::adaptive;

#include "consumers.h"
#include "landings.h"
#ifdef STUDY_STROKES
#define ZFG_DETAIL
#include "joined/protect/worker/sparse/select.h"
#endif
#define STRING_(x) #x
#define STRING(x) STRING_(x)

extern "C" int ARM(const uint8_t* a,const uint8_t* b,int src,int count,int mode,
                   uint8_t* out,uint8_t* without,const char* clip,std::FILE* trace,uint8_t** variants) {
    static State state{};
    static Eighth levels[2]{};
    static Plans plans{};
#ifdef STUDY_LAYERS
    mode=71;
#endif
    if(mode>latest_mode)return -1;
    Job j{&state,a,b,out,src,mode,2,false};
    Work w{j,levels,count,false,&plans};
    w.run();
    int flags=(w.fg!=nullptr) | (w.projected<<1) | ((w.overlay!=nullptr)<<2) |
                    (j.cut<<3) | (w.scroll.active<<4) | (w.sheets.active<<5);
    if(rejected(w,0))flags|=64;
    if(w.fg && w.projected && exposure(*w.fg,0))flags|=128;
#ifdef STUDY_LAYERS
    // Public mode 71 has two independent render decisions. Repeat the
    // draw with either or both removed. The scorer verifies that removing
    // both reproduces the mode 70 image, including every alpha byte.
    if(!variants)return -3;
    if(w.scroll.layer.active)flags|=256;
    if(w.scroll.layer.parallax)flags|=512;
    if(count==1){
        auto replay=[&](int which){
            j.dest=variants[which];
            for(int k=0;k<draw_tasks;k++)w.render(k);
        };
        j.mode=70;
        replay(0);
        w.scroll.layer={};
        replay(2);
        j.mode=71;
        replay(1);
    }
#elif defined(STUDY_STROKES)
    // The desktop replay processes every consecutive real endpoint
    // exactly once. A new clip or a cut invalidates the selector history.
    if(!variants || count!=1 || mode!=70)return -3;
    std::memcpy(variants[0],out,bytes);
    static sparse::Storage saved{};
    bool chain=src>0 && saved.valid && saved.last==uint64_t(src);
    saved.valid=false;
    if(!j.cut){
        for(int k=0;k<sparse::tasks;k++)
            sparse::zone(saved,state.g,k,chain,a,b,out);
        saved.valid=true;
        saved.last=uint64_t(src)+1;
        for(const auto& zone:saved.zones)for(int k=0;k<2;k++)if(zone.tag[k]>=0){
            flags|=1024;
            if(zone.age[k]==4)flags|=2048;
        }
    }
#else
    if(variants && w.fg && !consumers(w,out,variants))return -2;
    if(variants && (flags&64) && !ordinary(w,out,variants[0],0))return -2;
#endif
    if(trace && (w.fg || rejected(w,0)))
        landings(trace,clip,STRING(ARM),w,out,variants && w.fg?variants[1]:nullptr);
    if(without && w.fg){
        w.fg=nullptr;
        j.dest=without;
        for(int k=0;k<draw_tasks;k++)w.render(k);
    }
    return flags;
}
