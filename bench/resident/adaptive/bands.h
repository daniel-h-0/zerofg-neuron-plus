// Fit both full-resolution sources in v73 local memory one band at a time.
// Each barrier completes before the next use of the window. No VTCM pixel
// is assumed to survive another RPC. The output stays in the caller's planes.
#pragma once
#include "pipeline.h"

namespace zr::adaptive {
struct Bands {
    static constexpr int rows=Project::window_rows,plane=rows*pitch,storage=2*plane;
    static_assert(storage+2*sizeof(Eighth)<=8*1024*1024);
    // The largest vertical motion is 64 + 4 + 2 + 1 = 71. A visibility
    // test can read 3/4 of the first motion plus the entire second motion.
    // Refinement may need the final motion past the last row being refined.
    static constexpr int reach=71,before=4,nearby=2;
    static_assert(rows%8==0);
    static_assert(nearby*32>=(3*reach+3)/4);
    static_assert(before*32>=reach+(3*reach+3)/4);
    // An inline pair can request instants outside the middle half of
    // its interval. A sample can then move by almost the full motion.
    static constexpr int longer=(reach+31)/32;
    static constexpr int padding=(2*reach+31)/32;
    static_assert(longer*32>=reach && padding*32>=2*reach);
    static constexpr int tasks_per_row=nx/group;
    Work& w;
    uint8_t* local;
    Job source;
    bool scroll=false;
    int first=0,base=0;
    int retained=0;
    // The incoming real is read in full to reduce luma before camera
    // search. If the current RPC already owns a first local window,
    // keep its matching RGBA rows in the same loads. The preceding
    // real needs a fresh read on continuations. Never infer retention
    // across RPCs, on resumed phases, or from the output planes.
    struct Prefix {
        static_assert(rows<=H);
        Work& work;
        uint8_t* buffer;
        bool allowed(bool leading)const{
            auto& j=work.job;
            return H==1080 && j.mode>=70 && buffer && !j.history &&
                   !work.local_levels && !leading;
        }
        static void stage(void* ctx,int row,int){
            auto& p=*static_cast<Prefix*>(ctx);
            auto& w=p.work;
            if(row>=rows/8)return w.prepare_row(row);
            auto& j=w.job;
            int a=j.src&1,b=1-a;
            Half* ha=j.mode>=70?&j.s->h[a]:nullptr;
            Half* hb=j.mode>=70?&j.s->h[b]:nullptr;
            for(int n=2*row;n<2*row+2;n++){
                if(!j.src)shrink<true>(j.a,j.s->g[a],n,p.buffer,ha);
                shrink<true>(j.b,j.s->g[b],n,p.buffer+plane,hb);
            }
            if(!j.src)w.levels[a].reduce(j.s->g[a],row);
            w.levels[b].reduce(j.s->g[b],row);
        }
    };
    bool primed=false;
    bool extended()const{
        auto& g=source.schedule;
        return g.d && (4*g.n[0]<g.d || 4*g.n[w.count-1]>3*g.d);
    }

