// Detect a stationary stroke over moving content. A color shared by the
// two reals is useful only when the pixels just beyond its edge change.
// The two trajectories use independent checks, including the shifted grid.
#pragma once
#include <initializer_list>
#include "warp.h"

namespace zr::adaptive {
constexpr int contrast=64, difference=20;
inline bool stationary_edge(const Job& j,int x,int y0,int y1){
    // Use exactly the same four sample origins in a full frame and
    // a local band. Never wrap the last column to the start of a row.
#ifdef __hexagon__
    V found=Q6_V_vzero();
    const V detail=Q6_V_vsplat_R(contrast),gap=Q6_V_vsplat_R(difference);
#endif
    for(int k=0;k<4;k++){
        int y=low(y0+3+8*k,y1-2),at=y*pitch+4*x;
#ifdef __hexagon__
        auto a=reinterpret_cast<const V*>(j.a+at),b=reinterpret_cast<const V*>(j.b+at);
        V l=*a,r=*b;
        auto edge=[&](V u,V v){
            auto first=Q6_Q_vcmp_gt_VwVw(sad(l,u),detail);
            auto second=Q6_Q_vcmp_gt_VwVw(sad(l,v),detail);
            auto moving=Q6_Q_vcmp_gt_VwVw(sad(u,v),gap);
            return Q6_Q_and_QQ(moving,Q6_Q_and_QQ(first,second));
        };
        auto h=edge(Q6_V_vror_VR(l,4),Q6_V_vror_VR(r,4));
        auto v=edge(a[W/32],b[W/32]);
        auto strong=Q6_Q_or_QQ(v,Q6_Q_and_QQ(h,Q6_Q_vsetq_R(124)));
        found=Q6_V_vmux_QVV(Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(l,r),strong),
                            Q6_V_vsplat_R(-1),found);
#else
        for(int i=0;i<32;i++){
            int z=at+4*i;
            if(memcmp(j.a+z,j.b+z,4))continue;
            for(int off:{4,pitch}){
                if(off==4 && i==31)continue;
                int a=0,b=0,d=0;
                for(int c=0;c<4;c++){
                    a+=diff(j.a[z+c],j.a[z+off+c]);
                    b+=diff(j.a[z+c],j.b[z+off+c]);
                    d+=diff(j.a[z+off+c],j.b[z+off+c]);
                }
                if(a>contrast && b>contrast && d>difference)return true;
            }
        }
#endif
    }
#ifdef __hexagon__
    for(int n=64;n>=4;n/=2)found=Q6_V_vor_VV(found,Q6_V_vror_VR(found,n));
    return Q6_R_vextract_VR(found,0)!=0;
#else
    return false;
#endif
}

// Four probes spaced eight lines apart can miss a horizontal rule
// entirely. Follow one column through the same tile to catch it. The
// resulting map belongs to this pair and serves every timestamp.
inline bool stationary_column(const Job& j,int x,int y0,int y1){
#ifdef __hexagon__
    // A bit per row in each of the 32 column lanes. One whole row
    // has to match, and the center just below it must have changed.
    // Fold horizontally once, then examine only the surviving rows.
    V same=Q6_V_vzero(),one=Q6_V_vsplat_R(1);
#pragma clang loop unroll_count(4)
    for(int y=y0;y<y1;y++){
        int offset=y*pitch+4*x;
        V l=*reinterpret_cast<const V*>(j.a+offset);
        V r=*reinterpret_cast<const V*>(j.b+offset);
        same=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_eq_VwVw(l,r),add(same,same),one);
    }
    V all=same;
    for(int n=64;n>=4;n/=2)all=Q6_V_vand_VV(all,Q6_V_vror_VR(all,n));
    V possible=Q6_V_vand_VV(Q6_Vuw_vlsr_VuwR(all,1),Q6_V_vnot_V(same));
    uint32_t active=Q6_R_vextract_VR(possible,15*4);
    while(active){
        int y=y1-2-__builtin_ctz(active);
        active&=active-1;
        int i=y*pitch+4*(x+15);
        int a=0,b=0,d=0;
        for(int c=0;c<4;c++){
            int l=j.a[i+c],u=j.a[i+pitch+c],v=j.b[i+pitch+c];
            a+=diff(l,u);b+=diff(l,v);d+=diff(u,v);
        }
        if(a>contrast && b>contrast && d>difference)return true;
    }
