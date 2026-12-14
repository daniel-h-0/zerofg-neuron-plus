// A second 32x32 grid offset by (16,16) bridges both axes of the
// original motion field. Do not exchange candidates across known layers.
#pragma once
#include <type_traits>
#include "overlap.h"
#include "midpoint.h"
#include "occlusion.h"

namespace zr::adaptive {
// Reserve four levels for small texture changes. Only constrain an
// otherwise motion-compensated result with stationary midpoint evidence.
constexpr int slack=4;
#ifdef __hexagon__
inline V bracket(V rgb,V a,V b){
    V pad=Q6_V_vsplat_R(slack*0x01010101);
    V lo=Q6_Vub_vsub_VubVub_sat(Q6_Vub_vmin_VubVub(a,b),pad);
    V hi=Q6_Vub_vadd_VubVub_sat(Q6_Vub_vmax_VubVub(a,b),pad);
    return Q6_Vub_vmax_VubVub(lo,Q6_Vub_vmin_VubVub(hi,rgb));
}
#else
inline int bracket(int rgb,int a,int b){
    return high(low(a,b)-slack,low(high(a,b)+slack,rgb));
}
#endif

constexpr int corner_weight(int x,int y){
    int a=x<16?31-2*x:2*x-31;
    int b=y<16?31-2*y:2*y-31;
    // Twice each center's distance from the other grid's nearest seam.
    int d=32-(a>b?a:b),e=a<b?a:b;
    return (64*e/(d+e)+8)/16;
}

// Near either grid's seam, favor the prediction from the other grid.
// In the interior both predictions have usable support. A 3:1 taper on the
// first pixel, then 1:3 on the next, eases toward an equal mix.
constexpr int steady_weight(int x,int y){
    int a=x<16?31-2*x:2*x-31;
    int b=y<16?31-2*y:2*y-31;
    int d=32-(a>b?a:b),e=a<b?a:b;
    int s=d<e?d:e,k=s<4?4*s:16;
    return (16-k)*corner_weight(x,y)+2*k;
}

#ifdef __hexagon__
struct alignas(128) Weights {
    int lane[16][32]{};
    constexpr Weights(bool steady){
        for(int y=0;y<16;y++)for(int x=0;x<32;x++)
            lane[y][x]=(steady?steady_weight(x,y):16*corner_weight(x,y))*0x01010101;
    }
    V get(int y) const {return *reinterpret_cast<const V*>(lane[y<16?y:31-y]);}
};
inline constexpr Weights weights{false},steady{true};
inline V grid_weight(int mode,int y){
    return (mode>=41?steady:weights).get(y);
}

// Quarter interpolation rounded once. Truncate the inner average and
// round up the outer average to obtain (3*a+b+2)/4 exactly.
inline V protect_center(V rgb,V still,V d,V cost){
    V bias=add(d,Q6_V_vsplat_R(32));
    V m=Q6_Vub_vavg_VubVub(rgb,still);
    V out=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(add(cost,cost),bias),mean(m,rgb),rgb);
    out=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(cost,bias),mean(rgb,still),out);
    out=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(cost,add(bias,d)),mean(m,still),out);
    return Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(d,Q6_V_vzero()),out,still);
}
// A zero residual wins when only the main grid matched. Repetition can
// produce two exact matches with different colors. In that case keep the
// spatial blend. For nonnegative residuals, 1 - q is positive only at q=0.
inline V corner_gate(int mode,V cost,V q){
    V tie=Q6_Vw_vsub_VwVw(Q6_V_vsplat_R(mode>=45),q);
    return Q6_Vw_vmax_VwVw(cost,tie);
}
inline V mix_corner(V a,V b,V weight,V cost){
    // All four channels use the same weight out of 64. Even and odd
    // bytes become separate half sums, re-interleaved by the shift.
    auto sum=Q6_Wh_vmpa_WubWub(Q6_W_vcombine_VV(b,a),
        Q6_W_vcombine_VV(weight,Q6_Vw_vsub_VwVw(Q6_V_vsplat_R(0x40404040),weight)));
    V out=Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(sum),Q6_V_lo_W(sum),6);
    return Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(cost,Q6_V_vzero()),out,a);
}
#else
inline int protect_center(int rgb,int still,int d,int cost){
    if(!d)return still;
    int q=cost>2*d+32?3:cost>d+32?2:2*cost>d+32?1:0;
    return ((4-q)*rgb+q*still+2)/4;
}
#endif

