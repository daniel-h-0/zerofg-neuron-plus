#pragma once
#include "bank.h"
namespace zr::adaptive {
// A center patch can lose the match when the camera rolls. Test nine
// tangential shifts while searching center motion, retaining a few
// distinct peaks for a curvature check. Work on existing 1/8 luma.
// Each candidate is fitted and validated in the normal screen space.
struct Compass {
    const Eighth& a;
    const Eighth& b;
    static constexpr int range=4,spin=2*range+1;
    static constexpr int dy=H==720?30:44;
    static constexpr int dx=H==720?55:62;
    static constexpr int rows=dy*2+1;
    static constexpr int groups=4;
    static constexpr int keep=12;
    struct Seed {int x=0,y=0,r=0,value=1<<26;};
    struct Probe {int8_t x,y,u,v;};
    static constexpr int points=48;
    static_assert(2*dx<128 && points*36<32768);
    // The outer ring has radius 13 at 720p and 19 at 1080p. The
    // largest tangential offset grows it by less than one pixel.
    static_assert(dx+(H==720?14:20)<ew/2 && dy+(H==720?14:20)<eh/2);
    struct Kernel {
        Probe tests[spin][points]{};
        constexpr Kernel(){
            constexpr int X[]={16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6,0,6,11,15};
            constexpr int Y[]={0,6,11,15,16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6};
            for(int s=-range;s<=range;s++)for(int j=0;j<3;j++)for(int i=0;i<16;i++){
                int radius=(5+4*j)*(H/360)/2;
                int u=X[i]*radius*16,v=Y[i]*radius*16;
                int x=s*v/16,y=s*u/16;
                tests[s+range][j*16+i]={int8_t((u+x+128)>>8),int8_t((v-y+128)>>8),int8_t((u-x+128)>>8),int8_t((v+y+128)>>8)};
            }
        }
    };
    Seed slot[rows][spin]{};
    Seed best[keep]{};
    struct Choice {int cost=1<<28;Bank z;};
    Choice choice[keep]{};
    static void measure(void* ctx,int id,int){
        auto& t=*static_cast<Compass*>(ctx);
        static constexpr Kernel kernel{};
        for(int v=id;v<rows;v+=groups){
            int y=v-dy;
            for(int i=0;i<spin;i++){
                auto& p=t.slot[v][i];
#ifdef __hexagon__
                V left{},right{};
                V cap=Q6_V_vsplat_R(0x24242424),reverse=Q6_V_vsplat_R(0x7f7f7f7f);
#else
                int sum[2*dx+1]{};
#endif
                for(auto d:kernel.tests[i]){
                    auto a=t.a.row(eh/2-y+d.y)+ew/2+d.x;
                    auto b=t.b.row(eh/2+y+d.v)+ew/2+d.u;
#ifdef __hexagon__
                    // Lane i reads x=dx-i from A and i-dx from B.
                    // Eighth rows have 128 bytes of padding on each side.
                    V u=Q6_V_vdelta_VV(load(a+dx-127),reverse);
                    V w=Q6_Vub_vmin_VubVub(Q6_Vub_vabsdiff_VubVub(u,load(b-dx)),cap);
                    auto z=Q6_Wuh_vunpack_Vub(w);
                    left=Q6_Vh_vadd_VhVh(left,Q6_V_lo_W(z));
                    right=Q6_Vh_vadd_VhVh(right,Q6_V_hi_W(z));
#else
                    for(int x=-dx;x<=dx;x++)sum[x+dx]+=low(36,diff(a[-x],b[x]));
#endif
                }
#ifdef __hexagon__
                alignas(128) int16_t sum[128];
                *reinterpret_cast<V*>(sum)=left;
                *reinterpret_cast<V*>(sum+64)=right;
#endif
                for(int x=-dx;x<=dx;x++)if(sum[x+dx]<p.value)p={x,y,i-range,sum[x+dx]};
            }
        }
    }
    static void grade(void* ctx,int id,int){
        auto& t=*static_cast<Compass*>(ctx);
        auto p=t.best[id];
        if(p.value>=1<<26)return;
        auto& best=t.choice[id];
        constexpr float ks[]={.17f,.32f,.6f,1.f,1.5f,2.5f,4.f,6.f,9.f,14.f,20.f,30.f};
        for(int n=-1;n<=1;n++)for(float v:ks){
            Bank z{16.f*p.x,16.f*p.y,(2*p.r+n)*(W/32.f),v};
            if(z.momentum()>.108f)break;
            int q=Bank::score<4,20>(t.a,t.b,z.axes());
            if(q<best.cost)best={q,z};
        }
    }
    template<class Run>
    static int attempt(Turn& turn,const Job& j,View& target,Run run,Bank::Stencil* edges=nullptr){
        Compass c{turn.a,turn.b};
        int rc=run(measure,&c,groups);if(rc)return rc;
        for(int n=0;n<keep;n++){
            auto& found=c.best[n];
            for(auto& row:c.slot)for(auto p:row){
                if(p.value>=found.value)continue;
                bool repeat=false;
                for(int i=0;i<n;i++){
                    auto q=c.best[i];
                    if(diff(q.x,p.x)+diff(q.y,p.y)<=1 && diff(q.r,p.r)<=1){repeat=true;break;}
                }
                if(!repeat)found=p;
            }
        }
        if((rc=run(grade,&c,keep)))return rc;
        Choice q;
        for(auto& x:c.choice)if(x.cost<q.cost)q=x;
        if(q.cost>=1<<28)return 0;
        View v;
        if((rc=q.z.fit(j,run,v,turn.levels,0,true,false,edges)))return rc;
        Bank::consider(target,v);
        return 0;
    }
};
}
