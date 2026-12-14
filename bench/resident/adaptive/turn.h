// A fast diagonal turn can move even the center off the ordinary motion
// search grid. Match a single patch over a larger square. Estimate roll
// and perspective from a sparse ring, then check against the original
// quarter resolution data before offering this model to the renderer.
#pragma once
#include "view.h"

namespace zr::adaptive {
struct Turn : View {
    const Eighth& a;
    const Eighth& b;
    Turn(const Eighth* levels,int parity):a(levels[parity]),b(levels[1-parity]){}

    static constexpr int radius=H==720?20:26;
    static constexpr int half=6;
    static_assert(radius%2==0 && radius<64 && half+radius/2<eh/2);
    static_assert(half*half*4*32<32768);
    Move row[2*radius+1]{};
    int still=0;

    // In every row, lane l compares the first source at x-l to
    // the second at x+l (even displacement) and x+l+1 (odd).
    // The eightfold reduction already pads each side by >=128 bytes.
    void center(int v){
        Move best{0,v,1<<28};
        int y0=eh/2-half-(v>>1),x0=ew/2-half;
#ifdef __hexagon__
        V even{},odd{};
        V reverse=Q6_V_vsplat_R(0x7f7f7f7f),cap=Q6_V_vsplat_R(0x20202020);
        auto add_abs=[&](V cost,V p,V q){
            V d=Q6_Vub_vmin_VubVub(Q6_Vub_vabsdiff_VubVub(p,q),cap);
            return Q6_Vh_vadd_VhVh(cost,Q6_V_lo_W(Q6_Wuh_vunpack_Vub(d)));
        };
        for(int y=y0;y<y0+2*half;y++){
            auto p=a.row(y)+(x0+radius/2-127);
            auto q=b.row(y+v)+(x0-radius/2);
#pragma clang loop unroll_count(4)
            for(int i=0;i<2*half;i++){
                V l=Q6_V_vdelta_VV(load(p+i),reverse);
                even=add_abs(even,l,load(q+i));
                odd=add_abs(odd,l,load(q+i+1));
            }
        }
        alignas(128) short e[64],o[64];
        *reinterpret_cast<V*>(e)=even;
        *reinterpret_cast<V*>(o)=odd;
#endif
        for(int x=-radius;x<=radius;x++){
#ifdef __hexagon__
            int sum=(x&1?o:e)[(x+radius)/2];
#else
            int sum=0,left=x0-(x>>1);
            for(int y=y0;y<y0+2*half;y++){
                auto p=a.row(y)+left,q=b.row(y+v)+left+x;
                for(int i=0;i<2*half;i++)sum+=low(32,diff(p[i],q[i]));
            }
#endif
            if(sum<best.cost)best={x,v,sum};
            if(!x && !v)still=sum;
        }
        row[radius+v]=best;
    }
    static void match(void* ptr,int slot,int){
        auto& t=*static_cast<Turn*>(ptr);
        for(int y=slot-radius;y<=radius;y+=jobs)t.center(y);
    }
    bool seed(){
        Move best{0,0,still};
        for(auto v:row)if(v.cost<best.cost)best=v;
        if(still<400 || best.cost*10>=still*8 || diff(best.x,0)+diff(best.y,0)<6)return false;
        model.p[0]=8*best.x;model.p[1]=8*best.y;
        return true;
    }

    struct Pick { float r=0,t=0; int cost=1<<28; };
    Pick options[11]{};
    int grade(float r,float t)const{
        int sum=0;
        int cx=ew/2,cy=eh/2;
        int dx=ew/20,dy=eh/12;
        for(int j=-4;j<=4;j++)for(int i=-5;i<=5;i++){
            int x=cx+i*dx,y=cy+j*dy;
            float u=coord(x*8+4-W/2),v=coord(y*8+4-H/2);
            float tx=model.p[0],ty=model.p[1];
            float s=t*(u*tx+v*ty);
            int mx=nearest(.125f*(tx+u*s-v*r)),my=nearest(.125f*(ty+v*s+u*r));
            int aa=x-(mx>>1),bb=y-(my>>1);
            if(unsigned(aa)>=ew || unsigned(bb)>=eh ||
               unsigned(aa+mx)>=ew || unsigned(bb+my)>=eh){
                sum+=24;
                continue;
            }
            sum+=low(32,diff(a.row(bb)[aa],b.row(bb+my)[aa+mx]));
        }
        return sum;
    }
    static void test(void* ptr,int k,int){
        auto& turn=*static_cast<Turn*>(ptr);
        auto& best=turn.options[k];
        float r=(k-5)*(W/80.f);
        for(float t=0;t<=5.f;t+=.5f){
            int cost=turn.grade(r,t);
            if(cost<best.cost)best={r,t,cost};
        }
    }
    void curvature(){
        Pick best;
        for(auto v:options)if(v.cost<best.cost)best=v;
        model.p[3]=best.r;
        model.p[4]=best.t*model.p[0];
        model.p[5]=best.t*model.p[1];
    }
    static bool needed(const Job& j,const View& target){
        if(target.valid && target.ratio<.32f)return false;
        int moving=0,large=0;
        constexpr int n=(nx/2)*((ny+1)/2);
        for(int y=0;y<ny;y+=2)for(int x=y/2%2;x<nx;x+=2){
            auto v=j.s->coarse[y][x];
            moving+=v.x||v.y;
            large+=diff(v.x,0)+diff(v.y,0)>=32;
        }
        return 3*moving>2*n && 2*large>=n;
    }
    template<class Run>
    int find(const Job& j,View& target,Run run){
        int rc=run(match,this,jobs);
        if(rc || !seed())return rc;
        if((rc=run(test,this,11)))return rc;
        curvature();
        Batch b{j,model};
        for(int k=0;k<18;k++){
            b.k=k<5?1:k<9?2:k;
            if((rc=run(Batch::adjust,&b,jobs)))return rc;
            Model d;
            if(!b.sum().solve(d,1.f))return 0;
            float max=0;
            for(float c:d.p)if(absf(c)>max)max=absf(c);
            float cap=k>5?10.f:25.f;
            float gain=max>cap?cap/max:1;
            for(int i=0;i<8;i++)model.p[i]+=gain*d.p[i]*(k>8?.80f:1.f);
            if(model.variation()>540 || absf(model.p[0])>260 || absf(model.p[1])>210)return 0;
            if(k>=10 && max<.16f)break;
        }
        if(model.variation()<=2.f || model.flat())return 0;
        for(auto& v:model.p)v=nearest(v*128.f)*(1.f/128);
        b.u=model.p[0];b.v=model.p[1];
        if((rc=run(Batch::validate,&b,jobs)))return rc;
        valid=accept(b);
        if(valid && (!target.valid || ratio+.03f<target.ratio))target=*this;
        return 0;
    }
};
} // namespace zr::adaptive
