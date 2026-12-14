// Full-resolution refinement. Arm and the simulator share the tie breaks.
#pragma once
#include "pyramid.h"

namespace zr::adaptive {
inline int distance(Move a,Move b){
    return diff(a.x,b.x)+diff(a.y,b.y);
}
inline int regularizer(int dx,int dy) {
    return (dx||dy)?128+4*(diff(dx,0)+diff(dy,0)):0;
}
#ifdef __hexagon__
// Pairwise reductions keep the independent candidate scores in the vector
// file until one entire search step is done. Every fourth word is a sum.
inline V fold(V a,V b){
    HVX_VectorPair p=Q6_W_vdeal_VVR(b,a,-4);
    return add(Q6_V_lo_W(p),Q6_V_hi_W(p));
}
inline void reduce(V a,V b,V c,V d,V e,V f,V g,V h,int* scores){
    V s=fold(fold(fold(a,b),fold(c,d)),fold(fold(e,f),fold(g,h)));
    s=add(s,Q6_V_vror_VR(s,8));
    s=add(s,Q6_V_vror_VR(s,4));
    *reinterpret_cast<V*>(scores)=s;
}
using Partial=V;
#else
using Partial=int;
#endif

template<int Rows,int Style=0>
inline Partial stripes(const Job& job,int x,int y,int dx,int dy){
    // Each real frame anchors half the rows. Clamp both sample origins
    // together to keep the displacement constant at the screen boundaries.
    int u=bound(x+dx,W-32);
    int v=bound(x-dx,W-32);
#ifdef __hexagon__
    V score=Q6_V_vzero();
#pragma clang loop unroll(full)
#else
    int score=0;
#endif
    for(int k=0;k<Rows;k++){
        int row=y+(2*k+1)*16/Rows-1;
        bool left=Style!=2 && k<Rows/2;
        int ax=left?u-dx:v;
        int bx=left?u:v+dx;
        int ay=left?bound(bound(row,H-1)+dy,H-1)-dy:bound(row-dy,H-1);
        int by=bound(ay+dy,H-1);
        ay=by-dy;
        auto a=job.a+pitch*(ay-job.first_row)+4*ax;
        auto b=job.b+pitch*(by-job.first_row)+4*bx;
#ifdef __hexagon__
        score=add(score,sad(load(a),load(b)));
#else
        for(int i=0;i<128;i++)score+=diff(a[i],b[i]);
#endif
    }
    return score;
}

template<int Rows,int N,int Style=0>
inline int evaluate(const Job& job,int x,int y,const Move (&moves)[8],Move& best) {
    static_assert(N==2 || (N>=5 && N<=8));
    alignas(128) int scores[32];
#ifdef __hexagon__
    auto score=[&](int k) { return stripes<Rows,Style>(job,x,y,moves[k].x,moves[k].y); };
    // Evaluate stationary motion alongside the seed candidates, but
    // compare it with the final result after the local refinement.
    V z=Q6_V_vzero();
    if constexpr(N==2){
        V a=fold(score(0),score(1));
        a=add(a,Q6_V_vror_VR(a,32));
        a=add(a,Q6_V_vror_VR(a,16));
        a=add(a,Q6_V_vror_VR(a,8));
        a=add(a,Q6_V_vror_VR(a,4));
        *reinterpret_cast<V*>(scores)=a;
        scores[4]=scores[16];
    }else{
        reduce(score(0),score(1),score(2),score(3),score(4),score(5),
               N>=6?score(6):z,N>=7?score(7):z,scores);
    }
#else
    for(int i=0;i<((N>=5&&N<8)?N+1:N);i++)scores[i*4]=stripes<Rows,Style>(job,x,y,moves[i].x,moves[i].y);
#endif
    for(int i=0;i<N;i++){
        Move c=moves[i];
        int reg=Style ? (c.x||c.y?64+diff(c.x,0)+diff(c.y,0):0):regularizer(c.x,c.y);
        c.cost=scores[i*4]*(4/Rows)+reg;
        if(c.cost<best.cost)best=c;
    }
    if constexpr(N>=5 && N<8)return scores[N*4]*(4/Rows);
    return 0;
}

template<int Rows,int Step>
inline void step(const Job& job,int x,int y,Move& b){
    const int l=b.x-Step,r=b.x+Step,t=b.y-Step,u=b.y+Step;
    Move cand[8]={{l,t,0},{b.x,t,0},{r,t,0},{l,b.y,0},{r,b.y,0},{l,u,0},{b.x,u,0},{r,u,0}};
    evaluate<Rows,8>(job,x,y,cand,b);
}

#ifdef __hexagon__
// When the seeds and the entire 4,2,1 search fit, half of all
// matching scanlines are invariant. Load those four strips only once.
struct Anchors {
    const uint8_t *a,*b;
    V left0,left1,right0,right1;
    inline V score(int dx,int dy) const {
        const int d=4*dx+pitch*dy;
        V s=add(sad(left0,load(b+d)),sad(left1,load(b+(8*pitch+d))));
        V t=add(sad(right0,load(a+(16*pitch-d))),sad(right1,load(a+(24*pitch-d))));
        return add(s,t);
    }
    static inline void improve(Move& best,int dx,int dy,int cost) {
        cost+=regularizer(dx,dy);
        if(cost<best.cost)best={dx,dy,cost};
    }
    inline void axis(Move& best,int x,int y) const {
        const int l=best.x-x,r=best.x+x,t=best.y-y,u=best.y+y;
        V d=fold(score(l,t),score(r,u));
        d=add(d,Q6_V_vror_VR(d,32));
        d=add(d,Q6_V_vror_VR(d,16));
        d=add(d,Q6_V_vror_VR(d,8));
        d=add(d,Q6_V_vror_VR(d,4));
        improve(best,l,t,Q6_R_vextract_VR(d,0));
        improve(best,r,u,Q6_R_vextract_VR(d,64));
    }
    template<bool Guided,bool Layer>
    inline Move search(const Move* seed) const {
        Move best{0,0,0x7fffffff};
        alignas(128) int scores[32];
        auto tap=[&](int i){return score(seed[i].x,seed[i].y);};
        reduce(tap(0),tap(1),tap(2),tap(3),tap(4),score(0,0),Guided?tap(5):Q6_V_vzero(),Layer?tap(6):Q6_V_vzero(),scores);
        int z=scores[20];
        for(int i=0;i<5;i++)improve(best,seed[i].x,seed[i].y,scores[i*4]);
        if constexpr(Guided)improve(best,seed[5].x,seed[5].y,scores[24]);
        if constexpr(Layer)improve(best,seed[6].x,seed[6].y,scores[28]);
        if(best.cost>240){
            // The fitted seed has already had subpixel refinement.
            // Search its eight immediate neighbors in a single reduction.
            if constexpr(Guided)if(!distance(seed[Layer?6:5],best)){
                auto x=best.x,y=best.y;
                auto u=[&](int a,int b){return score(x+a,y+b);};
                reduce(u(-1,-1),u(0,-1),u(1,-1),u(-1,0),u(1,0),u(-1,1),u(0,1),u(1,1),scores);
                for(int k=0;k<8;k++){
                    int t=k+(k>=4);
                    improve(best,x+t%3-1,y+t/3-1,scores[k*4]);
                }
                return z<best.cost?Move{0,0,z}:best;
            }
            for(int s=4;s;s>>=1){
                axis(best,s,0);
                axis(best,0,s);
            }
        }
        return z<best.cost?Move{0,0,z}:best;
    }
};
template<bool Guided=false,bool Layer=false>
inline bool interior_search(Job& j,int x,int y,const Move* seed,Move& out){
    int xm=0,ym=0;
    for(int i=0;i<(Layer?7:Guided?6:5);i++){
        int a=diff(seed[i].x,0),b=diff(seed[i].y,0);
        if(xm<a)xm=a;
        if(ym<b)ym=b;
    }
    if(x<xm+7 || x+xm+7>W-32 || y+3<ym+7 || y+27+ym+7>=H)return false;
    int off=(y+3-j.first_row)*pitch+x*4;
    auto p=j.a+off,q=j.b+off;
    Anchors taps{p,q,*reinterpret_cast<const V*>(p),*reinterpret_cast<const V*>(p+8*pitch),
                    *reinterpret_cast<const V*>(q+16*pitch),*reinterpret_cast<const V*>(q+24*pitch)};
    out=taps.search<Guided,Layer>(seed);
    return true;
}
#endif

template<int Rows,bool Axes=false,int Style=0,bool Guided=false,bool Layer=false,class Hint=int>
inline void refine_row(Job& job,int j,int x0=0,int x1=nx,Hint hint={}){
    const auto& field=job.s->coarse;
    int y=j*32;
    for(int i=x0;i<x1;i++){
        Move c=field[j][i];
        if(!c.x && !c.y && c.cost<=(Style?44:22)){
            job.s->fine[j][i]=c;
            continue;
        }
        int x=i*32;
        Move b{0,0,0x7fffffff};
        Move m[8]={c,field[j][i?i-1:i],field[j][i+1<nx?i+1:i],
                   field[j?j-1:j][i],field[j+1<ny?j+1:j][i],{0,0,0}};
        // Leave space for the stationary cost after the last seed.
        if constexpr(Guided)m[Layer?6:5]=hint(x+16,y+16);
        // A side scroller can have a second plane moving more slowly.
        // Reserve one otherwise unused reduction lane for an intermediate
        // seed. Keep zero motion separate and search the winner as usual.
        if constexpr(Layer){
            static_assert(Guided && Axes && !Style);
            auto half=[](int v){return (v+(v>0)-(v<0))/2;};
            m[5]={half(m[6].x),half(m[6].y),0};
        }
#ifdef __hexagon__
        if constexpr(Rows==4 && Axes && !Style){
            if(interior_search<Guided,Layer>(job,x,y,m,job.s->fine[j][i]))continue;
        }
#endif
        // Compare the intermediate seed before the fitted displacement.
        // Matches to the regular seeds keep priority in a tie.
        int z=evaluate<Rows,Layer?7:Guided?6:5,Style>(job,x,y,m,b);
        if constexpr(Guided){
            if(!distance(m[Layer?6:5],b) && b.cost>240){
                step<Rows,1>(job,x,y,b);
                if(z<b.cost)b={0,0,z};
                job.s->fine[j][i]=b;
                continue;
            }
        }
        if constexpr(Axes){
            for(int step=4;step;step/=2){
                if(step==4 ? b.cost<=(Style?384:240) : Style && b.cost<=480)break;
                for(int axis=0;axis<2;axis++){
                    int dx=axis?0:step,dy=axis?step:0;
                    Move cand[8]={{b.x-dx,b.y-dy,0},{b.x+dx,b.y+dy,0}};
                    evaluate<Rows,2,Style>(job,x,y,cand,b);
                }
            }
        }else if(b.cost>240){
            step<Rows,4>(job,x,y,b);
            step<Rows,2>(job,x,y,b);
            step<Rows,1>(job,x,y,b);
        }
        if(z<b.cost)b={0,0,z};
        job.s->fine[j][i]=b;
    }
}
} // namespace zr::adaptive