#ifdef __hexagon__
// Bind the interpolation offsets once per strip. Keep the caller's
// clamped sampler for trajectories that reach outside the picture.
struct PhaseSource {
    int a,b,fx,fy;
    bool limited;
    bool bind(Sample s,int y0,int y1){
        limited=false;
        a=s.ay*pitch+s.ax*4;
        b=s.by*pitch+s.bx*4;
        fx=s.fx;fy=s.fy;
        return inside(s,y0,y1);
    }
};
// Each corner covers the right half of one tile and the left half
// of the next one. Cache each half-height vector strip for both clients.
struct EdgeCache {
    // First 32 rows store RGB. The next 32 keep the source disagreement.
    // Protect both predictions in the main pass using the same real pixels.
    alignas(128) V pixels[2][64];
    // Top and bottom half can have different motion. Each key is
    // the left coordinate of the next tile that may reuse this strip.
    // Add W for repaired strips so a neighbor with a different edge
    // decision recomputes its own version instead of reusing this one.
    int valid[2]={-2,-2};
};
inline V active_halves(int bits){
    return Q6_V_vmux_QVV(Q6_Q_vsetq_R(64),Q6_V_vsplat_R(-(bits&1)),Q6_V_vsplat_R(-((bits>>1)&1)));
}
inline V with_corner(int mode,V out,V still,V diff,V cost,const V* left,const V* right,int y,V active){
    V rgb=Q6_V_valign_VVR(right[y],left[y],64);
    V q=Q6_V_valign_VVR(right[y+32],left[y+32],64);
    rgb=protect_center(rgb,still,diff,q);
    return mix_corner(out,rgb,grid_weight(mode,y),Q6_V_vand_VV(active,corner_gate(mode,cost,q)));
}
// T=0 shares the two-grid cache with the fixed phases. Its runtime
// phase comes from the output slot, also for both offset half-strips.
template<int T,bool X,bool Y,bool Corner,bool Repair,bool Fast>
__attribute__((noinline)) inline void paint_corner(const Job& j,int x,int start,int stop,PhaseSource m,
                                             Interior alt,bool dual,const V* left,const V* right,
                                             int mask,V* dst,int k){
    const int t=T?T:j.schedule.part[k];
    // Carry the minimum change over exactly the interpolation footprint.
    // Reuse the previous horizontal row and its change when Y is active.
    auto fetch=[&](const uint8_t* p,const uint8_t* q,int at,V& delta){
        if constexpr(!Repair)return interpolate<T,X>(p+at,m.fx);
        V l=load(p+at);
        delta=sad(l,load(q+at));
        if constexpr(X){
            V r=load(p+at+4);
            delta=Q6_Vw_vmin_VwVw(delta,sad(r,load(q+at+4)));
            return subpixel<T>(l,r,m.fx);
        }
        return l;
    };
    V u{},v{},du{},dv{};
    if constexpr(Y){
        u=fetch(j.a,j.b,start*pitch+m.a,du);
        v=fetch(j.b,j.a,start*pitch+m.b,dv);
    }
    V active[2]{};
    if constexpr(!Corner){
        active[0]=active_halves(mask);
        active[1]=active_halves(mask>>2);
    }
    for(int y=start;y<stop;y++){
        int at=y*pitch+x*4;
        V da{},db{};
        V c=fetch(j.a,j.b,(y+Y)*pitch+m.a,da);
        V d=fetch(j.b,j.a,(y+Y)*pitch+m.b,db);
        if constexpr(Y){
            V l=c,r=d;
            c=subpixel<T>(u,l,m.fy);
            d=subpixel<T>(v,r,m.fy);
            u=l;v=r;
            if constexpr(Repair){
                l=da;r=db;
                da=Q6_Vw_vmin_VwVw(du,l);
                db=Q6_Vw_vmin_VwVw(dv,r);
                du=l;dv=r;
            }
        }
        V cost=sad(c,d),out=grid_time(c,d,t,(X||Y) && (Fast || j.mode>=38));
        if constexpr(Repair)out=unobstructed(c,d,da,db,cost,out);
        int yy=y-start;
        if constexpr(Corner){
            dst[yy]=out;
            dst[yy+32]=cost;
        }else{
            if(!Fast && dual){
                V q;
                V rgb=alt.predict(j,y,t,q);
                out=pick(out,rgb,cost,q);
            }
            V a=*reinterpret_cast<const V*>(j.a+at);
            V b=*reinterpret_cast<const V*>(j.b+at);
            V still=lerp(a,b,t),diff=sad(a,b);
            out=protect_center(out,still,diff,cost);
            if(Fast || mask)out=with_corner(j.mode,out,still,diff,cost,left,right,yy,active[yy/16]);
            *reinterpret_cast<V*>(j.output(k)+at)=!Fast && m.limited?bracket(out,a,b):out;
        }
    }
}
template<int T,bool Corner,bool Repair,bool Fast=false>
inline void dispatch_rows(const Job& j,int x,int start,int stop,PhaseSource m,
                          Interior alt,bool dual,const V* left,const V* right,
                          int mask,V* dst,int k){
    if(m.fy){
        if(m.fx)paint_corner<T,true,true,Corner,Repair,Fast>(j,x,start,stop,m,alt,dual,left,right,mask,dst,k);
        else paint_corner<T,false,true,Corner,Repair,Fast>(j,x,start,stop,m,alt,dual,left,right,mask,dst,k);
    }else{
        if(m.fx)paint_corner<T,true,false,Corner,Repair,Fast>(j,x,start,stop,m,alt,dual,left,right,mask,dst,k);
        else paint_corner<T,false,false,Corner,Repair,Fast>(j,x,start,stop,m,alt,dual,left,right,mask,dst,k);
    }
}
template<int T,bool Repair>
__attribute__((noinline)) inline void offset_rows(const Job& j,int x,int start,int end,Sample s,V* dst,int k){
    const int t=T?T:j.schedule.part[k];
    PhaseSource m;
    if(unsigned(x)>W-32 || !m.bind(s,start,end)){
        for(int y=start;y<end;y++){
            V q;
            V p=trajectory<Repair>(j,s,y,t,q);
            dst[y-start]=p;
            dst[y-start+32]=q;
        }
        return;
    }
    if(s.ax==x && s.bx==x && !s.ay && !s.by && !s.fx && !s.fy){
        for(int y=start;y<end;y++){
            int at=y*pitch+4*x;
            V a=load(j.a+at),b=load(j.b+at);
            dst[y-start]=lerp(a,b,t);
            dst[y-start+32]=sad(a,b);
        }
        return;
    }
    dispatch_rows<T,true,Repair>(j,x,start,end,m,{},false,nullptr,nullptr,0,dst,k);
}
template<int T,bool Repair>
inline bool interior_cache(const Job& j,int x,int y0,int y1,Sample main,Sample second,const Plan& p,
                          const Sample* side,int mask,int k,EdgeCache& cache){
    const int t=T?T:j.schedule.part[k];
    PhaseSource m;
    Interior alt{};
    if(!m.bind(main,y0,y1) || (p.dual && !alt.bind(second,y0,y1)))return false;
    m.limited=p.bracket;
    int idx=(x/32)&1;
    for(int h=0;h<2;h++){
        int start=y0+h*16,stop=low(start+16,y1);
        if(start>=stop)break;
        const int bits=(mask>>(h*2))&3;
        const int key=x+(Repair?W:0);
        for(int v=0;v<2;v++){
            V* dst=cache.pixels[idx^v]+16*h;
            if(bits&(1<<v)){
                if(v || cache.valid[h]!=key){
                    auto s=side[2*h+v];
                    int offset=v?16:-16;
                    s.ax+=offset;s.bx+=offset;
                    offset_rows<T,Repair>(j,x+offset,start,stop,s,dst,k);
                }
            }else if(mask){
                // Keep all vector loads defined even on masked-out lanes.
                for(int i=0;i<stop-start;i++)dst[i]=dst[i+32]=Q6_V_vzero();
            }
        }
        cache.valid[h]=(bits&2)?key+32:-2;
    }
    if(!p.dual && !p.main.x && !p.main.y){
        // The main prediction and stationary samples coincide. Its
        // disagreement still gates the shifted grid's contribution.
        for(int h=0;h<2;h++){
            const int bits=(mask>>(h*2))&3;
            V use=active_halves(bits);
            for(int y=y0+16*h;y<low(y0+16*(h+1),y1);y++){
                int at=y*pitch+x*4;
                V a=*reinterpret_cast<const V*>(j.a+at),b=*reinterpret_cast<const V*>(j.b+at);
                V out=lerp(a,b,t);
                if(bits){
                    V diff=sad(a,b);
                    out=with_corner(j.mode,out,out,diff,diff,cache.pixels[idx],cache.pixels[idx^1],y-y0,use);
                    if(p.bracket)out=bracket(out,a,b);
                }
                *reinterpret_cast<V*>(j.output(k)+at)=out;
            }
        }
    }else if(!Repair && !p.dual && !p.bracket && mask && j.mode>=38){
        // The most common moving-tile case has two grid predictions
        // and no layer or range constraint. Keep those branches out of
        // the per-row interpolation loop.
        dispatch_rows<T,false,false,true>(j,x,y0,y1,m,{},false,cache.pixels[idx],cache.pixels[idx^1],mask,nullptr,k);
    }else dispatch_rows<T,false,Repair>(j,x,y0,y1,m,alt,p.dual,cache.pixels[idx],cache.pixels[idx^1],mask,nullptr,k);
    return true;
}
template<bool Repair>
inline bool interior_corner(const Job& j,int x,int y0,int y1,Sample main,Sample second,const Plan& p,
                            const Sample* side,int mask,int k,int t,EdgeCache& cache){
    auto run=[&](auto tag){
        return interior_cache<decltype(tag)::value,Repair>(j,x,y0,y1,main,second,p,side,mask,k,cache);
    };
    switch(t){
    case 1:return run(std::integral_constant<int,1>{});
    case 2:return run(std::integral_constant<int,2>{});
    case 3:return run(std::integral_constant<int,3>{});
    case 4:return run(std::integral_constant<int,4>{});
    case 5:return run(std::integral_constant<int,5>{});
    default:return run(std::integral_constant<int,0>{});
    }
}
#else
struct EdgeCache {};
#endif

