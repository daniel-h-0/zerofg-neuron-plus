// Synthesize a row of 32 pixels. A second motion is optional per tile.
#pragma once
#include "consensus.h"

namespace zr::adaptive {
struct Sample {
    int ax,ay,bx,by,fx,fy;
};
// Codes 1..3 represent quarters, 4..5 represent thirds. Zero is an
// integer tap for both grids. No phase is approximated by a quarter.
constexpr int phase(int count,int k){
    return count==2 ? 4+k : count==1 ? 2 : 1+k;
}
inline int phase(const Job& j,int count,int k){
    return j.schedule.d ? j.schedule.part[k] : phase(count,k);
}
inline int floor3(int n){return n<0?-((-n+2)/3):n/3;}
inline int third_code(int r){return r?3+r:0;}
inline int floor4(int n) {return n<0?-((-n+3)/4):n/4;}
template<bool Fractional>
inline Sample location(int x,int t,Move v) {
    if(t>5){
        int n=Schedule::numerator(t),d=Schedule::denominator(t);
        int u=-n*v.x,w=-n*v.y;
        if constexpr(Fractional){
            // Floor for negative displacements. Both endpoints have the
            // same subpixel offset because v is an integer displacement.
            int dx=phase_math::floor(u,d),dy=phase_math::floor(w,d);
            return {x+dx,dy,x+dx+v.x,dy+v.y,
                    Schedule::code(u-d*dx,d),Schedule::code(w-d*dy,d)};
        }
        return {x+phase_math::nearest(u,d),phase_math::nearest(w,d),
                x+phase_math::nearest((d-n)*v.x,d),phase_math::nearest((d-n)*v.y,d),0,0};
    }
    if(t>=4){
        int u=-(t-3)*v.x,w=-(t-3)*v.y;
        int dx=Fractional?floor3(u):rnd(u,3),dy=Fractional?floor3(w):rnd(w,3);
        return {x+dx,dy,x+dx+v.x,dy+v.y,
                Fractional?third_code(u-3*dx):0,Fractional?third_code(w-3*dy):0};
    }
    if constexpr(Fractional){
        // Adding a whole motion vector preserves both fractional parts.
        int dx=floor4(-t*v.x),dy=floor4(-t*v.y);
        return {x+dx,dy,x+dx+v.x,dy+v.y,-t*v.x-4*dx,-t*v.y-4*dy};
    }
    return {x-rnd(t*v.x,4),-rnd(t*v.y,4),
            x+rnd((4-t)*v.x,4),rnd((4-t)*v.y,4),0,0};
}

// Nearest sampling is cheap for a secondary layer. At an exact half
// step the two independent roundings point away from each other. For
// example, a one-pixel move at halfway gives (-1,+1). Average the
// tied texels on each end instead, keeping the displacement intact.
// The rule is symmetric on swapping endpoints and reversing motion.
inline Sample alternate_tap(const Job& j,int x,int t,Move v){
    auto s=location<false>(x,t,v);
    if(j.mode<62)return s;
    if(s.bx-s.ax!=v.x){
        s.ax=low(s.ax,s.bx-v.x);
        s.bx=s.ax+v.x;
        s.fx=2;
    }
    if(s.by-s.ay!=v.y){
        s.ay=low(s.ay,s.by-v.y);
        s.by=s.ay+v.y;
        s.fy=2;
    }
    return s;
}

// Repeated patterns can give two equally exact moving trajectories.
// When both are sampled at the same half-pixel position within a texel,
// keep the local majority. A stationary primary still permits an exact
// moving layer, and strictly better matches keep their normal priority.
inline bool prefer_layer(const Plan& p,Sample a,Sample b){
    return p.prefer_main || ((p.main.x || p.main.y) && (b.fx || b.fy) &&
                             a.fx==b.fx && a.fy==b.fy);
}

#ifdef __hexagon__
inline V lerp(V a,V b,int part) {
    if(part>5){
        unsigned w=Schedule::weight(part);
        auto sum=Q6_Wh_vmpa_WubRub(Q6_W_vcombine_VV(b,a),int((256-w+256*w)*0x10001u));
        // The largest channel sum is 65280. Adding 128 cannot carry
        // into the adjacent halfword. Interleave the high bytes.
        V bias=Q6_V_vsplat_R(0x00800080);
        return Q6_Vb_vshuffo_VbVb(add(Q6_V_hi_W(sum),bias),add(Q6_V_lo_W(sum),bias));
    }
    if(part>=4){
        // Sum a pair of bytes into each halfword. 10923/32768 times
        // any possible sum [0,765] differs from division by three by
        // less than .008. Rounding is exact even at the extremes.
        auto q=Q6_Wh_vmpa_WubRub(Q6_W_vcombine_VV(b,a),part==4?0x01020102:0x02010201);
        auto l=Q6_Vh_vmpy_VhRh_s1_rnd_sat(Q6_V_lo_W(q),0x2aab2aab);
        auto h=Q6_Vh_vmpy_VhRh_s1_rnd_sat(Q6_V_hi_W(q),0x2aab2aab);
        return Q6_Vb_vshuffe_VbVb(h,l);
    }
    V mid=mean(a,b);
    return part==2?mid:mean(mid,part==1?a:b);
}
template<bool Fractional>
inline V sample(const uint8_t* p,int x,int y,int fx,int fy) {
    V a=strip(p,x,y);
    if constexpr(Fractional){
        if(fx)a=lerp(a,strip(p,x+1,y),fx);
        if(fy){
            V b=strip(p,x,y+1);
            if(fx)b=lerp(b,strip(p,x+1,y+1),fx);
            a=lerp(a,b,fy);
        }
    }
    return a;
}
inline V support(V v){
    // A 1,2,1 support inside this strip. Do not wrap the last pixel
    // into the first when comparing two candidate residuals.
    V z=Q6_V_vzero();
    return add(add(v,v),add(Q6_V_vlalign_VVR(v,z,4),Q6_V_valign_VVR(z,v,4)));
}
inline V pick(V a,V b,V& residual,V q,bool exact=false,bool prefer_main=false){
    auto near=Q6_Q_vcmp_gt_VwVw(support(residual),add(support(q),Q6_V_vsplat_R(20)));
    auto strong=Q6_Q_vcmp_gt_VwVw(residual,add(q,Q6_V_vsplat_R(24)));
    auto use=Q6_Q_or_QQ(near,strong);
    if(exact){
        // Exact matches outrank a horizontal vote. Only the double
        // match changes when the primary layer has translation support.
        auto zero=Q6_V_vzero();
        auto hit=Q6_Q_vcmp_eq_VwVw(q,zero);
        auto miss=Q6_Q_vcmp_gt_VwVw(residual,zero);
        use=prefer_main?Q6_Q_and_QQ(miss,Q6_Q_or_QQ(hit,use)):
                        Q6_Q_or_QQ(hit,Q6_Q_and_QQ(miss,use));
    }
    residual=Q6_V_vmux_QVV(use,q,residual);
    return Q6_V_vmux_QVV(use,b,a);
}
// Spatial filtering already rounds half sums up. Round the temporal
// averages down on those trajectories to avoid repeatedly rounding up.
// Integer taps and the single-rounding thirds keep their original rule.
inline V grid_time(V a,V b,int t,bool filtered){
    if(!filtered || t>=4)return lerp(a,b,t);
    V mid=Q6_Vub_vavg_VubVub(a,b);
    return t==2?mid:Q6_Vub_vavg_VubVub(mid,t==1?a:b);
}
template<bool Fractional,bool Grid=false>
inline V predict(const Job& j,const Sample& p,int y,int t,V& cost){
    V a=sample<Fractional>(j.a,p.ax,y+p.ay,p.fx,p.fy);
    V b=sample<Fractional>(j.b,p.bx,y+p.by,p.fx,p.fy);
    cost=sad(a,b);
    if constexpr(Grid)return grid_time(a,b,t,j.mode>=38 && (p.fx||p.fy));
    return lerp(a,b,t);
}

// Common case: both real strips (for every time step) fit in the frame.
// Hoist bounds and displacements out of all 32 scanlines. The clamped
// boundary path below is also the reference for this specialization.
struct Interior {
    int a,b;
    bool bind(Sample s,int y0,int y1) {
        a=s.ay*pitch+s.ax*4;
        b=s.by*pitch+s.bx*4;
        return !s.fx && !s.fy && unsigned(s.ax)<=W-32 && unsigned(s.bx)<=W-32 &&
            y0+s.ay>=0 && y1+s.ay<=H && y0+s.by>=0 && y1+s.by<=H;
    }
    V predict(const Job& j,int y,int t,V& cost) const {
        V u=load(j.a+(y*pitch+a)),v=load(j.b+(y*pitch+b));
        cost=sad(u,v);
        return lerp(u,v,t);
    }
};
template<bool X>
inline V horizontal(const uint8_t* src,int part) {
    V v=load(src);
    if constexpr(X)v=lerp(v,load(src+4),part);
    return v;
}
inline bool inside(Sample s,int y0,int y1) {
    return unsigned(s.ax)<=unsigned(W-32-(s.fx!=0)) &&
           unsigned(s.bx)<=unsigned(W-32-(s.fx!=0)) &&
           y0+s.ay>=0 && y1+s.ay+(s.fy!=0)<=H &&
           y0+s.by>=0 && y1+s.by+(s.fy!=0)<=H;
}
// Filter each source scanline just once when a fractional sample
// straddles two rows. One phase at a time keeps the registers live
// across rows without spilling three pairs of candidate predictors.
template<bool X,bool Y,bool Dual>
inline void filtered(const Job& j,int x,int y0,int y1,Sample s,Interior q,int k,int t) {
    const int a=s.ay*pitch+s.ax*4,b=s.by*pitch+s.bx*4;
    V u{},v{};
    if constexpr(Y){
        u=horizontal<X>(j.a+(y0*pitch+a),s.fx);
        v=horizontal<X>(j.b+(y0*pitch+b),s.fx);
    }
    for(int y=y0;y<y1;y++){
        V c=horizontal<X>(j.a+((y+Y)*pitch+a),s.fx);
        V d=horizontal<X>(j.b+((y+Y)*pitch+b),s.fx);
        if constexpr(Y){
            V r=c,w=d;
            c=lerp(u,r,s.fy);
            d=lerp(v,w,s.fy);
            u=r;v=w;
        }
        int at=y*pitch+x*4;
        V m=lerp(c,d,t),cost=sad(c,d);
        if constexpr(Dual){
            V z;
            V other=q.predict(j,y,t,z);
            m=pick(m,other,cost,z);
        }
        V l=*reinterpret_cast<const V*>(j.a+at);
        V r=*reinterpret_cast<const V*>(j.b+at);
        V diff=sad(l,r),stat=lerp(l,r,t);
        auto changed=Q6_Q_vcmp_gt_VwVw(diff,Q6_V_vzero());
        *reinterpret_cast<V*>(j.output(k)+at)=Q6_V_vmux_QVV(changed,protect(m,stat,diff,cost),stat);
    }
}
template<int Count,bool Dual>
inline bool interior_filter(const Job& j,int x,int y0,int y1,const Sample* p,const Sample* other) {
    Interior q[Count]{};
    for(int k=0;k<Count;k++){
        if(!inside(p[k],y0,y1))return false;
        if constexpr(Dual)if(!q[k].bind(other[k],y0,y1))return false;
    }
#pragma clang loop unroll(disable)
    for(int k=0;k<Count;k++){
        int t=phase(j,Count,k);
        auto s=p[k];
        if(s.fy){
            if(s.fx)filtered<true,true,Dual>(j,x,y0,y1,s,q[k],k,t);
            else filtered<false,true,Dual>(j,x,y0,y1,s,q[k],k,t);
        }else{
            if(s.fx)filtered<true,false,Dual>(j,x,y0,y1,s,q[k],k,t);
            else filtered<false,false,Dual>(j,x,y0,y1,s,q[k],k,t);
        }
    }
    return true;
}
template<int Count,bool Dual>
inline bool interior(const Job& j,int x,int y0,int y1,const Sample* l,const Sample* r){
    Interior p[Count],q[Count];
#pragma clang loop unroll(full)
    for(int k=0;k<Count;k++){
        if(!p[k].bind(l[k],y0,y1))return false;
        if constexpr(Dual)if(!q[k].bind(r[k],y0,y1))return false;
    }
    for(int y=y0;y<y1;y++){
        int at=y*pitch+x*4;
        V u=*reinterpret_cast<const V*>(j.a+at);
        V v=*reinterpret_cast<const V*>(j.b+at);
        V d=sad(u,v);
        auto changed=Q6_Q_vcmp_gt_VwVw(d,Q6_V_vzero());
#pragma clang loop unroll(full)
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            V a,b,s=lerp(u,v,t);
            V m=p[k].predict(j,y,t,a);
            if constexpr(Dual){
                V f=q[k].predict(j,y,t,b);
                m=pick(m,f,a,b);
            }
            *reinterpret_cast<V*>(j.output(k)+at)=Q6_V_vmux_QVV(changed,protect(m,s,d,a),s);
        }
    }
    return true;
}
#else
inline int lerp(int a,int b,int part){
    if(part>5){
        int w=Schedule::weight(part);
        return ((256-w)*a+w*b+128)>>8;
    }
    if(part>=4)return part==4?(2*a+b+1)/3:(a+2*b+1)/3;
    int mid=avg(a,b);
    return part==2?mid:avg(mid,part==1?a:b);
}
inline int sample(const uint8_t* p,int x,int y,int fx,int fy,int c) {
    auto row=[&](int k){
        auto a=p+pitch*bound(k,H-1)+c;
        int l=a[4*bound(x,W-1)];
        return fx?lerp(l,a[4*bound(x+1,W-1)],fx):l;
    };
    int a=row(y);
    return fy?lerp(a,row(y+1),fy):a;
}
struct Pixels {
    uint8_t rgba[32][4];
    int cost[32];
    int supported(int k) const {
        return 2*cost[k]+(k?cost[k-1]:0)+(k<31?cost[k+1]:0);
    }
};
inline int grid_time(int a,int b,int t,bool filtered){
    if(!filtered || t>=4)return lerp(a,b,t);
    int mid=(a+b)/2;
    return t==2?mid:(mid+(t==1?a:b))/2;
}
template<bool Grid=false>
inline void predict(const Job& j,const Sample& p,int y,int t,Pixels& out) {
    for(int k=0;k<32;k++){
        int c=0;
        for(int h=0;h<4;h++){
            int a=sample(j.a,p.ax+k,y+p.ay,p.fx,p.fy,h);
            int b=sample(j.b,p.bx+k,y+p.by,p.fx,p.fy,h);
            out.rgba[k][h]=grid_time(a,b,t,Grid && j.mode>=38 && (p.fx||p.fy));
            c+=diff(a,b);
        }
        out.cost[k]=c;
    }
}
#endif