#else
    for(int y=y0;y+1<y1;y++){
        int i=y*pitch+4*(x+15);
        if(memcmp(j.a+i,j.b+i,4))continue;
        int a=0,b=0,d=0;
        for(int c=0;c<4;c++){
            int l=j.a[i+c],u=j.a[i+pitch+c],v=j.b[i+pitch+c];
            a+=diff(l,u);b+=diff(l,v);d+=diff(u,v);
        }
        // The extra column supplies evidence only for a flat run
        // shared across the tile. It must not activate on a lone pixel.
        if(a>contrast && b>contrast && d>difference &&
           !memcmp(j.a+i-15*4,j.b+i-15*4,128))return true;
    }
#endif
    return false;
}

inline bool stationary_cross(const Job& j,int x,int y0,int y1){
    return stationary_edge(j,x,y0,y1) || stationary_column(j,x,y0,y1);
}

inline bool stroke_near(const State& s,int x,int y){
    return s.stroke[y][x] || (x && s.stroke[y][x-1]) || (x+1<nx && s.stroke[y][x+1])
        || (y && s.stroke[y-1][x]) || (y+1<ny && s.stroke[y+1][x]);
}

// Is either trajectory sampling a stationary screen element? At fractional
// coordinates even one such sample contaminates the interpolated color.
// Require evidence of change throughout the opposite footprint. The
// remaining quarter of the disagreement still participates in the guard.
#ifdef __hexagon__
inline V unobstructed(V a,V b,V da,V db,V& cost,V out){
    V z=Q6_V_vzero(),gap=Q6_V_vsplat_R(difference);
    auto left=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(db,z),Q6_Q_vcmp_gt_VwVw(da,gap));
    auto right=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(da,z),Q6_Q_vcmp_gt_VwVw(db,gap));
    auto use=Q6_Q_and_QQ(Q6_Q_or_QQ(left,right),Q6_Q_vcmp_gt_VwVw(cost,gap));
    cost=Q6_V_vmux_QVV(use,Q6_Vuw_vlsr_VuwR(cost,2),cost);
    return Q6_V_vmux_QVV(use,Q6_V_vmux_QVV(left,a,b),out);
}
inline V change_at(const Job& j,int x,int y,int fx,int fy){
    auto compare=[&](int u,int v){
        return sad(strip(j.a,u,v),strip(j.b,u,v));
    };
    V d=compare(x,y);
    if(fx)d=Q6_Vw_vmin_VwVw(d,compare(x+1,y));
    if(fy){
        d=Q6_Vw_vmin_VwVw(d,compare(x,y+1));
        if(fx)d=Q6_Vw_vmin_VwVw(d,compare(x+1,y+1));
    }
    return d;
}
template<bool Repair>
inline V trajectory(const Job& j,const Sample& s,int y,int t,V& cost){
    if constexpr(!Repair)return predict<true,true>(j,s,y,t,cost);
    V a=sample<true>(j.a,s.ax,y+s.ay,s.fx,s.fy);
    V b=sample<true>(j.b,s.bx,y+s.by,s.fx,s.fy);
    cost=sad(a,b);
    V out=grid_time(a,b,t,s.fx||s.fy);
    if(s.ax==s.bx && s.ay==s.by)return out;
    V da=change_at(j,s.ax,y+s.ay,s.fx,s.fy);
    V db=change_at(j,s.bx,y+s.by,s.fx,s.fy);
    return unobstructed(a,b,da,db,cost,out);
}
#else
inline int change_at(const Job& j,int x,int y,int fx,int fy){
    int value=1024;
    for(int v=0;v<=int(fy!=0);v++)for(int u=0;u<=int(fx!=0);u++){
        int at=bound(y+v,H-1)*pitch+4*bound(x+u,W-1),cost=0;
        for(int c=0;c<4;c++)cost+=diff(j.a[at+c],j.b[at+c]);
        value=low(cost,value);
    }
    return value;
}
template<bool Repair>
inline void trajectory(const Job& j,const Sample& s,int y,int t,Pixels& p){
    predict<true>(j,s,y,t,p);
    if(!Repair || (s.ax==s.bx && s.ay==s.by))return;
    for(int i=0;i<32;i++){
        if(p.cost[i]<=difference)continue;
        int a=change_at(j,s.ax+i,y+s.ay,s.fx,s.fy);
        int b=change_at(j,s.bx+i,y+s.by,s.fx,s.fy);
        bool left=!b && a>difference,right=!a && b>difference;
        if(!left && !right)continue;
        for(int c=0;c<4;c++){
            p.rgba[i][c]=uint8_t(left?sample(j.a,s.ax+i,y+s.ay,s.fx,s.fy,c)
                                      :sample(j.b,s.bx+i,y+s.by,s.fx,s.fy,c));
        }
        p.cost[i]/=4;
    }
}
#endif
} // namespace zr::adaptive
