// A brightness jump can defeat the matcher without a scene change.
// Inspect the luma change only when both searches have weak evidence.
#pragma once
#include "consensus.h"

namespace zr::adaptive {
// Detect a global change in exposure on a stationary image. Sample
// luma on two interleaved grids so the check is cheap on normal pairs.
// Only the byte comparison can authorize an exact duplicate shortcut.
enum class Pair { Motion, Maybe, Same, Fade };
inline Pair inspect_pair(const Eighth& a,const Eighth& b){
    int sum_a=0,sum_b=0,pixels=0,change=0;
    for(int y=2;y<eh;y+=8)for(int x=2;x<ew;x+=8){
        int u=a.row(y)[x],v=b.row(y)[x];
        sum_a+=u;sum_b+=v;
        change+=diff(u,v);
        ++pixels;
    }
    if(!change)return Pair::Maybe;
    if(change<3*pixels || diff(sum_a,sum_b)*20<change*19)return Pair::Motion;
    // On a fade, the ratio of the two means predicts individual taps.
    // Restrict the move from a flat dark frame to very dark scenes.
    int scale=high(sum_a,sum_b);
    if(low(sum_a,sum_b)<pixels && scale>20*pixels)return Pair::Motion;
    int bad=0,seen=0;
    for(int y=1;y<eh;y+=4)for(int x=1;x<ew;x+=4){
        int u=a.row(y)[x],v=b.row(y)[x];
        bad+=diff(sum_b*u,sum_a*v)>scale*3;
        ++seen;
    }
    return bad*64<=seen ? Pair::Fade:Pair::Motion;
}

// Run on the vector workers. Calling scalar libc on two full VTCM
// buffers can take more time than the entire interpolation budget.
inline bool equal_band(const uint8_t* a,const uint8_t* b){
#ifdef __hexagon__
    V d=Q6_V_vzero();
    for(int i=0;i<8*pitch;i+=128){
        V l=*reinterpret_cast<const V*>(a+i);
        V r=*reinterpret_cast<const V*>(b+i);
        d=Q6_V_vor_VV(d,Q6_V_vxor_VV(l,r));
    }
    for(int s=64;s>=4;s/=2)d=Q6_V_vor_VV(d,Q6_V_vror_VR(d,s));
    return !Q6_R_vextract_VR(d,0);
#else
    return !memcmp(a,b,8*pitch);
#endif
}

// A fast camera move can destroy the local vote while preserving the
// scene. Probe correlation on a decimated luma grid only on a proposed
// cut. Ignore detail fixed to the screen at either sample location.
// Return 2*cov/(varA+varB) in tenths. Differences in contrast reduce
// the score. Swapping the inputs negates the shift but preserves it.
inline int correspondence(const Eighth& a,const Eighth& b,int dx,int dy){
    int n=0,seen=0,left=0,right=0,ll=0,rr=0,lr=0;
    for(int y=9;y<eh-9;y+=4){
        auto a0=a.row(y-dy),b0=b.row(y-dy);
        auto a1=a.row(y+dy),b1=b.row(y+dy);
        for(int x=9;x<ew-9;x+=4){
            int u=a0[x-dx],v=b1[x+dx];
            ++seen;
            if(diff(u,b0[x-dx])<=1 || diff(v,a1[x+dx])<=1)continue;
            ++n;
            left+=u;right+=v;
            ll+=u*u;rr+=v*v;lr+=u*v;
        }
    }
    if(n*2<seen)return 0;
    int64_t spread=int64_t(n)*(ll+rr)-int64_t(left)*left-int64_t(right)*right;
    if(spread<2LL*16*16*n*n)return 0;
    int64_t joint=int64_t(n)*lr-int64_t(left)*right;
    return int(20*joint/spread);
}
inline bool camera_move(const Eighth& a,const Eighth& b){
    if(correspondence(a,b,0,0)<4)return false;
    // Each displacement is split symmetrically around the center, four
    // eighth-grid samples per side. Require a second strong alignment.
    for(int y=-4;y<=4;y+=4)for(int x=-4;x<=4;x+=4)
        if((x||y) && correspondence(a,b,x,y)>=6)return true;
    return false;
}

inline bool changed_scene(const State& s,const Eighth& a,const Eighth& b,bool check_camera=false) {
    constexpr int n=nx*ny;
    int rough=0,fine=0,good=0;
    for(int j=0;j<ny;++j)for(int i=0;i<nx;++i){
        rough+=s.coarse[j][i].cost;
        int err=s.fine[j][i].cost;
        fine+=err;
        good+=err<18*384;
    }
    // An isolated bad patch, caption or wipe must not end the pair.
    if(rough<8*64*n || fine<18*384*n || good*3>=2*n)return false;
    int supported=0;
    for(int j=0;j<ny;++j)for(int i=0;i<nx;++i){
        Move m=s.fine[j][i];
        int votes=0;
        for(int y=high(0,j-1);y<=low(ny-1,j+1);y++)
            for(int x=high(0,i-1);x<=low(nx-1,i+1);x++)
                votes+=distance(m,s.fine[y][x])<=3;
        supported+=votes>=3; // self and two independent neighbors
    }
    if(3*supported>=n)return false;
    int signed_sum=0,absolute=0;
    int min_a=255,max_a=0,min_b=255,max_b=0;
    for(int y=1;y<eh;y+=4)for(int x=1;x<ew;x+=4){
        int l=a.row(y)[x],r=b.row(y)[x];
        signed_sum+=r-l;
        absolute+=diff(r,l);
        min_a=low(min_a,l);max_a=high(max_a,l);
        min_b=low(min_b,r);max_b=high(max_b,r);
    }
    // If nearly all the luma change goes in one direction and both
    // images still show detail, keep the pair through the flash.
    if(low(max_a-min_a,max_b-min_b)>=16 && 8*diff(signed_sum,0)>=7*absolute)return false;
    return !check_camera || !camera_move(a,b);
}
} // namespace zr::adaptive
