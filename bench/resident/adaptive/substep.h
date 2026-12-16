// Refine a locally supported displacement for a single halfway output.
// Both real pictures move by opposite amounts. No change to the field
// used by other instants, camera fitting or recurrent reconstruction.
#pragma once
#include "overlap.h"

namespace zr::adaptive::substep {
// All coordinates below are relative to each real picture's integer tap.
// Leave one more pixel than the cubic footprint for rounding toward a
// neighboring texel. The 16-pixel displacement at halfway fits in the
// existing rolling source window with this margin.
inline bool fits(Sample s,int top,int end,int last){
    return low(s.ax,s.bx)>=2 && high(s.ax,s.bx)<=W-35 &&
           top+low(s.ay,s.by)>=2 && end+high(s.ay,s.by)<=last-3;
}

struct Correction {
    int x=0,y=0;
};

// Linearize A(x) = B(x + v + delta) about the integer displacement v.
// The two endpoint gradients are equally weighted. Ignore channels
// differing by more than 32. Accumulate six dot products over four strips.
struct Normal {
    int xx,xy,yy,bx,by,error,n;
    static Normal measure(const Job& j,Sample s,int start,int end){
        const int a=s.ay*pitch+4*s.ax,b=s.by*pitch+4*s.bx;
        int n=0;
#ifdef __hexagon__
        V xx{},xy{},yy{},bx{},by{},error{};
#else
        int xx=0,xy=0,yy=0,bx=0,by=0,error=0;
#endif
        for(int row=start+4;row<end;row+=8){
            auto u=j.a+(row*pitch+a),v=j.b+(row*pitch+b);
            n+=96;
#ifdef __hexagon__
            V zero=Q6_V_vzero();
            V l=load(u),r=load(v);
            auto mask=Q6_Q_vcmp_gt_VubVub(Q6_V_vsplat_R(0x00212121),Q6_Vub_vabsdiff_VubVub(l,r));
            auto diff=[&](V a,V b){
                return Q6_V_vmux_QVV(mask,Q6_Vb_vsub_VbVb(a,b),zero);
            };
            auto tap=[&](int k){return Q6_Vub_vavg_VubVub(mean(load(u+k),load(v+k)),zero);};
            V d=diff(l,r),x=diff(tap(4),tap(-4)),y=diff(tap(pitch),tap(-pitch));
            xx=Q6_Vw_vrmpyacc_VwVbVb(xx,x,x);
            xy=Q6_Vw_vrmpyacc_VwVbVb(xy,x,y);
            yy=Q6_Vw_vrmpyacc_VwVbVb(yy,y,y);
            bx=Q6_Vw_vrmpyacc_VwVbVb(bx,x,d);
            by=Q6_Vw_vrmpyacc_VwVbVb(by,y,d);
            error=Q6_Vw_vrmpyacc_VwVbVb(error,d,d);
#else
            for(int i=0;i<128;i+=4)for(int c=i;c<i+3;c++){
                int d=u[c]-v[c];
                if(d < -32 || d>32)continue;
                auto tap=[&](int k){return (u[c+k]+v[c+k]+1)>>2;};
                int x=tap(4)-tap(-4),y=tap(pitch)-tap(-pitch);
                xx+=x*x;xy+=x*y;yy+=y*y;bx+=x*d;by+=y*d;error+=d*d;
            }
#endif
        }
#ifdef __hexagon__
        alignas(128) int sums[32];
        reduce(xx,xy,yy,bx,by,error,Q6_V_vzero(),Q6_V_vzero(),sums);
        return {sums[0],sums[4],sums[8],sums[12],sums[16],sums[20],n};
#else
        return {xx,xy,yy,bx,by,error,n};
#endif
    }
    // Both terms are bounded by det here. With at most 384 samples
    // det <= 12104^2 after scaling, so the thresholds also fit in int.
    static int quantize(int a,int det){
        // Round a/det to the nearest quarter, away from zero on ties.
        int d=8*diff(a,0);
        int k=(d>=det)+(d>=3*det)+(d>=5*det)+(d>=7*det);
        return a<0?-k:k;
    }
    Correction solve()const{
        if(!n || error<n)return {};
        // At most 384 terms of magnitude 127^2. Scaling the normal
        // equations before the solve keeps all products in signed int.
        auto scale=[](int q){return (q+256)>>9;};
        int a=scale(xx+n*8),b=scale(xy),c=scale(yy+n*8);
        int x=scale(bx),y=scale(by);
        int det=a*c-b*b;
        int u=c*x-b*y,v=a*y-b*x;
        if(det<=0 || diff(u,0)>det || diff(v,0)>det)return {};
        return {quantize(u,det),quantize(v,det)};
    }
};

// Eight phases of an interpolating cubic. Each row sums to 64 and
// its first moment is exactly the desired offset. Complementary phases
// use the same weights in reverse. Round and saturate after each axis.
struct Kernel {
    int a,b,c,d;
#ifdef __hexagon__
    static int pair(int a,int b){return int(((unsigned(a)&255) | ((unsigned(b)&255)<<8))*0x10001u);}
#else
    int operator()(int p,int q,int r,int s)const{
        return bound((p*a+q*b+r*c+s*d+32)>>6,255);
    }
#endif
};
inline constexpr Kernel phases[8]={
    {0,64,0,0},{-3,62,5,0},{-5,56,15,-2},{-5,47,25,-3},
    {-4,36,36,-4},{-3,25,47,-5},{-2,15,56,-5},{0,5,62,-3}
};

#ifdef __hexagon__
struct Weights {
    int left,right;
    explicit Weights(Kernel k):left(Kernel::pair(k.a,k.b)),right(Kernel::pair(k.c,k.d)){}
    V operator()(V a,V b,V c,V d)const{
        auto z=Q6_Wh_vmpa_WubRb(Q6_W_vcombine_VV(b,a),left);
        z=Q6_Wh_vmpaacc_WhWubRb(z,Q6_W_vcombine_VV(d,c),right);
        return Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(z),Q6_V_lo_W(z),6);
    }
};
// Shift successive rows through a three-register window. No extra
// output surface or spill of the horizontal intermediate to the image.
template<bool X,bool Y>
struct Strip {
    Weights h,v;
    V a{},b{},c{};
    V horizontal(const uint8_t* p)const{
        if constexpr(!X)return load(p);
        V l=load(p-4),r=load(p+8),tail=Q6_V_vror_VR(r,116);
        return h(l,Q6_V_valign_VVR(tail,l,4),Q6_V_valign_VVR(tail,l,8),r);
    }
    Strip(const uint8_t* p,int dx,int dy):h(phases[dx&7]),v(phases[dy&7]){
        if constexpr(Y){
            a=horizontal(p-pitch);b=horizontal(p);c=horizontal(p+pitch);
        }
    }
    V next(const uint8_t* p){
        if constexpr(Y){
            V d=horizontal(p+2*pitch),out=v(a,b,c,d);
            a=b;b=c;c=d;
            return out;
        }
        return horizontal(p);
    }
};
#else
struct Strip {
    Kernel h,v;
    Strip(int dx,int dy):h(phases[dx&7]),v(phases[dy&7]){}
    int sample(const uint8_t* p)const{
        auto row=[&](const uint8_t* q){
            return h.b==64?int(*q):h(q[-4],q[0],q[4],q[8]);
        };
        return v.b==64?row(p):v(row(p-pitch),row(p),row(p+pitch),row(p+2*pitch));
    }
};
#endif

