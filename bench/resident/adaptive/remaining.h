// Split only the drawing work. Run all input analysis, validation and
// layer decisions for the original schedule before narrowing the job.
// Keep the unmodified denominator even when one of the two subsets
// would reduce. Never carry VTCM source pixels across calls.
#pragma once
#include "bands.h"

namespace zr::adaptive {
struct Remaining {
    Job job{};
    Pair kind{};
    Sheets sheets{};
    Envelope line{};
    View camera{};
    Acceleration acceleration{};
    Scroll scroll{};
    bool projected=false,overlay=false,fg=false,rejected=false;
    bool passage=false,hud_mem=false;
    int count=0;

    static Schedule range(const Schedule& s,int total,int at,int size){
        Schedule q{};
        q.partial=size<total;
        q.d=s.span(total);
        for(int i=0;i<size;i++){
            q.n[i]=s.step(at+i);
            q.part[i]=Schedule::code(q.n[i],q.d);
        }
        return q;
    }
    // Full refers to the original external source mapping. A working
    // pair may have replaced its source pointers with local copies.
    void take(Work& full,const uint8_t* a,const uint8_t* b){
        job=full.job;
        kind=full.kind;
        sheets=full.sheets;
        line=full.line;
        camera=full.camera;
        acceleration=full.acceleration;
        scroll=full.scroll;
        projected=full.projected;
        passage=full.passage;
        hud_mem=full.hud_mem;
        // Like the motion field, the completed map stays in the session.
        // Reattach it from the stored plans when the later slots run.
        overlay=full.overlay!=nullptr;
        fg=full.fg!=nullptr;
        rejected=full.rejected!=nullptr;
        count=full.count-1;
        job.a=a;job.b=b;job.history=nullptr;
        job.dest=full.job.output(1);
        job.later[0]=count>1?full.job.output(2):nullptr;
        job.later[1]=nullptr;
        job.schedule=range(full.job.schedule,full.count,1,count);
        full.job.schedule=range(full.job.schedule,full.count,0,1);
        full.count=1;
        full.job.later[0]=full.job.later[1]=nullptr;
    }
    // Call only after the scene decision has been finalized and the
    // original motion field and vote plans are complete.
    Work restore(Plans& plans){
        Work w{job,nullptr,count,false,&plans};
        w.kind=kind;
        w.sheets=sheets;
        w.line=line;
        w.camera=camera;
        w.acceleration=acceleration;
        w.scroll=scroll;
        w.projected=projected;
        w.passage=passage;
        w.hud_mem=hud_mem;
        if(overlay)w.overlay=&plans.overlay;
        if(fg)w.fg=&plans.foreground;
        if(rejected)w.rejected=&plans.foreground;
        return w;
    }
};
} // namespace zr::adaptive
