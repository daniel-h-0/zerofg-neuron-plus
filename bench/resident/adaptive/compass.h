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
        constexpr Kernel(int reach=0){
            constexpr int X[]={16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6,0,6,11,15};
            constexpr int Y[]={0,6,11,15,16,15,11,6,0,-6,-11,-15,-16,-15,-11,-6};
            for(int s=-range;s<=range;s++)for(int j=0;j<3;j++)for(int i=0;i<16;i++){
                int radius=reach?(j+1)*reach/3:(5+4*j)*(H/360)/2;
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
#ifdef __hexagon__
    // Use the column index to break ties, just as in the left-to-right
    // scan. The right-hand vector may extend into the eighth-grid halo.
    struct Columns {
        alignas(128) int index[32]{};
        constexpr Columns(){for(int i=0;i<32;i++)index[i]=i;}
    };
    struct Fraction {
        V pair;  // two positive halfwords, numerator low and denominator high
        V x;
        inline void take(Fraction other){
            V flipped=Q6_Vw_vsub_VwVw(Q6_Vuw_vlsr_VuwR(other.pair,16),
                                        Q6_Vw_vasl_VwR(other.pair,16));
            V cross=Q6_Vw_vdmpy_VhVh_sat(pair,flipped);
            V delta=add(Q6_Vw_vasl_VwR(cross,7),Q6_Vw_vsub_VwVw(x,other.x));
            auto replace=Q6_Q_vcmp_gt_VwVw(delta,Q6_V_vzero());
            pair=Q6_V_vmux_QVV(replace,other.pair,pair);
            x=Q6_V_vmux_QVV(replace,other.x,x);
        }
    };
    template<bool spread>
    static Seed minimum(V a,V b,V u,V v,int y,int spin){
        static constexpr Columns indices{};
        V lane=*reinterpret_cast<const V*>(indices.index);
        auto valid=Q6_Q_vsetq_R(2*(2*dx+1-64));
        static_assert(2*dx+1>64 && 2*dx+1<128);
        if constexpr(spread){
            // Numerators are at most 624 and denominators at most 1272.
            // A sentinel 4096/1 loses every comparison. A signed product
            // difference times 128 plus the index still fits in 32 bits.
            V n=Q6_V_vsplat_R(48*0x10001),d=Q6_V_vsplat_R(144*0x10001);
            auto left=Q6_W_vshuff_VVR(Q6_Vh_vadd_VhVh(u,d),Q6_Vh_vadd_VhVh(a,n),-2);
            auto right=Q6_W_vshuff_VVR(Q6_V_vmux_QVV(valid,Q6_Vh_vadd_VhVh(v,d),Q6_V_vsplat_R(0x10001)),
                                        Q6_V_vmux_QVV(valid,Q6_Vh_vadd_VhVh(b,n),Q6_V_vsplat_R(0x10001000)),-2);
            Fraction f{Q6_V_lo_W(left),lane},g{Q6_V_lo_W(right),add(lane,Q6_V_vsplat_R(64))};
            f.take({Q6_V_hi_W(left),add(lane,Q6_V_vsplat_R(32))});
            g.take({Q6_V_hi_W(right),add(lane,Q6_V_vsplat_R(96))});
            f.take(g);
#pragma clang loop unroll(full)
            for(int k=64;k>=4;k>>=1)
                f.take({Q6_V_vror_VR(f.pair,k),Q6_V_vror_VR(f.x,k)});
            int pair=Q6_R_vextract_VR(f.pair,0);
            return {Q6_R_vextract_VR(f.x,0)-dx,y,spin,(pair&65535)*4096/(pair>>16)};
        }else{
            b=Q6_V_vmux_QVV(valid,b,Q6_V_vsplat_R(0x7fff7fff));
            auto left=Q6_W_vshuff_VVR(a,Q6_V_vzero(),-2);
            auto right=Q6_W_vshuff_VVR(b,Q6_V_vzero(),-2);
            V l=Q6_Vw_vmin_VwVw(Q6_V_lo_W(left),add(Q6_V_hi_W(left),Q6_V_vsplat_R(32)));
            V r=Q6_Vw_vmin_VwVw(Q6_V_lo_W(right),add(Q6_V_hi_W(right),Q6_V_vsplat_R(32)));
            V m=add(lane,Q6_Vw_vmin_VwVw(l,add(r,Q6_V_vsplat_R(64))));
#pragma clang loop unroll(full)
            for(int k=64;k>=4;k>>=1)m=Q6_Vw_vmin_VwVw(m,Q6_V_vror_VR(m,k));
            int key=Q6_R_vextract_VR(m,0);
            return {(key&65535)-dx,y,spin,key>>16};
        }
    }
#endif
    // On narrow views the center can be a blank wall. Spread the
    // rings where there is room and compare the error with the
    // detail in both patches. Only retry a failed camera proposal.
    template<bool spread>
    static void measure(void* ctx,int id,int){
        auto& t=*static_cast<Compass*>(ctx);
        static constexpr Kernel original{},small(H==720?13:19),medium(H==720?18:27),wide(H==720?23:35);
        static_assert(dx+(H==720?24:37)<ew/2);
        for(int v=id;v<rows;v+=groups){
            int y=v-dy;
            int space=(eh-1)/2-diff(y,0);
            const Kernel& kernel=!spread?original:space>=(H==720?24:37)?wide:space>=(H==720?19:28)?medium:small;
            for(int i=0;i<spin;i++){
                auto& p=t.slot[v][i];
#ifdef __hexagon__
                V left{},right{},lowhalf{},highhalf{},prev{},next{};
                V cap=Q6_V_vsplat_R(spread?0x0c0c0c0c:0x24242424),reverse=Q6_V_vsplat_R(0x7f7f7f7f);
#else
                int sum[2*dx+1]{},detail[2*dx+1]{};
                int prev[2*dx+1]{},next[2*dx+1]{};
#endif
                bool first=true;
                for(auto d:kernel.tests[i]){
                    auto a=t.a.row(eh/2-y+d.y)+ew/2+d.x;
                    auto b=t.b.row(eh/2+y+d.v)+ew/2+d.u;
#ifdef __hexagon__
                    // Lane i reads x=dx-i from A and i-dx from B.
                    // Eighth rows have 128 bytes of padding on each side.
                    V u=Q6_V_vdelta_VV(load(a+dx-127),reverse);
                    V v=load(b-dx);
                    V w=Q6_Vub_vmin_VubVub(Q6_Vub_vabsdiff_VubVub(u,v),cap);
                    if constexpr(spread){
                        if(!first){
                            auto d=Q6_Vub_vmax_VubVub(Q6_Vub_vabsdiff_VubVub(u,prev),Q6_Vub_vabsdiff_VubVub(v,next));
                            auto g=Q6_Wuh_vunpack_Vub(Q6_Vub_vmin_VubVub(d,Q6_V_vsplat_R(0x18181818)));
                            lowhalf=Q6_Vh_vadd_VhVh(lowhalf,Q6_V_lo_W(g));
                            highhalf=Q6_Vh_vadd_VhVh(highhalf,Q6_V_hi_W(g));
                        }
                        prev=u;next=v;
                    }
                    auto z=Q6_Wuh_vunpack_Vub(w);
                    left=Q6_Vh_vadd_VhVh(left,Q6_V_lo_W(z));
                    right=Q6_Vh_vadd_VhVh(right,Q6_V_hi_W(z));
#else
                    for(int x=-dx;x<=dx;x++){
                        int n=x+dx,u=a[-x],v=b[x];
                        sum[n]+=low(spread?12:36,diff(u,v));
                        if constexpr(spread){
                            if(!first)detail[n]+=low(24,high(diff(u,prev[n]),diff(v,next[n])));
                            prev[n]=u;next[n]=v;
                        }
                    }
#endif
                    first=false;
                }
#ifdef __hexagon__
                p=minimum<spread>(left,right,lowhalf,highhalf,y,i-range);
#else
                if constexpr(spread){
                    // Cross multiply to select the ratio with a single
                    // division per row and spin. Both products fit in 20 bits.
                    int k=0;
                    for(int n=1;n<=2*dx;n++)
                        if((sum[n]+48)*(detail[k]+144)<(sum[k]+48)*(detail[n]+144))k=n;
                    p={k-dx,y,i-range,(sum[k]+48)*4096/(detail[k]+144)};
                }else for(int x=-dx;x<=dx;x++)if(sum[x+dx]<p.value)p={x,y,i-range,sum[x+dx]};
#endif
            }
        }
    }
    template<bool spread>
    static void grade(void* ctx,int id,int){
        auto& t=*static_cast<Compass*>(ctx);
        auto p=t.best[id];
        if(p.value>=1<<26)return;
        auto& best=t.choice[id];
        constexpr float ks[]={.17f,.32f,.6f,1.f,1.5f,2.5f,4.f,6.f,9.f,14.f,20.f,30.f};
        constexpr float narrow[]={.10f,.19f,.34f,.56f};
        auto values=spread?narrow:ks;
        for(int n=-1;n<=1;n++)for(int i=0;i<(spread?4:12);i++){
            float v=values[i];
            Bank z{16.f*p.x,16.f*p.y,(2*p.r+n)*(W/32.f),v};
            if(z.momentum()>(spread?.12f:.108f))break;
            int q=Bank::score<4,20>(t.a,t.b,z.axes());
            if(q<best.cost)best={q,z};
        }
    }
    template<bool spread=false,class Run>
    static int attempt(Turn& turn,const Job& j,View& target,Run run,Bank::Stencil* edges=nullptr){
        Compass c{turn.a,turn.b};
        int rc=run(measure<spread>,&c,groups);if(rc)return rc;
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
        if((rc=run(grade<spread>,&c,keep)))return rc;
        Choice q;
        for(auto& x:c.choice)if(x.cost<q.cost)q=x;
        if(q.cost>=(spread?1100:1<<28))return 0;
        View v;
        if((rc=q.z.fit(j,run,v,turn.levels,0,true,false,edges)))return rc;
        if(!spread || (v.valid && Project{v}.strong()))Bank::consider(target,v);
        return 0;
    }
};
}
