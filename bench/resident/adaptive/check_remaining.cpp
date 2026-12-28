// Prove that early release changes only when a plane becomes available.
// Poison intermediate storage and reuse the released slot immediately.
#ifdef NDEBUG
#error assertions are required
#endif
#include "remaining.h"
#include "check_meter.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;
using Bytes=std::vector<uint8_t>;
using Task=void(*)(void*,int,int);

static void pair_image(Bytes& a,Bytes& b,int pattern){
    if(pattern==8){
        // Four screen regions move independently behind a fixed
        // translucent meter. No global camera should be required.
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            auto color=[](int x,int y){return fixture::hash((x+96)/3,(y+96)/3);};
            int dx=x<W/3?-39:51,dy=y<H/2?-27:45;
            fixture::put(a,x,y,color(x,y));
            fixture::put(b,x,y,color(x-dx,y-dy));
        }
        fixture::meter(a);fixture::meter(b);
        return;
    }
    if(pattern==7){
        fixture::diagonal(a,.067f,.21f*W);
        fixture::diagonal(b,-.067f,.21f*W);
        fixture::meter(a);fixture::meter(b);
        return;
    }
    if(pattern==6){
        // A 32-pixel repeat, a distinct region which determines the
        // true displacement and narrow bands with opposite motion.
        // Run these through both banded and full-frame schedules.
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int dx=(y%211<6?13:-19);
            int period=(y%211>=6 && y%211<156)?32:W;
            auto rgba=[&](int x,uint8_t* p){
                uint32_t u=uint32_t((x+W)%period)*0x37620441u+uint32_t(y/3)*0x45303191u;
                u^=u>>16;
                u*=0x85ebca6bu;
                u^=u>>13;
                for(int i=0;i<3;i++)p[i]=uint8_t(u>>(8*i));
                p[3]=255;
            };
            rgba(x,a.data()+y*pitch+4*x);
            rgba(x-dx,b.data()+y*pitch+4*x);
        }
        return;
    }
    uint32_t seed=247;
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        auto* p=a.data()+pitch*y+4*x;
        for(int i=0;i<3;i++){seed=seed*1664525+1013904223;p[i]=seed>>24;}
        p[3]=255;
    }
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        auto* p=b.data()+pitch*y+4*x;
        int dx=x<W/3?-14:25,dy=y<H/2?-30:62;
        if(pattern==1){dx=dy=0;}
        if(pattern==2){dx=12;dy=0;}
        if(pattern==3){dx=(x-W/2)/26;dy=(y-H/2)/26;}
        if(pattern==4){dx=72;dy=-58;}
        if(pattern==5){dx=48;dy=0;}
        memcpy(p,a.data()+pitch*bound(y+dy,H-1)+4*bound(x+dx,W-1),4);
        if(pattern==4)for(int i=0;i<3;i++)p[i]=uint8_t((x+5*y)%3);
    }
    if(pattern==5){
        for(int y=60;y<H-60;y++)for(int x=0;x<W;x++){
            if((x+y*3)%51<15)for(auto* t:{&a,&b}){
                auto* p=t->data()+y*pitch+x*4;
                p[0]=p[1]=12;p[2]=244;
            }
        }
    }
}

