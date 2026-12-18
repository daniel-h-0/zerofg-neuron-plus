// Offline sensitivity experiment. No labels or previous output enter the estimator.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include "pipeline.h"

namespace {
using namespace zr;
using namespace zr::adaptive;
static_assert(W==1920 && H==1080 && nx==60 && ny==34);
struct Match { int sad=0, missing=0; };

// Up to four rows offset two from the nominal rows of middle_taps.
// Use the same output locations for both displacements, even at the border.
Match sample(const Job& job,int x,int y,Move m){
    Match cost;
    const auto s=location<true>(32*x,2,m);
    for(int row=32*y+2;row<low(H,32*y+32);row+=8){
        for(int col=1;col<32;col+=2){
            int ax=col+s.ax,bx=col+s.bx,ay=row+s.ay,by=row+s.by;
            if(unsigned(ax)>=W||unsigned(bx)>=W||unsigned(ay)>=H||unsigned(by)>=H){
                ++cost.missing;
                continue;
            }
            auto a=job.a+ay*pitch+4*ax,b=job.b+by*pitch+4*bx;
            for(int k=0;k<3;k++)cost.sad+=diff(a[k],b[k]);
        }
    }
    return cost;
}

// Evaluate an already shortlisted edge change at the subpixel locations
// the renderer would read. Track taps observed in both real images separately.
struct Evidence {int old=0,alt=0,inside_old=0,inside_alt=0,n=0;};
Evidence check_border(const Job& j,int x,int y,Move a,Move b){
    Evidence e;
    auto u=location<true>(32*x,2,a),v=location<true>(32*x,2,b);
    for(int row=32*y+6;row<low(H,32*y+32);row+=8)for(int i=0;i<32;i+=2){
        auto cost=[&](Sample s){
            int total=0;
            for(int c=0;c<3;c++){
                auto l=zr::adaptive::sample(j.a,i+s.ax,row+s.ay,s.fx,s.fy,c);
                auto r=zr::adaptive::sample(j.b,i+s.bx,row+s.by,s.fx,s.fy,c);
                total+=diff(l,r);
            }
            return total;
        };
        int base=cost(u),alternate=cost(v);
        e.old+=base;e.alt+=alternate;
        auto seen=[&](Sample s){
            int w=W-!!s.fx,h=H-!!s.fy;
            return i+s.ax>=0 && i+s.bx>=0 && row+s.ay>=0 && row+s.by>=0 &&
                   i+s.ax<w && i+s.bx<w && row+s.ay<h && row+s.by<h;
        };
        if(seen(u)&&seen(v)){e.inside_old+=base;e.inside_alt+=alternate;e.n++;}
    }
    return e;
}

enum { Base, Cheap, Strong, Guard, Cross, Edge, Clamp, Visible, Count };
static_assert(sizeof(int)==4);
struct Trial { Move m[Count]; int n, before, after; };
Trial decide_tile(const Job& j,const Plans& plans,int x,int y){
    Plan p=plans.p[y][x];
    Trial result{};
    for(auto& m:result.m)m=p.main;
    auto& f=plans.middle.adjusted;
    if(p.layers||p.dual||p.bracket||p.prefer_main||plans.middle.screened[y][x])return result;
    Move five[]={f[y][x],f[y][high(0,x-1)],f[y][low(nx-1,x+1)],
                 f[high(0,y-1)][x],f[low(ny-1,y+1)][x]};
    std::array<int,5> u,v;
    for(int i=0;i<5;i++){u[i]=five[i].x;v[i]=five[i].y;}
    std::sort(u.begin(),u.end());std::sort(v.begin(),v.end());
    Move median{u[2],v[2],0};
    if(distance(median,p.main))return result;
    // A one-vote change bounds each median between its adjacent order
    // statistics. Probe these bounds when the gap is at least 8 px.
    Move candidates[4]={{u[1],v[2],0},{u[3],v[2],0},{u[2],v[1],0},{u[2],v[3],0}};
    int n=0;
    for(auto m:candidates)n+=distance(median,m)>=8;
    if(!n)return result;
    int votes=0;
    for(int b=high(0,y-2);b<=low(ny-1,y+2);++b)
        for(int a=high(0,x-2);a<=low(nx-1,x+2);++a)votes+=!distance(f[b][a],median);
    if(votes>=7)return result;
    // Require the adjusted field to pick this same single-vector plan.
    auto selected=choose(f,x,y,70);
    if(selected.layers||selected.dual||distance(selected.main,median))return result;
    const int taps=16*low(4,(H-y*32+5)/8);
    auto score=[](Match s){return s.sad+64*s.missing;};
    Match baseline=sample(j,x,y,median);
    int base=score(baseline),best=base;
    result.n=n;
    for(auto m:candidates){
        if(distance(m,median)<8)continue;
        auto q=sample(j,x,y,m);
        int cost=score(q);
        if(cost>=best)continue;
        best=cost;
        result.m[Cheap]=m;
        result.m[Strong]=result.m[Guard]=result.m[Cross]=result.m[Edge]=median;
        if(4*cost+8*taps<3*base){
            result.m[Strong]=m;
            int agree=0;
            for(int d=0;d<4;d++)
                agree+=distance(plans.middle.corner[y+d/2][x+d%2],m)<=2;
            if(agree>=2)result.m[Cross]=m;
            if(!q.missing && baseline.missing>=taps/4){
                result.m[Guard]=m;
                if(agree>=2)result.m[Edge]=m;
            }
        }
    }
    Move proposed=result.m[Edge];
    if(distance(proposed,median)){
        auto e=check_border(j,x,y,median,proposed);
        if(4*e.alt+8*taps<3*e.old){
            result.m[Clamp]=proposed;
            if(e.n>=taps/2 && e.inside_alt<e.inside_old)result.m[Visible]=proposed;
        }
    }
    result.before=base;
    result.after=best;
    return result;
}
} // namespace

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif
extern "C" EXPORT int weak_count(){return Count;}