    // Eight adjacent lines per worker task. Replicate the true bottom
    // scanline so the local horizontal filters can use their interior path.
    void fill(int task){
        const int side=task/(rows/8);
        const int y=(task%(rows/8))*8;
        if(H==1080 && primed && !first && (side || !source.src))return;
        if(y<retained || y>=H-first+(extended()?padding:before)*32)return;
        auto dst=local+side*plane+y*pitch;
        auto src=side?source.b:source.a;
#ifdef __hexagon__
        if(first+y+8<=H){
            auto in=src+(first+y)*pitch;
            prefetch(in,pitch,8);
#pragma clang loop unroll_count(4)
            for(int k=0;k<8*pitch;k+=128)
                *reinterpret_cast<V*>(dst+k)=*reinterpret_cast<const V*>(in+k);
            return;
        }
#pragma clang loop unroll(disable)
#endif
        for(int k=0;k<8;k++){
            auto in=src+low(H-1,first+y+k)*pitch;
#ifdef __hexagon__
#pragma clang loop unroll_count(4)
            for(int i=0;i<pitch;i+=128)
                *reinterpret_cast<V*>(dst+i)=*reinterpret_cast<const V*>(in+i);
#else
            memcpy(dst,in,pitch);
#endif
            dst+=pitch;
        }
    }
    // Move a column strip toward smaller row numbers. All contributors
    // read before overwriting their own rows. Adjacent tasks own disjoint
    // columns for the entire move. This reuse lasts only inside one call.
    static constexpr int chunk=512,columns=pitch/chunk;
    static_assert(pitch%chunk==0);
    void move(int i){
        auto p=local+(i/columns)*plane+(i%columns)*chunk;
        const int delta=(rows-retained)*pitch;
        for(int y=0;y<retained;y++){
            auto dst=p+y*pitch;
#ifdef __hexagon__
#pragma clang loop unroll(full)
            for(int k=0;k<chunk;k+=128)
                *reinterpret_cast<V*>(dst+k)=*reinterpret_cast<const V*>(dst+delta+k);
#else
            memcpy(dst,dst+delta,chunk);
#endif
        }
    }
#if RESIDENT_HEIGHT==1080
    // An advancing window discards delta rows from the top. A prefix
    // copied down by delta and the corresponding incoming tail can
    // share a task. Assign each group of eight rows by its residue
    // modulo delta. Visit destinations in increasing order so the
    // next source is read before it can be overwritten. No other
    // task can access the same local rows.
    static void advance(void* cookie,int task,int){
        auto& b=*static_cast<Bands*>(cookie);
        const int delta=rows-b.retained;
        const int side=task&1;
        auto base=b.local+side*plane;
        int y=(task>>1)*8;
        for(;y<b.retained;y+=delta){
            auto dst=base+y*pitch;
            auto src=dst+delta*pitch;
#ifdef __hexagon__
#pragma clang loop unroll_count(4)
            for(int k=0;k<8*pitch;k+=128)
                *reinterpret_cast<V*>(dst+k)=*reinterpret_cast<const V*>(src+k);
#else
            memcpy(dst,src,8*pitch);
#endif
        }
        b.fill(side*(rows/8)+y/8);
    }
#endif
    // A step can leave an uneven number of rows for four workers.
    // Split each row into four independent pieces. The coarse input
    // stays read-only until all fine motion and voting is complete.
    static constexpr int pieces=4,span=nx/pieces;
    static_assert(nx%span==0);
    enum Stage { Copy,Shift,Refine,Polish,PlanRow,Connect,Primary,Secondary,Draw,Confirm };
    template<Stage S>
    static void dispatch(void* cookie,int i,int){
        auto& b=*static_cast<Bands*>(cookie);
        if constexpr(S==Copy)b.fill(i);
        if constexpr(S==Shift)b.move(i);
        if constexpr(S==Refine){
            // Windowing is restricted to modes sharing this refinement.
            int x=(i%pieces)*span;
            int row=b.base+i/pieces;
            // The last look-ahead row for a two-layer border can
            // extend beyond the copy. Use the intact source for
            // that row without shortening every band.
            Job& j=(b.source.mode>=62 && (row+1)*32+reach>b.first+rows)?
                   b.source:b.w.job;
            b.w.guided(j,row,x,x+span);
            b.w.camera.propose(j,row,x,x+span,b.w.centers(row));
            b.w.strokes(j,row,x,x+span);
        }
        if constexpr(S==Polish)b.w.polish(b.base+i);
        if constexpr(S==PlanRow)b.w.plan(b.base+i);
        if constexpr(S==Connect)b.w.connect(b.base+i);
        if constexpr(S==Draw){
            const int task=b.base+i,row=task/tasks_per_row;
            const int y=row*32-b.w.job.first_row;
            // Visibility can need both motions. At extreme phases its
            // upper tap can be 142 rows back instead of 125. Switch
            // the group to the original mapping when the copy is short.
            if(!b.w.fitted() && b.w.job.first_row && y<2*reach && retained_mode(b.source.mode)){
                const int x0=(task%tasks_per_row)*group;
                for(int x=x0;x<x0+group;x++){
                    const auto& p=b.w.plans->p[row][x];
                    const int d=diff(p.main.y,0);
                    const int first=b.extended()?d:(3*d+3)/4;
                    if(p.layers && first+diff(p.second.y,0)>y){
                        Work full{b.source,b.w.levels,b.w.count,false,b.w.plans};
                        if(b.w.line.valid)full.line=b.w.line;
                        full.camera=b.w.camera;
                        full.sheets.stencil=b.w.sheets.stencil;
                        full.overlay=b.w.overlay;
                        full.fg=b.w.fg;
                        full.rejected=b.w.rejected;
                        full.passage=b.w.passage;
                        full.hud_mem=b.w.hud_mem;
                        full.render(task);
                        return;
                    }
                }
            }
            b.w.render_at(task,&b.source);
        }
    }
    // Two or more full images can otherwise be drawn and discarded
    // on a cut. Use the existing coarse rejection floor as an admission
    // estimate only. The normal fine field and scene test decide.
    bool confirm_first(bool prepared)const{
        if(prepared || source.mode<70 || w.count<2 || !w.moving() ||
           w.camera.valid || source.history || source.schedule.partial)return false;
        int total=0;
        for(auto& row:source.s->coarse)for(auto m:row)total+=m.cost;
        return total>=6*64*nx*ny;
    }
    template<class Run>
    int process(Run run,bool prepared) {
        const int mode=source.mode;
        const int radius=vote_radius(mode);
        const int adjacent=(mode<27 || mode==28 || mode==30 || mode==32)?1:0;
        const int support=int(recenter(mode));
        // A smoothed tile needs its next neighbor's plan, which in turn
        // needs a completed vote radius of refined motion. Only the input
        // pixels overlap. Each motion, vote and output is computed once.
        // A midpoint rescore needs one extra raw neighbor. The shifted
        // grid reads only the nearest four motions, within the vote halo.
        // A visibility check on a retained plan can use the original
        // mapping above the window. Leave enough local rows for the
        // primary warp. At the bottom reserve the actual pixel reach
        // of refinement before rounding to a whole number of tiles.
        const bool flat=w.fitted();
        // A fitted pair skips local voting. The two-layer renderer
        // reserves its foreground reach. A longer projection tap uses
        // the original mapping if it extends outside the copied rows.
        const bool wide=extended();
        const int extent=(wide?64:48)+Sheets::radius;
        const int margin=flat?(extent+31)/32:retained_mode(mode)?(wide?longer:nearby):before;
        const int step=flat?(rows-extent)/32-margin:
                            (rows-reach)/32-margin-radius-adjacent-support;
        int refined=0,polished=0,planned=0,connected=0,drawn=0;
        auto confirm=[&]{
            return w.refined([&](auto fn,void* ctx,int n){return run(Confirm,fn,ctx,n);});
        };
        const bool checked=confirm_first(prepared);
        if(checked){
            // Both pointers still name the full source. Refine once
            // before any window advances or output plane is rebased.
            first=base=0;
            int rc=run(Refine,dispatch<Refine>,this,ny*pieces);
            if(rc || (rc=confirm()))return rc;
            if(w.job.cut)return run(Draw,dispatch<Draw>,this,draw_tasks);
        }
        for(first=0;drawn<ny;first+=step*32){
            int end=low(ny,first/32+margin+step);
            // A layer can sample the next row's motion at its bottom
            // border. This needs a complete vote but no extra corners.
            int need_plans=low(ny,end+adjacent+int(mode>=62 && !flat));
            int need_polish=low(ny,need_plans+radius);
            int need_refine=low(ny,need_polish+support);
            auto& job=w.job;
            job.a=local;job.b=local+plane;
            job.history=local;
            job.first_row=first;
            job.dest=source.dest+first*pitch;
            for(int k=1;k<w.count;k++)job.later[k-1]=source.output(k)+first*pitch;
            retained=first && scroll?rows-step*32:0;
            int rc=0;
#if RESIDENT_HEIGHT==1080
            if(mode>=70 && retained){
                rc=run(Shift,advance,this,2*(rows-retained)/8);
            }else
#endif
            {
                if(retained && (rc=run(Shift,dispatch<Shift>,this,2*columns)))return rc;
                rc=run(Copy,dispatch<Copy>,this,2*rows/8);
            }
            if(rc)return rc;
            if(flat || prepared){
                base=drawn*tasks_per_row;
                if((rc=run(Draw,dispatch<Draw>,this,(end-drawn)*tasks_per_row)))return rc;
                drawn=end;
                continue;
            }
            base=refined;
            if(!checked && need_refine>refined &&
               (rc=run(Refine,dispatch<Refine>,this,(need_refine-refined)*pieces)))return rc;
            refined=need_refine;
            const int n=need_plans-planned;
            const int corrections=(need_polish-polished)*split;
            const int corners=(end+1-connected)*split;
            if(retained_mode(mode)){
                VoteBatch votes{w,planned,n,polished*split};
                if((rc=run(Primary,VoteBatch::task<true>,&votes,n+corrections)))return rc;
                votes.offset=connected*split;
                if((rc=run(Secondary,VoteBatch::task<false>,&votes,n+corners)))return rc;
            }else{
                base=polished*split;
                if(support && corrections &&
                   (rc=run(Polish,dispatch<Polish>,this,corrections)))return rc;
                base=planned;
                if(n && (rc=run(PlanRow,dispatch<PlanRow>,this,n)))return rc;
                base=connected*split;
                if(staggered(mode) &&
                   (rc=run(Connect,dispatch<Connect>,this,corners)))return rc;
            }
            polished=need_polish;
            planned=need_plans;
            connected=end+1;
            base=drawn*tasks_per_row;
            if((rc=run(Draw,dispatch<Draw>,this,(end-drawn)*tasks_per_row)))return rc;
            drawn=end;
        }
        // The scene test needs the entire motion field. No output has been
        // flushed or published yet. Overwrite speculation on a scene cut.
        w.job=source;
        if(prepared || checked)return 0;
        if(int rc=confirm())return rc;
        base=0;
        if(w.job.cut)return run(Draw,dispatch<Draw>,this,draw_tasks);
        return 0;
    }
    template<class Run>
    int execute(Run run,bool prepared=false) {
        if(prepared)primed=false;
        int rc=process(run,prepared);
        // A partial run can already have shifted the initial copy.
        primed=false;
        if(rc)w.job=source;
        return rc;
    }
};
} // namespace zr::adaptive