// Cross-check where each sample on the dominant trajectory would have
// gone if it belonged to the other layer. When exactly one of them can be
// tracked that way, the opposite sample may be the only view of the
// background. Both the original and the selected motions can veto this.
#ifdef __hexagon__
inline V visible(V a,V b,V da,V db,V out,V d,V first,V second,V chosen){
    V zero=Q6_V_vzero(),gap=Q6_V_vsplat_R(20);
    auto separated=Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(first,gap),Q6_Q_vcmp_gt_VwVw(second,zero));
    auto unsure=Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(chosen,Q6_V_vsplat_R(4)),Q6_Q_vcmp_gt_VwVw(d,zero));
    auto useB=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(da,zero),Q6_Q_vcmp_gt_VwVw(db,gap));
    auto useA=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(db,zero),Q6_Q_vcmp_gt_VwVw(da,gap));
    V candidate=Q6_V_vmux_QVV(useA,a,Q6_V_vmux_QVV(useB,b,out));
    return Q6_V_vmux_QVV(Q6_Q_and_QQ(separated,unsure),candidate,out);
}
inline V resolve_layer(const Job& j,Sample s,Sample target,int y,Move v,V out,V d,V first,V second,V chosen){
    V a=strip(j.a,s.ax,y+s.ay),b=strip(j.b,s.bx,y+s.by);
    V da=sad(a,strip(j.b,s.ax+v.x,y+s.ay+v.y));
    V db=sad(b,strip(j.a,s.bx-v.x,y+s.by-v.y));
    // The integer taps test whether a surface is visible. They need not
    // be the requested subpixel position of that surface. Use the same
    // spatial filter as the main warp, even when only one real survives.
    if(j.mode>=62 && (target.fx || target.fy)){
        a=sample<true>(j.a,target.ax,y+target.ay,target.fx,target.fy);
        b=sample<true>(j.b,target.bx,y+target.by,target.fx,target.fy);
    }
    return visible(a,b,da,db,out,d,first,second,chosen);
}
// All interior samples for a two-layer tile, including both cross-checks,
// can be addressed as constant offsets. Keep the original clamped path for
// tiles reaching the border. Horizontal filter rows are reused exactly once.
// Unclamped alternate inside both images. Only ties need a filter,
// with the same horizontal-then-vertical rounding as sample<true>.
struct Alternate {
    int a,b,step;
    bool both;
    bool bind(Sample s,int y0,int y1){
        if(!inside(s,y0,y1))return false;
        a=s.ay*pitch+s.ax*4;
        b=s.by*pitch+s.bx*4;
        step=s.fx?4:s.fy?pitch:0;
        both=s.fx && s.fy;
        return true;
    }
    V read(const uint8_t* src)const{
        V v=load(src);
        if(!step)return v;
        v=mean(v,load(src+step));
        if(both)v=mean(v,mean(load(src+pitch),load(src+pitch+4)));
        return v;
    }
    V predict(const Job& j,int y,int t,V& cost)const{
        V u=read(j.a+(y*pitch+a)),v=read(j.b+(y*pitch+b));
        cost=sad(u,v);
        return lerp(u,v,t);
    }
};
struct Checks {
    Interior own;
    Alternate other;
    int to,from;
    bool bind(int x,int t,int y0,int y1,const Plan& p,const Sample* alt){
        auto s=location<false>(x,t,p.main);
        if(!own.bind(s,y0,y1))return false;
        auto v=p.second;
        if(alt && !other.bind(*alt,y0,y1))return false;
        Sample c{s.bx-v.x,s.by-v.y,s.ax+v.x,s.ay+v.y,0,0};
        Interior both;
        if(!both.bind(c,y0,y1))return false;
        to=both.b;
        from=both.a;
        return true;
    }
};
template<bool X,bool Y,bool Dual,bool Direct=false>
__attribute__((noinline)) inline void layer_rows(const Job& j,int x,int y0,int y1,
                                                 Sample s,Checks q,int k,int t,bool prefer_main) {
    const int a=s.ay*pitch+s.ax*4,b=s.by*pitch+s.bx*4;
    V u{},v{};
    if constexpr(Y){
        u=horizontal<X>(j.a+(y0*pitch+a),s.fx);
        v=horizontal<X>(j.b+(y0*pitch+b),s.fx);
    }
    const bool exact=j.mode>=29;
    for(int y=y0;y<y1;y++){
        const int base=y*pitch,at=base+4*x;
        V l=horizontal<X>(j.a+((y+Y)*pitch+a),s.fx);
        V r=horizontal<X>(j.b+((y+Y)*pitch+b),s.fx);
        if constexpr(Y){
            V c=l,d=r;
            l=lerp(u,c,s.fy);
            r=lerp(v,d,s.fy);
            u=c;v=d;
        }
        V left=*reinterpret_cast<const V*>(j.a+at);
        V right=*reinterpret_cast<const V*>(j.b+at);
        V d=sad(left,right),still=lerp(left,right,t);
        V first=sad(l,r),cost=first,m=lerp(l,r,t),second=d;
        if constexpr(Dual){
            V alt;
            if constexpr(Direct){
                V aa=load(j.a+(base+q.other.a)),bb=load(j.b+(base+q.other.b));
                second=sad(aa,bb);
                alt=lerp(aa,bb,t);
            }else alt=q.other.predict(j,y,t,second);
            m=pick(m,alt,cost,second,exact,prefer_main);
        }
        auto changed=Q6_Q_vcmp_gt_VwVw(d,Q6_V_vzero());
        V rgb=Q6_V_vmux_QVV(changed,protect(m,still,d,cost),still);
        V oa=(X||Y)?load(j.a+(base+q.own.a)):l;
        V ob=(X||Y)?load(j.b+(base+q.own.b)):r;
        V da=sad(oa,load(j.b+(base+q.to)));
        V db=sad(ob,load(j.a+(base+q.from)));
        if constexpr(X||Y){
            if(j.mode>=62){oa=l;ob=r;}
        }
        *reinterpret_cast<V*>(j.output(k)+at)=visible(oa,ob,da,db,rgb,d,first,second,cost);
    }
}
// When the primary motion is zero, every phase uses the real pixels
// here. Both visibility probes and the primary support are invariant.
// Keep the moving second prediction separate at each requested time.
template<int Count>
__attribute__((noinline)) inline void fixed_primary(const Job& j,int x,int y0,int y1,const Checks* q){
    V zero=Q6_V_vzero(),gap=Q6_V_vsplat_R(20);
    for(int y=y0;y<y1;y++){
        const int line=y*pitch,at=line+4*x;
        V a=*reinterpret_cast<const V*>(j.a+at),b=*reinterpret_cast<const V*>(j.b+at);
        V d=sad(a,b),nearby=support(d);
        V da=sad(a,load(j.b+(line+q[0].to)));
        V db=sad(b,load(j.a+(line+q[0].from)));
        auto useB=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(da,zero),Q6_Q_vcmp_gt_VwVw(db,gap));
        auto useA=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(db,zero),Q6_Q_vcmp_gt_VwVw(da,gap));
        V save=Q6_V_vmux_QVV(useA,a,b);
        // First cost and stationary cost are both d. Visibility
        // therefore requires d > 20, regardless of the phase.
        auto occluded=Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(d,gap),Q6_Q_or_QQ(useA,useB));
        auto changed=Q6_Q_vcmp_gt_VwVw(d,zero);
