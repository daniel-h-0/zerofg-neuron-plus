// Worker side of publication.h, 720p only. Called once per real pair
// after Work::refined, when the cut decision is final and no picture
// has been drawn. Packing is ported from profile.cpp.
#pragma once
#include "publication.h"
#include "../../../../../ideas/neural_upscale/neuron_pair.h"

namespace zr::adaptive::stack {
// The same bytes as neuron_pair::describe(w,index,0,0), one grid row
// per task and written in place: nothing of record size on a stack.
struct Pack {
    const Work& w;
    mp::Record& out;
    int16_t stop[mp::rows];
    static void row(void* ptr,int y,int){
        auto& p=*static_cast<Pack*>(ptr);
        auto& w=p.w;
        auto& out=p.out;
        p.stop[y]=-1;
        for(int x=0;x<mp::columns;x++){
            mp::Sample s{};
            if(out.flags & mp::local){
                auto m=w.job.s->fine[y][x];
                s.dx=int16_t(-16*m.x);
                s.dy=int16_t(-16*m.y);
            }
            if(out.flags & mp::camera){
                Project::Step step(View::coord(x*32+16-W/2),View::coord(y*32+16-H/2),w.camera.model);
                auto a=step.tap(0,-1.f);
                int dx=16*a.x+a.fx,dy=16*a.y+a.fy;
                if(dx < -32768 || dy < -32768 || dx > 32767 || dy > 32767){
                    if(p.stop[y]<0)p.stop[y]=int16_t(x);
                }else{
                    s.camera_x=int16_t(dx);
                    s.camera_y=int16_t(dy);
                }
            }
            out.grid[y][x]=s;
        }
    }
    template<class Run> int fill(Run&& run,uint32_t index){
        out.magic=0x314d535a; // "ZSM1"
        out.w=mp::width;
        out.h=mp::height;
        out.index=index;
        out.flags=out.first=out.second=out.reserved=0;
        if(w.job.cut)out.flags=mp::reset;
        else{
            if(w.camera.valid && w.camera.guide)out.flags|=mp::camera;
            if(w.moving() || w.scroll.active)out.flags|=mp::local;
        }
        if(int rc=run(row,static_cast<void*>(this),int(mp::rows)))return rc;
        // A very wide rotation can leave the signed range. The serial
        // adapter drops the camera flag at the first such site in
        // raster order and writes no camera value from there on.
        for(int y=0;y<mp::rows;y++)if(stop[y]>=0){
            out.flags&=~mp::camera;
            for(int j=y;j<mp::rows;j++)for(int i=j==y?stop[y]:0;i<mp::columns;i++)
                out.grid[j][i].camera_x=out.grid[j][i].camera_y=0;
            break;
        }
        return 0;
    }
};

// Three cleans, in this order: the odd sequence word alone, then the
// whole slot, then the even sequence word. Memory therefore never
// holds an even word next to an unfinished record, also when the cache
// writes a line back early. A failed step leaves the word odd.
template<class Run,class Clean,class Ticks>
void publish(Publication* out,uint32_t& serial,const Work& w,const Head& id,uint64_t start,
             Run&& run,Clean&& clean,Ticks&& ticks){
    const uint64_t began=ticks();
    out->head.sequence=serial+1;
    if(clean(static_cast<void*>(out),int(sizeof(Head))))return;
    out->head.size=sizeof(Publication);
    out->head.tag=id.tag;
    out->head.generation=id.generation;
    out->head.slot=id.slot;
    out->head.first=id.first;
    out->head.second=id.second;
    out->head.mode=id.mode;
    out->head.count=id.count;
    Pack pack{w,out->data,{}};
    if(pack.fill(run,id.slot+1))return;
    if(clean(static_cast<void*>(out),int(sizeof(Publication))))return;
    const uint64_t now=ticks();
    out->head.spent=uint32_t(now-began);
    out->head.ready=uint32_t(now-start);
    out->head.sequence=serial+=2;
    clean(static_cast<void*>(out),int(sizeof(Head)));
}
} // namespace zr::adaptive::stack