static void compare(int mode,int count,uint32_t schedule,int pattern){
    auto run=[](Bands::Stage,Task fn,void* context,int amount){
        for(int i=amount;i-->0;)fn(context,i,i%4);
        return 0;
    };
    Bytes a(bytes),b(bytes),ref(bytes*count),first(bytes,0x73),next(bytes,0x73),
          last(bytes,0x73),scratch(Bands::storage);
    pair_image(a,b,pattern);
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Job base{state.get(),a.data(),b.data(),ref.data(),0,mode,2,false};
    assert(base.schedule.set(schedule,count));
    Work baseline{base,levels.get(),count,false,plans.get()};
    baseline.run();
    state=std::make_unique<State>();
    levels=std::make_unique<Eighth[]>(2);
    plans=std::make_unique<Plans>();
    Job j{state.get(),a.data(),b.data(),first.data(),0,mode,2,false};
    assert(j.schedule.set(schedule,count));
    j.later[0]=next.data();j.later[1]=last.data();
    Work w{j,levels.get(),count,false,plans.get()};
    for(int i=0;i<eh;i++)w.prepare_row(i);
    w.prepared();
    if(w.kind==Pair::Maybe)for(int i=0;i<eh;i++)w.compare(i);
    w.checked();
    if(w.moving())for(int i=0;i<ny;i++)w.search_row(i);
    w.searched();
    w.separate_serial();
    if(pattern==6){
        assert(w.camera.translation && w.camera.guide && w.camera.model.p[0]==-19);
        assert(w.camera.periods.has(32) && !w.fitted());
    }
    if(pattern==7)assert(w.overlay==&plans->overlay && w.projected);
    if(pattern==8){
        assert(!w.camera.valid && w.moving());
        assert(w.overlay==&plans->overlay && w.overlay->includes(W/2,fixture::label_y+32));
    }
    Remaining saved;
    saved.take(w,a.data(),b.data());
    assert(w.count==1 && saved.count==count-1 && saved.job.dest==next.data());
    assert(w.job.schedule.partial && saved.job.schedule.partial);
    assert(!base.schedule.partial);
    if(H==1080 && (w.needs_plans() || (w.fitted() && !j.cut))){
        Bands bands{w,scratch.data(),j,true};
        assert(!bands.execute(run));
    }else{
        if(w.moving())for(int i=0;i<ny;i++)w.refine(i);
        w.refined();
        if(w.needs_plans())w.plan_all();
        for(int i=0;i<draw_tasks;i++)w.render(i);
    }
    saved.job.cut=j.cut;
    if(pattern==8)assert(!j.cut);
    assert(j.cut==base.cut && !memcmp(first.data(),ref.data(),bytes));
    auto blank=[](uint8_t v){return v==0x73;};
    assert(std::all_of(next.begin(),next.end(),blank) && std::all_of(last.begin(),last.end(),blank));
    std::fill(first.begin(),first.end(),0xff);
    std::fill(scratch.begin(),scratch.end(),0xe4);
    levels.reset();
    Work tail=saved.restore(*plans);
    assert(tail.job.schedule.partial);
    assert(tail.overlay==w.overlay);
    if(H==1080 && (tail.needs_plans() || (tail.fitted() && !tail.job.cut))){
        Bands bands{tail,scratch.data(),tail.job,true};
        assert(!bands.execute(run,true));
    }else for(int i=0;i<draw_tasks;i++)tail.render(i);
    assert(std::all_of(first.begin(),first.end(),[](uint8_t v){return v==0xff;}));
    assert(!memcmp(next.data(),ref.data()+bytes,bytes));
    if(count==3)assert(!memcmp(last.data(),ref.data()+2*bytes,bytes));
    else assert(std::all_of(last.begin(),last.end(),blank));
}

int main(){
    // Both the first and remaining slot can be a midpoint. Neither is a
    // standalone request. Exercise both local and guided motion.
    for(int pattern:{0,3}){
        compare(70,2,0x00020104u,pattern);
        compare(70,2,0x00030204u,pattern);
        compare(70,3,0x05030206u,pattern);
        compare(70,2,0,pattern);
        compare(70,3,0,pattern);
    }
    // Exercise the wider camera search and its anchored HUD mask after
    // releasing the early slot and changing the exposed schedule.
    for(int k:{6,7,8}){
        compare(63,3,0xfe7f01ffu,k);
        compare(63,2,0x00040105u,k);
        compare(64,3,0xfe7f01ffu,k);
        compare(64,2,0x00040105u,k);
        compare(65,3,0xfe7f01ffu,k);
        compare(65,2,0x00040105u,k);
    }
    compare(62,3,0xfe7f01ffu,8);
    compare(62,2,0x00040105u,7);
    compare(62,2,0,4);
    compare(60,3,0,7);
    compare(60,3,0xfe7f01ffu,7);
    compare(60,2,0x00040105u,7);
    compare(60,3,0,6);
    for(int k=0;k<6;k++){
        compare(55,3,0,k);
        compare(55,2,0,k);
        compare(55,3,0xfe7f01ffu,k);
        compare(55,2,0x00040105u,k);
        compare(56,3,0,k);
        compare(56,2,0x00040105u,k);
        compare(52+k%3,3,0x04030105u,k);
    }
    for(int k=0;k<=6;k++){
        compare(57,3,0,k);
        compare(57,2,0x00040105u,k);
        if(k==6)compare(57,3,0xfe7f01ffu,k);
    }
    std::printf("%dx%d two-stage plans, scene decisions and independent slots passed\n",W,H);
}
