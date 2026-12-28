#pragma once
#include "warp.h"
#include "change.h"
#include "overlap.h"
#include "stagger.h"
#include "sheets.h"
#include "envelope.h"
#include "view.h"
#include "project.h"
#include "scroll.h"
#include "meridian.h"
#include "compass.h"
#include "translation.h"

namespace zr::adaptive {
inline int camera_cost(Partial d){
#ifdef __hexagon__
    return Coats::total(d);
#else
    return d;
#endif
}
// Check ambiguous endpoint matches once more on the midpoint taps.
// Recompute the ordinary endpoint cost of an accepted move so the
// confidence and cut checks retain the same units.
inline void View::propose(Job& j,int row,int begin,int end) const{
    if(!valid || !guide)return;
    int y=row*32;
    float cy=coord(y+16-H/2);
    for(int i=begin;i<end;i++){
        int x=i*32;
        float dx,dy;
        if(translation){dx=model.p[0];dy=model.p[1];}
        else symmetric(model,coord(x+16-W/2),cy,dx,dy);
        auto& old=j.s->fine[row][i];
        Move m{nearest(dx),nearest(dy),0};
        if(diff(m.x,0)>167||diff(m.y,0)>71||!distance(m,old))continue;
        int a=camera_cost(middle_taps(j,x,y,m))+regularizer(m.x,m.y);
        int b=camera_cost(middle_taps(j,x,y,old))+regularizer(old.x,old.y);
        if(a+512<b){
            m.cost=camera_cost(stripes<4>(j,x,y,m.x,m.y))+regularizer(m.x,m.y);
            old=m;
        }
    }
}

// Reuse the original frame ring and synchronous worker pool. Motion
// and output generation stay on the vector processor.
struct Work {
    Job& job;
    Eighth* levels;
    int count;
    bool local_levels=false;
    Plans* plans=nullptr;
    Pair kind=Pair::Motion;
    bool same[eh]{};
    Sheets sheets{};
    Envelope line{};
    View camera{};
    Scroll scroll{};
    bool projected=false;
    const fixed::Overlay* overlay=nullptr;
    const Foreground* fg=nullptr;
    const Foreground* rejected=nullptr;
    Acceleration acceleration{};
    void follow(CameraSequence& seq,unsigned elapsed){
        seq.advance(job.src,projected && !job.cut && job.mode>=Schedule::clock_mode,camera,acceleration,elapsed);
    }
    void prepare_row(int j){ shrink8(job,levels,j,local_levels); }
    void prepared(){
        if(job.history){
            job.a=job.history+(job.src&1)*bytes;
            job.b=job.history+((job.src+1)&1)*bytes;
        }
        if(job.mode>=27)kind=inspect_pair(levels[job.src&1],levels[(job.src+1)&1]);
        else kind=Pair::Motion;
        job.cut=false;
        sheets={};
        line.valid=false;
        camera={};
        scroll={};
        projected=false;overlay=nullptr;fg=nullptr;rejected=nullptr;acceleration.active=false;
    }
    void compare(int j){
        int at=j*8*pitch;
        same[j]=equal_band(job.a+at,job.b+at);
    }
    void checked(){
        if(kind==Pair::Maybe){
            kind=Pair::Same;
            for(bool row:same)if(!row){kind=Pair::Motion;break;}
        }
        if(!moving()) {
            memset(job.s->coarse,0,sizeof(job.s->coarse));
            memset(job.s->fine,0,sizeof(job.s->fine));
        }
    }
    bool fitted() const {return sheets.active || projected || scroll.active;}
    bool moving() const {return kind==Pair::Motion && !fitted();}
    void search_row(int j){
        auto& a=levels[job.src&1];
        auto& b=levels[(job.src+1)&1];
        if(job.mode>=19)anchored<true>(a,b,job.s->coarse,j);
        else anchored(a,b,job.s->coarse,j);
    }
    void searched(){
        job.cut=job.mode<23 && is_cut(job);
    }
    // Keep every HVX operation on a worker holding a vector context.
    template<class Run>
    int separate(Run run){
        if(job.mode<43 || !moving())return 0;
        if(job.mode>=53){
            int rc=scroll.find(job,count,run);
            if(rc)return rc;
            if(scroll.active){
                for(auto& row:job.s->fine)for(auto& v:row)v={scroll.dx,scroll.dy,0};
                return 0;
            }
        }
        int rc=sheets.find(job,count,run);
        if(!rc && job.mode>=48 && !sheets.active && sheets.palette)
            rc=line.find(job,sheets.detail,run);
        if(!rc && job.mode>=50 && !sheets.active && !line.valid)rc=camera.find(job,run);
        // This vote field is scratch until midpoint correction runs.
        // All reads finish at the separation barrier.
        Bank::Stencil stencil{*job.s,plans?reinterpret_cast<uint8_t*>(&plans->middle.adjusted):nullptr};
        auto edges=job.mode>=64 && plans?&stencil:nullptr;
        bool attempted=false,early=false,tried=false,resolved=false;
        View alternative;
        Compass::Reserve spare;
        // A second center measurement can resolve a weak coupled fit.
        if(!rc && job.mode>=54 &&
           !sheets.active && !line.valid && Turn::needed(job,camera)){
            attempted=true;
            bool bank=job.mode>=62 && !camera.valid;
            Turn turn(levels,job.src&1);
            early=job.mode>=63 && bank && Bank::comparable(turn.a,turn.b) &&
                  !(Bank::repeated(*job.s) && Bank::local(job,turn.a,turn.b));
            if(bank && !early)tried=true;
            // Try the two direct rotation proposals first on a failed
            // camera fit. A weak result must not narrow the older search.
            if(early){
                rc=Meridian::recover(turn,job,camera,run,edges);
                if(!rc && !camera.valid){
                    tried=true;
                    rc=Compass::attempt(turn,job,camera,run,edges,&spare);
                }
                if(!rc && camera.valid){
                    rc=Bank::settle(job,camera,levels,run,edges);
                    resolved=camera.valid && Project{camera}.strong();
                    if(!resolved){alternative=camera;camera=View{};}
                }
            }
            if(!rc && !resolved)rc=turn.find(job,camera,run);
            if(!rc && bank && (!camera.valid || !Project{camera}.strong()))
                rc=Bank::find(turn,job,camera,run,edges);
        }
        if(!rc && job.mode>=62 && camera.valid)
            rc=Bank::polish(job,camera,levels,run,edges);
        if(!rc && !camera.valid && alternative.valid)camera=alternative;
        if(!rc && job.mode>=55 && !sheets.active && !line.valid && !camera.valid)
            rc=Translation::find(job,camera,run);
        if(!rc && job.mode>=63 && attempted && !tried && !camera.translation &&
           (!camera.valid || !Project{camera}.strong())){
            Turn retry(levels,job.src&1);
            if(early || Bank::comparable(retry.a,retry.b)){
                if(!early)rc=Meridian::recover(retry,job,camera,run,edges);
                if(!rc && (!camera.valid || !Project{camera}.strong()))
                    rc=Compass::attempt(retry,job,camera,run,edges,&spare);
            }
        }
        if(!rc && job.mode>=65 && attempted && !camera.valid && !Bank::repeated(*job.s)){
            Turn extra(levels,job.src&1);
            if(!Bank::local(job,extra.a,extra.b)){
                rc=Compass::attempt<true>(extra,job,camera,run,edges);
                if(!rc && !camera.valid && job.mode>=67)rc=spare.recover(extra,job,camera,run,edges);
                if(!rc && !camera.valid && job.mode>=67 && (early || Bank::comparable(extra.a,extra.b)))
                    rc=Compass::Horizon{extra}.recover(job,camera,run,edges);
            }
        }
        if(!rc && !resolved && job.mode>=63)rc=Bank::settle(job,camera,levels,run,edges);
        if(!rc && job.mode>=65 && camera.valid && !camera.model.twist){
            View trial;
            rc=Bank::constrain(job,camera,trial,levels,run,edges);
            if(!rc && trial.valid && trial.ratio<camera.ratio*.90f && trial.relative<camera.relative*.99f &&
               (!Project{camera}.strong() || Project{trial}.strong())){
                bool take=true;
                if(job.mode>=67 && !Project{camera}.strong() && !Project{camera}.consistent() &&
                   Project{trial}.strong()){
                    Bank::Overlap check{job,camera.model,trial.model,edges && edges->ready?edges->dst:nullptr};
                    rc=run(Bank::Overlap::compare,&check,Bank::jobs);
                    take=!rc && check.better();
                }
                if(take)camera=trial;
            }
        }else if(!rc && job.mode>=64)rc=Project::relax(job,camera,run);
        if(!rc && job.mode>=67)rc=Bank::pivot(job,camera,levels,run,edges);
        if(!rc && camera.valid){
            // If the original cut check may need the unmodified fine
            // field, defer camera suggestions to the later voting pass.
            int total=0;
            for(auto& row:job.s->coarse)for(auto& m:row)total+=m.cost;
            camera.guide=total<8*64*nx*ny || camera.continuity ||
                         camera_move(levels[job.src&1],levels[(job.src+1)&1]);
            projected=!camera.translation && camera.guide && job.mode>=51 && Project{camera}.strong();
            if(projected)memset(job.s->fine,0,sizeof(job.s->fine));
        }
        if(!rc && job.mode>=71 && count==1 && phase(job,1,0)==2 &&
           camera.valid && camera.translation && camera.guide && moving() && !line.valid &&
           ScrollLayer::lateral(int(camera.model.p[0]),int(camera.model.p[1]))){
            rc=run([](void* ctx,int,int){
                auto& w=*static_cast<Work*>(ctx);
                w.scroll.layer.fit_pan(w.job,int(w.camera.model.p[0]));
            },this,1);
        }
        // Even if no global model survives a fast turn, a fixed
        // display may be visible through the moving background.
        // Cover the local path before any band starts drawing.
        if(!rc && plans && job.mode>=60 && !sheets.active && !line.valid){
            bool protect=camera.valid && camera.guide && !camera.translation;
            if(job.mode>=62 && !camera.valid && attempted){
                int cost=0;
                for(auto& row:job.s->coarse)for(auto& m:row)cost+=m.cost;
                protect=cost>=6*64*nx*ny;
            }
            if(protect){
                // Six cells in a word before it can claim a patch.
                // Require four words with at least half their cells set
                // before projecting around a translucent graphic.
                fixed::Overlay::Build build{plans->overlay,*job.s,6,job.mode>=63,projected && job.mode>=64};
                bool visible;
                if((rc=build.prepare(run,visible)))return rc;
                if(visible){
                    if(job.mode>=65 && Project::widen(camera))plans->overlay.spread();
                    overlay=&plans->overlay;
                }
            }
        }
        if(!rc && plans && job.mode>=70 && !sheets.active && !line.valid &&
           camera.valid && camera.guide && !camera.translation){
            rc=Foreground::prepare<Project>(plans->foreground,job,levels,camera,run);
            if(!rc && plans->foreground.active)fg=&plans->foreground;
            if(!rc && !projected && plans->foreground.rejected)rejected=&plans->foreground;
        }
        if(!rc && sheets.active){
            for(auto& row:job.s->fine)for(auto& v:row)v=sheets.front;
        }
        return rc;
    }
    void separate_serial(){
        separate([](auto fn,void* ctx,int n){
            for(int i=n;i-->0;)fn(ctx,i,0);
            return 0;
        });
    }
    template<class Run>
    int refined(Run run){
        if(job.mode<23 || !moving() || (camera.valid && camera.continuity))return 0;
        const auto& a=levels[job.src&1];
        const auto& b=levels[(job.src+1)&1];
        if(job.mode>=62)return Scene{*job.s,a,b}.evaluate(job.cut,run);
        job.cut=changed_scene(*job.s,a,b,job.mode>=42);
        return 0;
    }
    void refined(){
        refined([](auto fn,void* ctx,int n){
            for(int i=n;i-->0;)fn(ctx,i,0);
            return 0;
        });
    }
    void strokes(Job& input,int row,int x0,int x1){
        if(input.mode<40)return;
        int y0=row*32-input.first_row;
        int y1=low(y0+32,H-input.first_row);
        for(int x=x0;x<x1;x++)
            input.s->stroke[row][x]=stationary_cross(input,x*32,y0,y1);
    }
    void guided(Job& input,int row,int x0,int x1){
        if(input.mode>=55 && camera.translation && camera.guide)
            refine_row<4,true,0,true,true>(input,row,x0,x1,[&](int x,int y){return camera.motion(x,y);});
        else if(camera.valid && camera.guide)
            refine_row<4,true,0,true>(input,row,x0,x1,[&](int x,int y){return camera.motion(x,y);});
        else refine_row<4,true>(input,row,x0,x1);
    }
    void refine(int j){
        switch(job.mode){
            case 10: refine_row<2>(job,j);break;
            case 11: case 13: refine_row<4>(job,j);break;
            case 20: refine_row<4,true,1>(job,j);break;
            case 21: case 22: refine_row<4,true,2>(job,j);break;
            default: guided(job,j,0,nx);break;
        }
        camera.propose(job,j,0,nx);
        strokes(job,j,0,nx);
    }
    bool needs_plans() const {return job.mode>=24 && !job.cut && moving();}
    void polish(int k){plans->middle.polish(job,k,camera);}
    void connect(int k){plans->middle.connect(job,k,camera);}
    void plan(int j){
        if(retained_mode(job.mode)){
            plans->collect(job.s->fine,j,job.mode);
            plans->finalize(job,j,camera);
        }else plans->collect(plans->middle.motion(job),j,job.mode);
    }
    void plan_all(){
        if(recenter(job.mode))for(int k=0;k<ny*split;k++)polish(k);
        for(int j=0;j<ny;j++)plan(j);
        if(staggered(job.mode))for(int k=0;k<(ny+1)*split;k++)connect(k);
    }
    const Foreground* projection_mask() const{return fg && fg->paint_only?nullptr:fg;}
    void render(int k){render_at(k,nullptr);}
    void render_at(int k,const Job* source){
        if(scroll.active){scroll.draw(job,source,count,k);return;}
        if(projected){
            Project{camera,overlay,acceleration.active?&acceleration:nullptr,projection_mask()}.render(job,source,count,k);
            if(fg)fg->paint<Project::Offset>(job,source,count,k);
            if(overlay)overlay->paint(job,count,k,job.mode>=63);
            return;
        }
        if(sheets.active){sheets.draw_rows(job,count,k);return;}
        if(!moving()){
            int row=k/(nx/group),x=32*group*(k%(nx/group));
            int y0=row*32,y1=low(H,y0+32);
            if(kind==Pair::Same){
                for(int y=y0;y<y1;y++)for(int q=0;q<count;q++){
                    int at=y*pitch+4*x;
#ifdef __hexagon__
                    for(int l=0;l<group*128;l+=128)
                        *reinterpret_cast<V*>(job.output(q)+at+l)=*reinterpret_cast<const V*>(job.a+at+l);
#else
                    memcpy(job.output(q)+at,job.a+at,128*group);
#endif
                }
            }else for(int i=x;i<x+32*group;i+=32){
                if(count==1)stationary<1>(job,i,y0,y1);
                else if(count==2)stationary<2>(job,i,y0,y1);
                else stationary<3>(job,i,y0,y1);
            }
            return;
        }
        if(needs_plans()){
            unsigned complete=0;
            if(line.valid){
                complete=line.paint<true>(job,count,k);
                if(complete==(1u<<group)-1)return;
            }
            if(staggered(job.mode)){
                unsigned changed=0;
                if(job.mode>=52 && camera.valid && camera.guide)
                    changed=Project{camera,overlay,nullptr,projection_mask()}.draw(job,source,plans,count,k,rejected);
                int pan=job.mode>=59 && camera.guide && camera.translation && !camera.model.p[1]?
                    int(camera.model.p[0]):0;
                bool local=job.mode>=66 && !camera.valid && !line.valid;
                if(count==1){
                    // Refine the single half-step only. Keep all multiframe and
                    // other inline phases on the established reconstruction.
                    bool refine=job.mode>=70 && !job.schedule.partial &&
                                !line.valid && !camera.translation && phase(job,1,0)==2;
                    stagger<1>(job,*plans,k,complete,changed,pan,local,refine);
                }else if(count==2)stagger<2>(job,*plans,k,complete,changed,pan,local);
                else stagger<3>(job,*plans,k,complete,changed,pan,local);
                if(scroll.layer.parallax){
                    int row=k/(nx/group),i0=k%(nx/group)*group;
                    int first=row*32,end=low(H,first+32);
                    for(int i=i0;i<i0+group;i++)if((scroll.layer.mask[row]>>i)&1){
                        auto dst=job.output(0)+(first-job.first_row)*pitch+128*i;
                        scroll.layer.paint_pan(job,int(camera.model.p[0]),i*32,first,end,dst);
                    }
                }
                if(fg)fg->paint<Project::Offset>(job,source,count,k);
                if(overlay)overlay->paint(job,count,k);
            }else if(job.mode==27 || job.mode==29 || job.mode==31 || job.mode==36){
                const auto p=plans->p[k/(nx/group)];
                if(count==1)draw<1,true,true>(job,k,p);
                else if(count==2)draw<2,true,true>(job,k,p);
                else draw<3,true,true>(job,k,p);
            }else if(count==1)overlap<1>(job,*plans,k);
            else if(count==2)overlap<2>(job,*plans,k);
            else overlap<3>(job,*plans,k);
            if(line.valid)line.paint<false>(job,count,k,complete);
            return;
        }
        if(count==2){
            if(job.mode==22 || job.mode<13)draw<2,false>(job,k);
            else if(job.mode>=15 && job.mode!=17) draw<2,true,true>(job,k);
            else draw<2,true>(job,k);
        }else if(job.mode==22){
            if(count==1)draw<1,false>(job,k);
            else draw<3,false>(job,k);
        }else if(job.mode>=15 && job.mode!=17){
            if(count==1)draw<1,true,true>(job,k);
            else draw<3,true,true>(job,k);
        }else if(job.mode>=13){
            if(count==1)draw<1,true>(job,k);
            else draw<3,true>(job,k);
        }else{
            if(count==1)draw<1,false>(job,k);
            else draw<3,false>(job,k);
        }
    }
    // Also used as the independent host reference.
    __attribute__((noinline)) void run_planned(CameraSequence* seq,unsigned elapsed) {
        for(int j=0;j<eh;j++)prepare_row(j);
        prepared();
        if(kind==Pair::Maybe)for(int j=0;j<eh;j++)compare(j);
        checked();
        if(moving())for(int j=0;j<ny;j++)search_row(j);
        searched();
        separate_serial();
        if(seq)follow(*seq,elapsed);
        if(moving() && !job.cut)for(int j=0;j<ny;j++)refine(j);
        refined();
        if(needs_plans())plan_all();
        for(int j=0;j<draw_tasks;j++)render(j);
    }
    __attribute__((noinline)) void run_local(CameraSequence* seq,unsigned elapsed) {
        Plans local;
        plans=&local;
        run_planned(seq,elapsed);
        overlay=nullptr;fg=nullptr;rejected=nullptr;
        plans=nullptr;
    }
    void run(CameraSequence* seq=nullptr,unsigned elapsed=0) {
        if(plans)run_planned(seq,elapsed);
        else run_local(seq,elapsed);
    }
};

// Put the longest jobs first. The raw vote reads only the refined
// field so it can run alongside midpoint correction. The second vote
// and the shifted grid both read the adjusted field. No task in either
// stage reads another task's results before its barrier.
struct VoteBatch {
    Work& w;
    int first,count,offset;
    template<bool Raw>
    static void task(void* opaque,int i,int){
        auto& b=*static_cast<VoteBatch*>(opaque);
        if(i<b.count){
            int row=b.first+i;
            if constexpr(Raw)b.w.plans->collect(b.w.job.s->fine,row,b.w.job.mode);
            else b.w.plans->finalize(b.w.job,row,b.w.camera);
        }else{
            int k=b.offset+i-b.count;
            if constexpr(Raw)b.w.polish(k);
            else b.w.connect(k);
        }
    }
};
} // namespace zr::adaptive