#pragma clang loop unroll(full)
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            V s=lerp(a,b,t),error;
            V v=q[k].other.predict(j,y,t,error);
            auto near=Q6_Q_vcmp_gt_VwVw(nearby,add(support(error),gap));
            auto strong=Q6_Q_vcmp_gt_VwVw(d,add(error,Q6_V_vsplat_R(24)));
            auto hit=Q6_Q_vcmp_eq_VwVw(error,zero);
            auto alt=Q6_Q_and_QQ(changed,Q6_Q_or_QQ(hit,Q6_Q_or_QQ(near,strong)));
            V out=Q6_V_vmux_QVV(alt,protect(v,s,d,error),s);
            // With d > 20 an exact alternate always wins. If it won,
            // the visibility rule needs error > 4. If it lost then
            // error > 0 and the chosen cost is already above 20.
            auto allow=Q6_Q_or_QQ(Q6_Q_not_Q(alt),Q6_Q_vcmp_gt_VwVw(error,Q6_V_vsplat_R(4)));
            *reinterpret_cast<V*>(j.output(k)+at)=Q6_V_vmux_QVV(Q6_Q_and_QQ(occluded,allow),save,out);
        }
    }
}
// Stepping the alternate sample is invariant over this run. Dispatch
// once so that an integer offset needs only two loads per row.
template<bool Dual,bool Direct>
inline void layer_phase(const Job& j,int x,int y0,int y1,Sample s,const Checks& q,
                        int k,int t,bool prefer){
    if(s.fy){
        if(s.fx)layer_rows<true,true,Dual,Direct>(j,x,y0,y1,s,q,k,t,prefer);
        else layer_rows<false,true,Dual,Direct>(j,x,y0,y1,s,q,k,t,prefer);
    }else{
        if(s.fx)layer_rows<true,false,Dual,Direct>(j,x,y0,y1,s,q,k,t,prefer);
        else layer_rows<false,false,Dual,Direct>(j,x,y0,y1,s,q,k,t,prefer);
    }
}
template<int Count,bool Dual>
inline bool layers(const Job& j,int x,int y0,int y1,const Sample* primary,const Sample* alt,const Plan& p){
    Checks q[Count]{};
    for(int k=0;k<Count;++k){
        if(!inside(primary[k],y0,y1) || !q[k].bind(x,phase(j,Count,k),y0,y1,p,Dual?alt+k:nullptr))return false;
    }
    if constexpr(Dual && Count>1){
        if(j.mode>=29 && !p.main.x && !p.main.y && !p.prefer_main){
            fixed_primary<Count>(j,x,y0,y1,q);
            return true;
        }
    }
#pragma clang loop unroll(disable)
    for(int k=0;k<Count;++k){
        auto s=primary[k];
        bool prefer=Dual && prefer_layer(p,s,alt[k]);
        int t=phase(j,Count,k);
        if constexpr(Dual){
            if(!q[k].other.step){
                layer_phase<true,true>(j,x,y0,y1,s,q[k],k,t,prefer);
                continue;
            }
        }
        layer_phase<Dual,false>(j,x,y0,y1,s,q[k],k,t,prefer);
    }
    return true;
}
#else
inline const uint8_t* resolve_layer(const Job& j,Sample s,int x,int y,Move v,
                                    int d,int first,int second,int chosen){
    if(!d || first<=20 || !second || chosen<=4)return nullptr;
    auto px=[](const uint8_t* im,int i,int k){return im+bound(k,H-1)*pitch+bound(i,W-1)*4;};
    auto error=[](const uint8_t* a,const uint8_t* b){
        int c=0;
        for(int h=0;h<4;h++)c+=diff(a[h],b[h]);
        return c;
    };
    auto a=px(j.a,s.ax+x,y+s.ay),b=px(j.b,s.bx+x,y+s.by);
    int da=error(a,px(j.b,s.ax+x+v.x,y+s.ay+v.y));
    int db=error(b,px(j.a,s.bx+x-v.x,y+s.by-v.y));
    return !da && db>20 ? b : !db && da>20 ? a : nullptr;
}
#endif