// Diagnostic only. Render one observed alternative while holding the rest
// of the plan fixed. Never used to select a motion in weak_vote.
extern "C" EXPORT int swap_center(const uint8_t* a,const uint8_t* b,uint8_t* out,
                                  int x,int y,int dx,int dy,int* evidence){
    if(unsigned(x)>=nx||unsigned(y)>=ny||dx < -200||dx>200||dy < -72||dy>72)return 0;
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Job job{state.get(),a,b,out,0,70,2,false};
    Work work{job,levels.get(),1,false,plans.get()};
    work.run();
    if(!work.needs_plans()||work.camera.valid||work.line.valid||work.overlay)return 0;
    auto& p=plans->p[y][x];
    if(p.dual||p.layers||p.bracket||p.prefer_main)return 0;
    Move m{dx,dy,0};
    auto e=check_border(job,x,y,p.main,m);
    int facts[]={p.main.x,p.main.y,e.old,e.alt,e.inside_old,e.inside_alt,e.n};
    std::memcpy(evidence,facts,sizeof(facts));
    p.main=m;
    for(int d=0;d<draw_tasks;d++)work.render(d);
    return 1;
}

extern "C" EXPORT int weak_vote(const uint8_t* a,const uint8_t* b,uint8_t* out,int* trace){
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Job job{state.get(),a,b,out,0,70,2,false};
    Work work{job,levels.get(),1,false,plans.get()};
    work.run();
    bool local=work.needs_plans() && !work.camera.valid && !work.line.valid && !work.overlay;
    for(int k=1;k<Count;k++)std::memcpy(out+k*bytes,out,bytes);
    std::memset(trace,0,sizeof(int)*ny*nx*(2*Count+3));
    if(!local)return 0;
    auto trials=std::make_unique<Trial[]>(ny*nx);
    for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        auto& t=trials[y*nx+x];
        t=decide_tile(job,*plans,x,y);
        *trace++=t.n;*trace++=t.before;*trace++=t.after;
        for(auto m:t.m){*trace++=m.x;*trace++=m.y;}
    }
    for(int k=1;k<Count;k++){
        job.dest=out+k*bytes;
        bool dirty[draw_tasks]{};
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            auto& t=trials[y*nx+x];
            plans->p[y][x].main=t.m[k];
            if(!distance(t.m[0],t.m[k]))continue;
            // Junction can consult one axial neighbor. Redraw its group too.
            for(int v=high(0,y-1);v<=low(ny-1,y+1);++v)
                for(int u=high(0,x-1);u<=low(nx-1,x+1);++u)dirty[(v*nx+u)/group]=true;
        }
        for(int d=0;d<draw_tasks;d++)if(dirty[d])work.render(d);
#ifdef CHECK_REPLAY
        auto reference=std::make_unique<uint8_t[]>(bytes);
        job.dest=reference.get();
        for(int d=0;d<draw_tasks;d++)work.render(d);
        if(std::memcmp(out+k*bytes,reference.get(),bytes))return -1;
#endif
    }
    return 1;
}