// When the midpoint falls between texels, both endpoints have the
// same half phase. A displacement correction moves them in opposite
// directions. The two corrected taps are either both integral or
// both fractional on each axis.
struct Pair {
    int ax,ay,bx,by;
    const uint8_t *a,*b;
    static const uint8_t* origin(const uint8_t* p,int x,int y,int dx,int dy){
        return p+(y+(dy>>3))*pitch+(x+(dx>>3))*4;
    }
    Pair(const Job& j,Sample s,Correction d,int start):
      ax(2*s.fx-d.x),ay(2*s.fy-d.y),bx(2*s.fx+d.x),by(2*s.fy+d.y),
      a(origin(j.a,s.ax,start+s.ay,ax,ay)),b(origin(j.b,s.bx,start+s.by,bx,by)){}
};

// Keep the revised color near the existing two-grid result. Project
// the unwarped midpoint onto the middle half of the interval between
// them, then use it only to tilt the blend. This cannot extrapolate.
#ifdef __hexagon__
inline V mix(V base,V corrected,V still){
    auto down=[](V a,V b){return Q6_Vub_vavg_VubVub(a,b);};
    auto between=[](V a,V b,V s){
        return Q6_Vub_vmax_VubVub(Q6_Vub_vmin_VubVub(a,b),
               Q6_Vub_vmin_VubVub(Q6_Vub_vmax_VubVub(a,b),s));
    };
    V l=down(base,corrected),h=mean(base,corrected);
    V lo=mean(l,base),hi=mean(l,corrected);
    V hint=between(lo,hi,still);
    return mean(l,down(hint,h));
}
#else
inline int mix(int base,int corrected,int still){
    auto down=[](int a,int b){return (a+b)>>1;};
    auto between=[](int a,int b,int s){return high(low(a,b),low(high(a,b),s));};
    int l=down(base,corrected),h=avg(base,corrected);
    int lo=avg(l,base),hi=avg(l,corrected);
    int hint=between(lo,hi,still);
    return avg(l,down(hint,h));
}
#endif