template<int Count,bool Fractional,bool Dual,bool PrimaryOnly=false,bool Visibility=false>
inline void synth(const Job& j,int x,int y0,int y1,const Plan& p) {
    Sample a[Count],b[Count];
    for(int k=0;k<Count;k++){
        int t=phase(j,Count,k);
        a[k]=location<Fractional>(x,t,p.main);
        if constexpr(Dual){
            if constexpr(Visibility)b[k]=alternate_tap(j,x,t,p.second);
            else b[k]=location<Fractional && !PrimaryOnly>(x,t,p.second);
        }
    }
#ifdef __hexagon__
    if constexpr(Visibility){
        if(layers<Count,Dual>(j,x,y0,y1,a,b,p))return;
    }else{
        if(interior<Count,Dual>(j,x,y0,y1,a,b))return;
        if constexpr(Fractional && (!Dual || PrimaryOnly))
            if(interior_filter<Count,Dual>(j,x,y0,y1,a,b))return;
    }
#endif
    for(int y=y0;y<y1;y++){
        int at=y*pitch+x*4;
#ifdef __hexagon__
        V u=*reinterpret_cast<const V*>(j.a+at);
        V w=*reinterpret_cast<const V*>(j.b+at);
        V d=sad(u,w);
        auto changed=Q6_Q_vcmp_gt_VwVw(d,Q6_V_vzero());
#pragma clang loop unroll(full)
#endif
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            auto dest=j.output(k)+at;
#ifdef __hexagon__
            V s=lerp(u,w,t),r,q=d;
            V m=predict<Fractional>(j,a[k],y,t,r);
            V first=r;
            if constexpr(Dual){
                V f=predict<Visibility || (Fractional && !PrimaryOnly)>(j,b[k],y,t,q);
                m=pick(m,f,r,q,Visibility && j.mode>=29,Visibility && prefer_layer(p,a[k],b[k]));
            }
            V out=Q6_V_vmux_QVV(changed,protect(m,s,d,r),s);
            if constexpr(Visibility)
                out=resolve_layer(j,location<false>(x,t,p.main),a[k],y,p.second,out,d,first,q,r);
            *reinterpret_cast<V*>(dest)=out;
#else
            Pixels one,two;
            predict(j,a[k],y,t,one);
            if constexpr(Dual)predict(j,b[k],y,t,two);
            for(int l=0;l<32;l++){
                int d=0;
                int z=at+4*l;
                for(int h=0;h<4;h++)d+=diff(j.a[z+h],j.b[z+h]);
                bool alt=Dual && (one.cost[l]>two.cost[l]+24 ||
                                  one.supported(l)>two.supported(l)+20);
                if constexpr(Dual && Visibility)
                    if(j.mode>=29){
                        bool hit=!two.cost[l],miss=one.cost[l]!=0;
                        alt=prefer_layer(p,a[k],b[k])?miss && (hit || alt):hit || (miss && alt);
                    }
                const auto& v=alt?two:one;
                int r=v.cost[l];
                if constexpr(Visibility){
                    auto probe=location<false>(x,t,p.main);
                    auto keep=resolve_layer(j,probe,l,y,p.second,d,one.cost[l],Dual?two.cost[l]:d,r);
                    if(keep){
                        const auto& target=a[k];
                        if(j.mode>=62 && (target.fx || target.fy)){
                            auto left=j.a+bound(y+probe.ay,H-1)*pitch+bound(probe.ax+l,W-1)*4;
                            bool first=keep==left;
                            int px=(first?target.ax:target.bx)+l,py=y+(first?target.ay:target.by);
                            for(int h=0;h<4;h++)
                                dest[4*l+h]=sample(first?j.a:j.b,px,py,target.fx,target.fy,h);
                        }else memcpy(dest+4*l,keep,4);
                        continue;
                    }
                }
                for(int h=0;h<4;h++){
                    int s=lerp(j.a[z+h],j.b[z+h],t),m=v.rgba[l][h];
                    dest[l*4+h]=(!d || r>2*d+12)?s:r>d+12?avg(s,m):m;
                }
            }
#endif
        }
    }
}