template<bool Smooth,bool Repair=false>
inline void seam(const Job& j,int x,int y0,int y1,const Plan& p,
                 const Move* other,int mask,int k,int t,[[maybe_unused]] EdgeCache& cache){
    Sample main=location<true>(x,t,p.main),second=location<false>(x,t,p.second);
    Sample side[4]{};
    for(int d=0;d<4;d++)if(mask&(1<<d))side[d]=location<Smooth>(x,t,other[d]);
#ifdef __hexagon__
    if(interior_corner<Repair>(j,x,y0,y1,main,second,p,side,mask,k,t,cache))return;
#endif
    for(int y=y0;y<y1;y++){
        int at=y*pitch+4*x;
        int dy=y-y0,h=dy>=16?2:0;
        auto dst=j.output(k)+at;
#ifdef __hexagon__
        V a=*reinterpret_cast<const V*>(j.a+at);
        V b=*reinterpret_cast<const V*>(j.b+at);
        V d=sad(a,b),s=lerp(a,b,t),cost;
        V m=trajectory<Repair>(j,main,y,t,cost);
        if(p.dual){
            V q;
            V alt=predict<false>(j,second,y,t,q);
            m=pick(m,alt,cost,q);
        }
        m=protect_center(m,s,d,cost);
        if(mask&(3<<h)){
            auto candidate=[&](int i,V& q){
                if(!(mask&(1<<i))){q=cost;return m;}
                V alt=trajectory<Repair>(j,side[i],y,t,q);
                return protect_center(alt,s,d,q);
            };
            V lq,rq;
            auto left=candidate(h,lq),right=candidate(h+1,rq);
            auto first=Q6_Q_vsetq_R(64);
            V q=Q6_V_vmux_QVV(first,lq,rq);
            m=mix_corner(m,Q6_V_vmux_QVV(first,left,right),grid_weight(j.mode,dy),
                         corner_gate(j.mode,cost,q));
        }
        *reinterpret_cast<V*>(dst)=p.bracket?bracket(m,a,b):m;
#else
        Pixels one,two,adjacent[2];
        trajectory<Repair>(j,main,y,t,one);
        if(p.dual)predict(j,second,y,t,two);
        for(int z=0;z<2;z++)if(mask&(1<<(h+z)))trajectory<Repair>(j,side[h+z],y,t,adjacent[z]);
        for(int i=0;i<32;i++){
            int off=at+4*i,d=0;
            for(int c=0;c<4;c++)d+=diff(j.a[off+c],j.b[off+c]);
            bool use=p.dual && (one.cost[i]>two.cost[i]+24 || one.supported(i)>two.supported(i)+20);
            auto& own=use?two:one;
            int r=own.cost[i],z=i>=16;
            int v=0;
            if((mask&(1<<(h+z))) && (r || (j.mode>=45 && !adjacent[z].cost[i])))
                v=j.mode>=41?steady_weight(i,dy):16*corner_weight(i,dy);
            for(int c=0;c<4;c++){
                int s=lerp(j.a[off+c],j.b[off+c],t);
                int a=protect_center(own.rgba[i][c],s,d,r);
                if(v){
                    int b=protect_center(adjacent[z].rgba[i][c],s,d,adjacent[z].cost[i]);
                    a=((64-v)*a+v*b+32)/64;
                }
                if(p.bracket)a=bracket(a,j.a[off+c],j.b[off+c]);
                dst[4*i+c]=uint8_t(a);
            }
        }
#endif
    }
}
// Two horizontal background speeds can win a large neighborhood even
// when a smaller object has strong vertical motion. A local estimate can
// also follow a verified pan that was outvoted by two repeated patterns.
// The staggered samples overlap the center on opposite sides. Require
// independent support before replacing a pair of horizontal candidates.
inline bool supported_center(const Job& j,const Plans& plans,int x,int y,int pan){
    auto& p=plans.p[y][x];
    auto& m=plans.middle;
    if(!pan || p.main.y || p.second.y || m.screened[y][x])return false;
    Move v=m.adjusted[y][x];
    if(v.y){
        if(diff(v.y,0)<4 || distance(j.s->fine[y][x],v)>3)return false;
    }else if(diff(v.x,pan)>1)return false;
    int d=low(distance(v,p.main),distance(v,p.second));
    if(d<2 || d>64)return false;
    int agree=0;
    for(int q=0;q<4;q++)
        agree+=distance(m.corner[y+q/2][x+q%2],v)<=2;
    return agree>=2;
}
template<int Count>
inline void stagger(Job& j,const Plans& plans,int task,unsigned skip=0,unsigned alternate=0,int pan=0){
    int row=task/(nx/group),i0=(task%(nx/group))*group;
    int y0=row*32-j.first_row,y1=low(H-j.first_row,y0+32);
    // Private to this task. There is no dependency between workers.
    // Both masks skip synthesis here. The projected tiles still
    // receive the fixed overlay pass below.
    EdgeCache cache[Count];
    for(int i=i0;i<i0+group;i++){
        if((skip|alternate)&(1u<<(i-i0)))continue;
        const auto& old=plans.p[row][i];
        Plan center;
        const Plan* pick=&old;
        if(pan && old.layers && supported_center(j,plans,i,row,pan)){
            center={plans.middle.adjusted[row][i],{},false,false,false};
            pick=&center;
        }
        const auto& p=*pick;
        if(p.layers){
            render_tile<Count,true,true>(j,i,y0,y1,p);
            continue;
        }
        Move other[4];
        int mask=0;
        for(int q=0;q<4;q++){
            other[q]=plans.middle.corner[row+q/2][i+q%2];
            if(distance(other[q],p.main))mask|=1<<q;
        }
        if(!mask && !p.dual && !p.main.x && !p.main.y){
            stationary<Count>(j,i*32,y0,y1);
            continue;
        }
        bool repair=j.mode>=40?stroke_near(*j.s,i,row):
            j.mode==39 && stationary_edge(j,i*32,y0,y1);
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            if(repair)seam<true,true>(j,i*32,y0,y1,p,other,mask,k,t,cache[k]);
            else if(j.mode==33)seam<false>(j,i*32,y0,y1,p,other,mask,k,t,cache[k]);
            else seam<true>(j,i*32,y0,y1,p,other,mask,k,t,cache[k]);
        }
    }
    if(j.mode>=46)fixed::restore<Count>(j,plans.middle.panels[row][i0/Midpoints::width],i0,y0,skip);
}
} // namespace zr::adaptive