// Keep exact stationary pixels. When the two grids disagree, also require
// the corrected samples to agree better than the unwarped input pair.
#ifdef __hexagon__
template<bool X,bool Y>
__attribute__((noinline)) inline void refine(const Job& j,Pair p,int x,int y0,int y1,bool filtered,bool strong){
    Strip<X,Y> a(p.a,p.ax,p.ay),b(p.b,p.bx,p.by);
    for(int y=y0;y<y1;y++){
        const int at=y*pitch+4*x,off=(y-y0)*pitch;
        V l=a.next(p.a+off),r=b.next(p.b+off);
        V color=filtered?Q6_Vub_vavg_VubVub(l,r):mean(l,r);
        V u=*reinterpret_cast<const V*>(j.a+at);
        V v=*reinterpret_cast<const V*>(j.b+at);
        V d=sad(u,v);
        V threshold=strong?Q6_V_vzero():add(sad(l,r),Q6_V_vsplat_R(4));
        V* target=reinterpret_cast<V*>(j.output(0)+at);
        V keep=*target;
        *target=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(d,threshold),mix(keep,color,mean(u,v)),keep);
    }
}
#endif
// Compare the proposed tap pair against the center estimate on four
// source strips. A near-perfect match can still land on the wrong copy
// of a repeating texture. In a split vote with widely separated motions,
// keep the layered output if such a shift would replace its detail.
inline bool disputed(const Job& j,const Plan& plan,Move v,Sample s,int x,int y0,int y1){
    Sample other=location<true>(x,2,plan.main);
    bool compare=distance(v,plan.main) && fits(other,y0,y1,H-j.first_row);
    bool split=(plan.layers || plan.dual) && distance(v,{})>16 && distance(v,plan.second)>=16;
    if(!compare && !split)return false;
    int n=0;
#ifdef __hexagon__
    V aligned{},primary{},change{};
#else
    int aligned=0,primary=0,change=0;
#endif
    for(int y=y0+4;y<y1;y+=8){
        auto a=j.a+((y+s.ay)*pitch+s.ax*4),b=j.b+((y+s.by)*pitch+s.bx*4);
        n+=96;
#ifdef __hexagon__
        V l=load(a),r=load(b);
        aligned=add(aligned,sad(l,r));
        if(compare)primary=add(primary,sad(load(j.a+((y+other.ay)*pitch+other.ax*4)),
                                           load(j.b+((y+other.by)*pitch+other.bx*4))));
        if(split)change=add(change,sad(mean(l,r),load(j.output(0)+(y*pitch+4*x))));
#else
        for(int i=0;i<128;i++){
            aligned+=diff(a[i],b[i]);
            if(compare)primary+=diff(j.a[(y+other.ay)*pitch+other.ax*4+i],
                                     j.b[(y+other.by)*pitch+other.bx*4+i]);
            if(split)change+=diff(avg(a[i],b[i]),j.output(0)[y*pitch+4*x+i]);
        }
#endif
    }
#ifdef __hexagon__
    alignas(128) int sums[32];
    V zero=Q6_V_vzero();
    reduce(aligned,primary,change,zero,zero,zero,zero,zero,sums);
    int cost=sums[0],base=sums[4],delta=sums[8];
#else
    int cost=aligned,base=primary,delta=change;
#endif
    return (compare && 2*cost>3*base+4*n) || (split && cost<4*n && delta>10*n);
}
__attribute__((noinline)) inline void apply(const Job& j,const Midpoints& m,const Plan& plan,int i,int row,int y0,int y1){
    Move v=m.adjusted[row][i];
    if((!v.x&&!v.y) || distance(v,{})>32 || distance(v,plan.main)>16)return;
    int score=0;
    for(int q=0;q<4;q++)score+=low(12,distance(m.corner[row+q/2][i+q%2],v));
    if(score>24)return;
    int x=i*32;
    Sample s=location<true>(x,2,v);
    if(!fits(s,y0,y1,H-j.first_row))return;
    if(j.mode>=71 && disputed(j,plan,v,s,x,y0,y1))return;
    Pair p(j,s,Normal::measure(j,s,y0,y1).solve(),y0);
    bool filtered=s.fx||s.fy,strong=score<=8;
#ifdef __hexagon__
    if(p.ax&7){
        if(p.ay&7)refine<true,true>(j,p,x,y0,y1,filtered,strong);
        else refine<true,false>(j,p,x,y0,y1,filtered,strong);
    }else if(p.ay&7)refine<false,true>(j,p,x,y0,y1,filtered,strong);
    else refine<false,false>(j,p,x,y0,y1,filtered,strong);
#else
    Strip a(p.ax,p.ay),b(p.bx,p.by);
    for(int y=y0;y<y1;y++)for(int k=0;k<32;k++){
        const int pos=y*pitch+4*(x+k),off=(y-y0)*pitch+4*k;
        int cost=0,change=0,rgb[4];
        for(int c=0;c<4;c++){
            int l=a.sample(p.a+off+c),r=b.sample(p.b+off+c);
            cost+=diff(l,r);change+=diff(j.a[pos+c],j.b[pos+c]);
            rgb[c]=(l+r+!filtered)>>1;
        }
        if(change>(strong?0:cost+4))for(int c=0;c<4;c++){
            auto& old=j.output(0)[pos+c];old=mix(old,rgb[c],avg(j.a[pos+c],j.b[pos+c]));
        }
    }
#endif
}
} // namespace zr::adaptive::substep