template<int Count>
inline void stationary(const Job& j,int x,int y0,int y1){
    for(int y=y0;y<y1;y++){
        int at=y*pitch+x*4;
#ifdef __hexagon__
        V a=load(j.a+at),b=load(j.b+at);
        for(int k=0;k<Count;k++)
            *reinterpret_cast<V*>(j.output(k)+at)=lerp(a,b,phase(j,Count,k));
#else
        for(int k=0;k<Count;k++)for(int l=0;l<128;l++)
            j.output(k)[at+l]=lerp(j.a[at+l],j.b[at+l],phase(j,Count,k));
#endif
    }
}
template<int Count,bool Fractional,bool PrimaryOnly>
inline void render_tile(Job& j,int i,int y0,int y1,const Plan& p){
    if(j.mode>=17 && p.layers){
        if(p.dual)synth<Count,Fractional,true,true,true>(j,i*32,y0,y1,p);
        else synth<Count,Fractional,false,true,true>(j,i*32,y0,y1,p);
    }else if(PrimaryOnly && j.mode==16 && (p.dual || high(diff(p.main.x,0),diff(p.main.y,0))<4)){
        if(p.dual)synth<Count,false,true>(j,i*32,y0,y1,p);
        else if(p.main.x||p.main.y)synth<Count,false,false>(j,i*32,y0,y1,p);
        else stationary<Count>(j,i*32,y0,y1);
    }else if(p.dual)synth<Count,Fractional,true,PrimaryOnly>(j,i*32,y0,y1,p);
    else if(p.main.x||p.main.y)synth<Count,Fractional,false>(j,i*32,y0,y1,p);
    else stationary<Count>(j,i*32,y0,y1);
}

