// A second 32x32 grid offset by (16,16) bridges both axes of the
// original motion field. Do not exchange candidates across known layers.
#pragma once
#include <type_traits>
#include "overlap.h"
#include "midpoint.h"
#include "occlusion.h"
#include "substep.h"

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

// A motion estimate at a tile center has two neighboring estimates
// from the staggered grid. At a seam, trust the grid that crosses it.
// Taper over two pixels. At a crossing the two grids have equal weight.
constexpr int seam_weight(int x,int y){
    int dx=x<16?x:31-x,dy=y<16?y:31-y;
    int a=dx<dy?dx:dy,b=15-(dx>dy?dx:dy);
    int d=a<b?a:b;
    int step=d==0?20:d==1?4:0;
    return 32+(a<b?step:a>b?-step:0);
}
// Shift just four parts in 64 toward a much better match. The
// absolute ceiling keeps two poor matches on the spatial blend.
// Apply the exact-match gate separately, including tied exact hits.
constexpr int paired_weight(int x,int y,int cost,int q){
    int bias=(q<16 && cost>2*q+8)-(cost<16 && q>2*cost+8);
    return seam_weight(x,y)+4*bias;
}

#ifdef __hexagon__
struct alignas(128) Weights {
    int lane[16][32]{};
    constexpr Weights(int (*weight)(int,int)){
        for(int y=0;y<16;y++)for(int x=0;x<32;x++)
            lane[y][x]=weight(x,y)*0x01010101;
    }
    V get(int y) const {return *reinterpret_cast<const V*>(lane[y<16?y:31-y]);}
};
inline constexpr Weights weights{[](int x,int y){return 16*corner_weight(x,y);}};
inline constexpr Weights steady{steady_weight},taper{seam_weight};
inline V grid_weight(int mode,int y,bool adapt,V cost,V q){
    if(!adapt)return (mode>=41?steady:weights).get(y);
    auto prefer=[](V good,V other){
        V limit=add(add(good,good),Q6_V_vsplat_R(8));
        return Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(16),good),
                           Q6_Q_vcmp_gt_VwVw(other,limit));
    };
    V up=Q6_V_vsplat_R(0x04040404),down=Q6_V_vsplat_R(-0x04040404);
    V shift=Q6_V_vmux_QVV(prefer(q,cost),up,Q6_V_vmux_QVV(prefer(cost,q),down,Q6_V_vzero()));
    // Every byte stays between 8 and 56, with no cross-byte carry.
    return add(taper.get(y),shift);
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
// Bind interpolation offsets once per strip. Switch to clamped
// sampling when a trajectory reaches outside the picture.
struct PhaseSource {
    int a,b,fx,fy;
    bool limited,adapt=false;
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
inline V with_corner(int mode,V out,V still,V diff,V cost,const V* left,const V* right,int y,V active,bool adapt){
    V rgb=Q6_V_valign_VVR(right[y],left[y],64);
    V q=Q6_V_valign_VVR(right[y+32],left[y+32],64);
    rgb=protect_center(rgb,still,diff,q);
    return mix_corner(out,rgb,grid_weight(mode,y,adapt,cost,q),Q6_V_vand_VV(active,corner_gate(mode,cost,q)));
}
// T=0 shares the two-grid cache with the fixed phases. Its runtime
// phase comes from the output slot, also for both offset half-strips.
template<int T,bool X,bool Y,bool Corner,bool Repair,bool Fast>
__attribute__((noinline)) inline void paint_corner(const Job& j,int x,int start,int stop,PhaseSource m,
                                             Interior alt,bool dual,const V* left,const V* right,
                                             int mask,V* dst,int k){
    const int t=T?T:j.schedule.part[k];
    const uint8_t* first=j.a;
    const uint8_t* second=j.b;
    uint8_t* target=Corner?nullptr:j.output(k);
    const int mode=j.mode;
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
        u=fetch(first,second,start*pitch+m.a,du);
        v=fetch(second,first,start*pitch+m.b,dv);
    }
    V active[2]{};
    if constexpr(!Corner){
        active[0]=active_halves(mask);
        active[1]=active_halves(mask>>2);
    }
    for(int y=start;y<stop;y++){
        int at=y*pitch+x*4;
        V da{},db{};
        V c=fetch(first,second,(y+Y)*pitch+m.a,da);
        V d=fetch(second,first,(y+Y)*pitch+m.b,db);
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
        V cost=sad(c,d),out=grid_time(c,d,t,(X||Y) && (Fast || mode>=38));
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
            V a=*reinterpret_cast<const V*>(first+at);
            V b=*reinterpret_cast<const V*>(second+at);
            V still=lerp(a,b,t),diff=sad(a,b);
            out=protect_center(out,still,diff,cost);
            if(Fast || mask)out=with_corner(mode,out,still,diff,cost,left,right,yy,active[unsigned(yy)/16],m.adapt);
            *reinterpret_cast<V*>(target+at)=!Fast && m.limited?bracket(out,a,b):out;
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
// Near a picture boundary a fractional vertical step still has one
// entire sampled row in common with the next step. Carry that row and
// the minimum change across its horizontal footprint on each side.
template<bool Repair>
struct ClampedRows {
    struct Row { V color,change; };
    const Job& j;
    Sample s;
    Row a,b;
    Row horizontal(const uint8_t* p,const uint8_t* q,int x,int y)const{
        V l=strip(p,x,y),d=Q6_V_vzero();
        if constexpr(Repair)d=sad(l,strip(q,x,y));
        if(s.fx){
            V r=strip(p,x+1,y);
            if constexpr(Repair)d=Q6_Vw_vmin_VwVw(d,sad(r,strip(q,x+1,y)));
            l=lerp(l,r,s.fx);
        }
        return {l,d};
    }
    ClampedRows(const Job& j,Sample s,int y):j(j),s(s){
        if(s.fy){
            a=horizontal(j.a,j.b,s.ax,y+s.ay);
            b=horizontal(j.b,j.a,s.bx,y+s.by);
        }
    }
    Row next(const uint8_t* p,const uint8_t* q,int x,int y,Row& previous){
        Row r=horizontal(p,q,x,y+(s.fy!=0));
        if(!s.fy)return r;
        Row top=previous;
        previous=r;
        r.color=lerp(top.color,r.color,s.fy);
        if constexpr(Repair)r.change=Q6_Vw_vmin_VwVw(top.change,r.change);
        return r;
    }
    V predict(int y,int t,V& cost){
        auto c=next(j.a,j.b,s.ax,y+s.ay,a);
        auto d=next(j.b,j.a,s.bx,y+s.by,b);
        cost=sad(c.color,d.color);
        V out=grid_time(c.color,d.color,t,(Repair || j.mode>=38) && (s.fx||s.fy));
        if constexpr(Repair){
            // Coincident endpoints have equal change, so neither
            // endpoint can qualify as the sole clean donor.
            out=unobstructed(c.color,d.color,c.change,d.change,cost,out);
        }
        return out;
    }
};

template<bool Repair>
__attribute__((noinline)) inline void clamped_offset(const Job& j,int start,int end,Sample s,V* dst,int t){
    ClampedRows<Repair> rows(j,s,start);
    for(int y=start;y<end;y++){
        V q;
        dst[y-start]=rows.predict(y,t,q);
        dst[y-start+32]=q;
    }
}

template<bool Repair>
__attribute__((noinline)) inline void clamped_tile(const Job& j,int x,int y0,int y1,Sample main,Sample second,
                                   const Plan& p,int mask,int k,int t,const V* left,const V* right,bool adapt){
    ClampedRows<Repair> rows(j,main,y0);
    V active[]={active_halves(mask),active_halves(mask>>2)};
    for(int y=y0;y<y1;y++){
        V cost;
        V out=rows.predict(y,t,cost);
        if(p.dual){
            V q;
            V alt=predict<false>(j,second,y,t,q);
            out=pick(out,alt,cost,q);
        }
        int at=y*pitch+x*4,h=(y-y0)/16;
        V a=*reinterpret_cast<const V*>(j.a+at);
        V b=*reinterpret_cast<const V*>(j.b+at);
        V still=lerp(a,b,t),diff=sad(a,b);
        out=protect_center(out,still,diff,cost);
        if(mask&(3<<(2*h)))out=with_corner(j.mode,out,still,diff,cost,left,right,y-y0,active[h],adapt);
        *reinterpret_cast<V*>(j.output(k)+at)=p.bracket?bracket(out,a,b):out;
    }
}
template<int T,bool Repair>
__attribute__((noinline)) inline void offset_rows(const Job& j,int x,int start,int end,Sample s,V* dst,int k){
    const int t=T?T:j.schedule.part[k];
    PhaseSource m;
    if(unsigned(x)>W-32 || !m.bind(s,start,end)){
        clamped_offset<Repair>(j,start,end,s,dst,t);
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
inline void corner_rows(const Job& j,int x,int y0,int y1,Sample main,Sample second,const Plan& p,
                          const Sample* side,int mask,int k,EdgeCache& cache,bool adapt){
    const int t=T?T:j.schedule.part[k];
    PhaseSource m;
    Interior alt{};
    bool outside=!m.bind(main,y0,y1) || (p.dual && !alt.bind(second,y0,y1));
    m.limited=p.bracket;
    m.adapt=adapt;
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
    if(outside){
        clamped_tile<Repair>(j,x,y0,y1,main,second,p,mask,k,t,cache.pixels[idx],cache.pixels[idx^1],adapt);
    }else if(!p.dual && !p.main.x && !p.main.y){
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
                    out=with_corner(j.mode,out,out,diff,diff,cache.pixels[idx],cache.pixels[idx^1],y-y0,use,adapt);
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
}
template<bool Repair>
inline void draw_corner(const Job& j,int x,int y0,int y1,Sample main,Sample second,const Plan& p,
                            const Sample* side,int mask,int k,int t,EdgeCache& cache,bool adapt){
    auto run=[&](auto tag){
        corner_rows<decltype(tag)::value,Repair>(j,x,y0,y1,main,second,p,side,mask,k,cache,adapt);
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
                 const Move* other,int mask,int k,int t,[[maybe_unused]] EdgeCache& cache,bool local=false){
    bool adapt=local && !p.bracket;
    Sample main=location<true>(x,t,p.main),second=location<false>(x,t,p.second);
    Sample side[4]{};
    for(int d=0;d<4;d++)if(mask&(1<<d))side[d]=location<Smooth>(x,t,other[d]);
#ifdef __hexagon__
    draw_corner<Repair>(j,x,y0,y1,main,second,p,side,mask,k,t,cache,adapt);
#else
    for(int y=y0;y<y1;y++){
        int at=y*pitch+4*x;
        int dy=y-y0,h=dy>=16?2:0;
        auto dst=j.output(k)+at;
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
                v=adapt?paired_weight(i,dy,r,adjacent[z].cost[i]):
                  j.mode>=41?steady_weight(i,dy):16*corner_weight(i,dy);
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
    }
#endif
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
// Fade the border of a two-layer prediction toward the neighboring
// trajectory evaluated here, using only the real pair. The original
// center owns every store, including at task and band boundaries.
struct Junction {
    static constexpr int reach=8,limit=24;
    static constexpr uint8_t fade[reach]={31,29,25,19,13,7,3,1};
#ifdef __hexagon__
    struct alignas(128) Strips {
        int a[2][32]{};
        constexpr Strips(){
            for(int k=0;k<reach;k++)a[0][k]=a[1][31-k]=fade[k]*0x01010101;
        }
        V at(int dir)const{return *reinterpret_cast<const V*>(a[dir]);}
    };
#endif
    static void run(const Job& j,int x,int y0,int y1,const Plan& side,int d,int count){
        int top=y0+(d==3?32-reach:0);
        int bottom=d==2?low(y0+reach,y1):y1;
        if(top>=bottom)return;
        for(int k=0;k<count;k++){
            int t=phase(j,count,k);
            auto u=location<true>(x,t,side.main);
            auto v=alternate_tap(j,x,t,side.second);
            for(int y=top;y<bottom;y++){
                int at=y*pitch+4*x;
                auto dest=j.output(k)+at;
#ifdef __hexagon__
                static constexpr Strips weights{};
                V a=load(j.a+at),b=load(j.b+at);
                V cost=sad(a,b),e;
                V result=predict<true>(j,u,y,t,e);
                if(side.dual){
                    V z;
                    V alt=predict<true>(j,v,y,t,z);
                    result=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(e,z),alt,result);
                    e=Q6_Vw_vmin_VwVw(e,z);
                }
                // Only borrow when the two real taps agree closely.
                auto reject=Q6_Q_vcmp_gt_VwVw(e,Q6_V_vsplat_R(limit));
                reject=Q6_Q_or_QQ(reject,Q6_Q_vcmp_gt_VwVw(e,cost));
                V q=d<2?weights.at(d):Q6_V_vsplat_R(fade[d==2?y-y0:31-y+y0]*0x01010101);
                auto dst=reinterpret_cast<V*>(dest);
                *dst=mix_corner(*dst,result,q,Q6_V_vmux_QVV(reject,Q6_V_vzero(),cost));
#else
                Pixels a,b;
                predict(j,u,y,t,a);
                if(side.dual)predict(j,v,y,t,b);
                for(int l=(d==1?32-reach:0);l<(d==0?reach:32);l++){
                    int off=at+4*l;
                    bool other=side.dual && b.cost[l]<a.cost[l];
                    const auto& s=other?b:a;
                    int e=s.cost[l];
                    int cost=0;
                    for(int c=0;c<4;c++)cost+=diff(j.a[off+c],j.b[off+c]);
                    if(e>limit || !cost || e>cost)continue;
                    int w=fade[d==0?l:d==1?31-l:d==2?y-y0:31-y+y0];
                    for(int c=0;c<4;c++){
                        int alt=s.rgba[l][c];
                        uint8_t& p=dest[4*l+c];
                        p=uint8_t(((64-w)*p+w*alt+32)>>6);
                    }
                }
#endif
            }
        }
    }
#ifdef __hexagon__
    template<bool X,bool Y,bool Dual>
    static inline void interior(const Job& j,int x,int y0,int top,int bottom,int k,int t,
                                Sample s,Alternate other,int d){
        static constexpr Strips weights{};
        V w=d<2?weights.at(d):Q6_V_vzero();
        const int aa=s.ay*pitch+s.ax*4,bb=s.by*pitch+s.bx*4;
        V u{},v{};
        if constexpr(Y){
            u=horizontal<X>(j.a+(top*pitch+aa),s.fx);
            v=horizontal<X>(j.b+(top*pitch+bb),s.fx);
        }
        for(int y=top;y<bottom;y++){
            V l=horizontal<X>(j.a+((y+Y)*pitch+aa),s.fx);
            V r=horizontal<X>(j.b+((y+Y)*pitch+bb),s.fx);
            if constexpr(Y){
                V q=l,f=r;l=lerp(u,q,s.fy);r=lerp(v,f,s.fy);u=q;v=f;
            }
            V e=sad(l,r);
            if constexpr(Dual){
                V ll=other.read(j.a+(y*pitch+other.a)),rr=other.read(j.b+(y*pitch+other.b));
                V z=sad(ll,rr);
                auto take=Q6_Q_vcmp_gt_VwVw(e,z);
                l=Q6_V_vmux_QVV(take,ll,l);
                r=Q6_V_vmux_QVV(take,rr,r);
                e=Q6_Vw_vmin_VwVw(e,z);
            }
            V result=lerp(l,r,t);
            int at=y*pitch+4*x;
            V a=*reinterpret_cast<const V*>(j.a+at),b=*reinterpret_cast<const V*>(j.b+at);
            V cost=sad(a,b);
            auto reject=Q6_Q_or_QQ(Q6_Q_vcmp_gt_VwVw(e,Q6_V_vsplat_R(limit)),Q6_Q_vcmp_gt_VwVw(e,cost));
            V wt=d<2?w:Q6_V_vsplat_R(fade[d==2?y-y0:31-y+y0]*0x01010101);
            auto dst=reinterpret_cast<V*>(j.output(k)+at);
            *dst=mix_corner(*dst,result,wt,Q6_V_vmux_QVV(reject,Q6_V_vzero(),cost));
        }
    }
    template<bool Dual>
    static bool inside_all(const Job& j,int x,int y0,int y1,const Plan& p,int d,int count){
        int top=y0+(d==3?32-reach:0);
        int bottom=d==2?low(y0+reach,y1):y1;
        if(top>=bottom)return true;
        Sample s[outputs];Alternate q[outputs]{};
        for(int k=0;k<count;k++){
            int t=phase(j,count,k);
            s[k]=location<true>(x,t,p.main);
            if(!inside(s[k],top,bottom))return false;
            if constexpr(Dual)if(!q[k].bind(alternate_tap(j,x,t,p.second),top,bottom))return false;
        }
        for(int k=0;k<count;k++){
            int t=phase(j,count,k);
            auto a=s[k];auto b=q[k];
            if(a.fy){
                if(a.fx)interior<true,true,Dual>(j,x,y0,top,bottom,k,t,a,b,d);
                else interior<false,true,Dual>(j,x,y0,top,bottom,k,t,a,b,d);
            }else{
                if(a.fx)interior<true,false,Dual>(j,x,y0,top,bottom,k,t,a,b,d);
                else interior<false,false,Dual>(j,x,y0,top,bottom,k,t,a,b,d);
            }
        }
        return true;
    }
#endif
    static void apply(const Job& j,const Plan& p,const Plans& plans,int x,int y,int y0,int y1,int count){
        for(int d=0;d<4;d++){
            int xx=x+(d==1)-(d==0),yy=y+(d==3)-(d==2);
            if(unsigned(xx)>=nx || unsigned(yy)>=ny)continue;
            const auto& q=plans.p[yy][xx];
            if(distance(p.main,q.main)<=2)continue;
#ifdef __hexagon__
            if(q.dual?inside_all<true>(j,x*32,y0,y1,q,d,count):inside_all<false>(j,x*32,y0,y1,q,d,count))continue;
#endif
            run(j,x*32,y0,y1,q,d,count);
        }
    }
};

// Two real motions can also match different copies of a repeated
// pattern. Compare 128 native pixel pairs on each trajectory once per
// tile, across all output phases. This only settles a double match.
inline bool supported_layer(const Job& j,int i,int row,const Plan& p){
    auto a=middle_taps(j,32*i,32*row,p.main);
    auto b=middle_taps(j,32*i,32*row,p.second);
#ifdef __hexagon__
    V delta=Q6_Vw_vsub_VwVw(b,a);
    for(int d=64;d>=4;d/=2)delta=add(delta,Q6_V_vror_VR(delta,d));
    return int(Q6_R_vextract_VR(delta,0))>128*4;
#else
    return b-a>128*4;
#endif
}

// Four staggered matches see independent neighborhoods. In the weak
// single-surface fallback the componentwise five-tile median can jump
// to another layer or invent a displacement between two surfaces.
// Only repair a large discrepancy. The four corners must agree, and
// the center must independently reject the old, local and still paths.
inline bool supported_corners(const Job& j,const Plans& plans,int i,int row,Move& candidate){
    const auto& p=plans.p[row][i];
    if(p.main.cost || p.dual || p.layers || p.bracket || plans.middle.screened[row][i])return false;
    const auto& corner=plans.middle.corner;
    Move a=corner[row][i],b=corner[row][i+1],c=corner[row+1][i],d=corner[row+1][i+1];
    auto center=[](int a,int b,int c,int d){
        int lo=low(low(a,b),low(c,d)),hi=high(high(a,b),high(c,d));
        return (a+b+c+d-lo-hi)/2;
    };
    Move v{center(a.x,b.x,c.x,d.x),center(a.y,b.y,c.y,d.y),0};
    int shift=distance(v,p.main);
    if(shift<4 || shift>48 || (!v.x && !v.y))return false;
    int da=distance(a,v),db=distance(b,v),dc=distance(c,v),dd=distance(d,v);
    if(high(high(da,db),high(dc,dd))>4 || (da<=3)+(db<=3)+(dc<=3)+(dd<=3)<3)return false;
    // Clamping can relocate a 32px match onto unrelated detail.
    // All comparisons and all intermediate phases need both donors.
    int room_x=low(32*i,W-32-32*i),room_y=low(32*row,H-32-32*row);
    auto inside=[&](Move m){return diff(m.x,0)<=room_x && diff(m.y,0)<=room_y;};
    if(!inside(v) || !inside(p.main) || !inside(p.second))return false;
    auto local=middle_taps(j,32*i,32*row,v);
    auto prior=middle_taps(j,32*i,32*row,p.main);
    auto still=middle_taps(j,32*i,32*row,{});
    auto other=middle_taps(j,32*i,32*row,p.second);
#ifdef __hexagon__
    alignas(128) int scores[32];
    V zero=Q6_V_vzero();
    reduce(local,prior,still,other,zero,zero,zero,zero,scores);
    int cost=scores[0],old=low(scores[4],scores[8]),second=scores[12];
#else
    int cost=local,old=low(prior,still),second=other;
#endif
    if(2*cost+128*4>=old || cost+128*4>=second)return false;
    candidate=v;
    return true;
}

// A weak second motion can transplant a distant background across fixed
// graphics. Keep the primary, staggered taps and pixel checks when several
// high-contrast edges recur in the original 4x4 luma grid. Never change a
// confirmed layer pair or a bracketed plan.
inline bool recurring_edges(const State& state,const Plan& p,int x,int y){
    if(!p.dual || p.layers || p.bracket || distance(p.main,{})>1 ||
       distance(p.main,p.second)<12)return false;
    int votes=0;
    const auto& a=state.g[0];
    const auto& b=state.g[1];
    for(int j=8*y;j<low(8*y+8,qh-1);j++){
        const auto* l=a.row(j);
        const auto* r=b.row(j);
        const auto* down_l=a.row(j+1);
        const auto* down_r=b.row(j+1);
        for(int i=8*x;i<low(8*x+8,qw-1);i++){
            if(diff(l[i],r[i])>24)continue;
            auto anchor=[&](int v,int w){
                return diff(v,w)<=24 && low(diff(l[i],v),diff(r[i],w))>=96;
            };
            votes+=anchor(l[i+1],r[i+1]);
            votes+=anchor(down_l[i],down_r[i]);
            if(votes>=4)return true;
        }
    }
    return false;
}

template<int Count>
inline void stagger(Job& j,const Plans& plans,int task,unsigned skip=0,unsigned alternate=0,int pan=0,
                    bool local=false,bool refine_midpoint=false,bool check_edges=false){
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
        Move motion;
        if(check_edges && recurring_edges(*j.s,old,i,row)){
            center=old;
            center.dual=false;
            pick=&center;
        }else if(local && j.mode>=70 && supported_corners(j,plans,i,row,motion)){
            center={motion,old.second,false,false,false};
            pick=&center;
        }else if(pan && old.layers && supported_center(j,plans,i,row,pan)){
            center={plans.middle.adjusted[row][i],{},false,false,false};
            pick=&center;
        }
        const auto& p=*pick;
        if(p.layers){
            if(j.mode>=62 && p.dual && !p.prefer_main && (p.main.x || p.main.y) &&
               supported_layer(j,i,row,p)){
                center=p;
                center.prefer_main=true;
                pick=&center;
            }
            render_tile<Count,true,true>(j,i,y0,y1,*pick);
            if(j.mode>=62)Junction::apply(j,p,plans,i,row,y0,y1,Count);
            if constexpr(Count==1){
                if(refine_midpoint)substep::apply(j,plans.middle,old,i,row,y0,y1);
            }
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
        if(!repair && j.mode>=70){
            for(int cy=row*4;cy<low(eh,row*4+4);cy++)
                for(int cx=i*4;cx<i*4+4;cx++)
                    if(j.s->hud_active[cy][cx]){repair=true;break;}
        }
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            if(repair)seam<true,true>(j,i*32,y0,y1,p,other,mask,k,t,cache[k],local);
            else if(j.mode==33)seam<false>(j,i*32,y0,y1,p,other,mask,k,t,cache[k],local);
            else seam<true>(j,i*32,y0,y1,p,other,mask,k,t,cache[k],local);
        }
        if constexpr(Count==1){
            if(refine_midpoint && pick==&old)substep::apply(j,plans.middle,old,i,row,y0,y1);
        }
    }
    if(j.mode>=46)fixed::restore<Count>(j,plans.middle.panels[row][i0/Midpoints::width],i0,y0,skip);
}
} // namespace zr::adaptive