// Five neighboring tiles per work item balance memory locality against
// uneven work at occlusions. A partial row at the bottom stays in bounds.
constexpr int group=5;
constexpr int draw_tasks=nx/group*ny;
static_assert(nx%group==0);
template<int Count,bool Fractional,bool PrimaryOnly=false>
inline void draw(Job& j,int task,const Plan* plans=nullptr) {
    int row=task/(nx/group),i0=(task%(nx/group))*group;
    int y0=row*32-j.first_row,y1=low(y0+32,H-j.first_row);
    if(j.cut){
        for(int k=0;k<Count;k++)for(int y=y0;y<y1;y++){
            int at=y*pitch+i0*128;
            // At a detected transition, repeat the nearest input.
            // Hold A for a midpoint tie to avoid showing B early.
            auto src=j.mode>=23 && !Schedule::late(phase(j,Count,k)) ? j.a : j.b;
#ifdef __hexagon__
            for(int l=0;l<group*128;l+=128)
                *reinterpret_cast<V*>(j.output(k)+at+l)=*reinterpret_cast<const V*>(src+at+l);
#else
            memcpy(j.output(k)+at,src+at,128*group);
#endif
        }
        return;
    }
#ifdef __hexagon__
    if(!j.history){
        prefetch(j.a+y0*pitch+128*i0,128*group,y1-y0);
        prefetch(j.b+y0*pitch+128*i0,128*group,y1-y0);
    }
#endif
    for(int i=i0;i<i0+group;i++){
        Plan p=plans?plans[i]:choose(j.s->fine,i,row);
        render_tile<Count,Fractional,PrimaryOnly>(j,i,y0,y1,p);
    }
}
} // namespace zr::adaptive
