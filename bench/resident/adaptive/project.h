// Backward projection at each output timestamp. No prewarped images
// or intermediate color planes. Mode 51 can render a whole pair here.
// Mode 52 may also use a subset of tiles after local verification.
#pragma once
#include "stagger.h"
#include "view.h"
#include "acceleration.h"
#include "envelope.h"
namespace zr::adaptive {
struct Project {
    static constexpr int window_rows=520;
    enum Visibility { Replaced=1, CheckA=2, CheckB=4, Extended=8 };
    // Use absolute agreement across RGBA by default. On long turns,
    // the only visible donor can carry a graphic across much
    // of the screen. Then allow a wider neighborhood
    // and scale both cutoffs with the disagreement between choices.
    static constexpr int fixed_limit=3,near_limit=9;
    const View& view;
    const fixed::Overlay* overlay=nullptr;
    const Acceleration* acceleration=nullptr;
    const Foreground* fg=nullptr;
    // A large turn can project a fixed display far from its screen
    // position. A long focal length also makes narrow strips of overlap
    // common. Check adjacent mask words in these two cases.
    static bool widen(const View& v){
        if(v.partial)return true;
        if(!v.model.twist)return false;
        const auto& p=v.model.p;
        float span=p[0]*p[0]+p[1]*p[1];
        return 6*(absf(p[0])+absf(p[1]))>=W ||
               (span>=1 && p[0]*p[4]+p[1]*p[5]<.55f*span);
    }
    const bool extra=overlay && widen(view);
    // Non-null only for a prepared overlay with no projected object.
    const uint8_t (*panel)[nx]=nullptr;
    const State* hud_state=nullptr;
    static int nearest(float v){return View::nearest(v);}
    static float coord(int x){return View::coord(x);}
    static float absf(float v){return View::absf(v);}

#ifdef __hexagon__
    static V mixed(V a,V b,int f){
        // Interleave the even and odd halfwords with a rounded /16.
        auto w=Q6_Wh_vmpa_WubRub(Q6_W_vcombine_VV(b,a),(16-f+256*f)*0x10001);
        return Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(w),Q6_V_lo_W(w),4);
    }
#endif
    struct Offset {
        int x,y,fx,fy;
#ifndef __hexagon__
        int lastx=-1;
#endif
        Offset(int base,int u,int v){
            static_assert((-1>>4)==-1 && (-1&15)==15);
            x=base+(u>>4);y=v>>4;
            fx=u&15;fy=v&15;
        }
        static Offset parts(int u,int v){
            return {0,u,v};
        }
        // Cubic smoothstep on sixteenths, rounded toward the center
        // on ties. Keep negative samples on the lower integer tap.
        static constexpr int smooth(int u){
            constexpr unsigned char lut[16]={0,0,1,1,3,4,5,7,8,9,11,12,13,15,15,16};
            return (u&~15)+lut[u&15];
        }
        void sharpen(){
            *this=parts(smooth(16*x+fx),smooth(16*y+fy));
        }
        // Reserve the next row and column for cached bilinear taps,
        // even for an integer sample. A band touching the image border
        // can clamp to that border. Other bands need the whole tap.
        bool local(int row,int end,int first)const{
            return (first==0 || y+row>=first) &&
                   (first+window_rows>=H || y+end<first+window_rows);
        }
        bool outside(int row,int end,int last)const{
            return x<=-32 || x>=W || y+row>last || y+end<=0;
        }
        bool interior(int row,int end,int last)const{
            return x>=0 && x+32<W && y+row>=0 && y+end<=last;
        }
#ifdef __hexagon__
        V horizontal(const uint8_t* src,int row)const{
            auto p=src+(row+y)*pitch+x*4;
            return mixed(load(p),load(p+4),fx);
        }
        V read(const uint8_t* src,int row,int last) const{
            auto h=[&](int i){
                V a=strip(src,x,low(i,last));
                return fx ? mixed(a,strip(src,x+1,low(i,last)),fx) : a;
            };
            V a=h(y+row);
            return fy ? mixed(a,h(y+row+1),fy) : a;
        }
        V visible(int row,int last)const{
            if(row+y<0 || row+y+(fy!=0)>last)return Q6_V_vzero();
            if(x>=0 && x+32+(fx!=0)<=W)return Q6_V_vsplat_R(-1);
            if(x<=-32 || x>=W)return Q6_V_vzero();
            if(x<0)return Q6_V_vmux_QVV(Q6_Q_vsetq_R(-4*x),Q6_V_vzero(),Q6_V_vsplat_R(-1));
            return Q6_V_vmux_QVV(Q6_Q_vsetq_R((W-x-(fx!=0))*4),Q6_V_vsplat_R(-1),Q6_V_vzero());
        }
#else
        int read(const uint8_t* src,int row,int last,int i,int c) const{
            auto h=[&](int y,int w){
                auto p=src+bound(y,last)*pitch+c;
                return Envelope::blend(p[bound(x+i,W-1)*4],p[bound(x+i+1,W-1)*4],w);
            };
            return Envelope::blend(h(y+row,fx),h(y+row+1,lastx<0?fx:lastx),fy);
        }
        bool visible(int row,int last,int i)const{
            return row+y>=0 && row+y+(fy!=0)<=last && x+i>=0 && x+i+(fx!=0)<W;
        }
#endif
    };

    // At a point in the image write the velocity V as a translation
    // plus radial scale and spin. Add the second-order term J(V)V/2,
    // keeping the radial denominator explicit for a large perspective turn.
    struct Step {
        float x,y,u,v,du,dv,k,theta2;
        const View::Model& model;
        Step(float x,float y,const View::Model& model,bool general=false):x(x),y(y),model(model){
            if(general)model.polynomial(x,y,u,v);
            else model.at(x,y,u,v);
            const auto h=model.p;
            float q=h[4]*x+h[5]*y;
            float s=h[2]+q,r=h[3]+h[6]*y-h[7]*x;
            float a=h[4]*u+h[5]*v,b=h[6]*v-h[7]*u;
            if(!general && model.shape==View::Model::Depth){
                float ax=h[4]+(x>0?h[6]:-h[6]),ay=h[5]+(y>0?h[7]:-h[7]);
                q=ax*x+ay*y;s=h[2]+q;r=h[3];
                a=ax*u+ay*v;b=0;
            }
            k=2.f/W*q;
            du=(u*s+x*a-v*r-y*b)/W-k*u;
            dv=(v*s+y*a+u*r+x*b)/W-k*v;
            theta2=model.twist? 2.f/(W*W)*r*(r+h[4]*y-h[5]*x):
                               4.f/(W*W)*(h[4]*h[0]+h[5]*h[1]+h[3]*h[3]);
        }
        static float multiply(float t,float k,float theta2){
            // tan(t*theta) / (t*tan(theta)) to second order.
            float correction=1-(1-t*t)*theta2*(1.f/3);
            float denominator=1-t*k*correction;
            return t*16*correction/(denominator>.25f?denominator:.25f);
        }
        float rate(float t)const{return multiply(t,k,theta2);}
        // A displacement in sixteenths of a pixel, before rounding.
        struct Flow {float u,v;};
        Flow flow(View::Model::Interval t)const{
            float den=1-k*t.along;
            if(model.twist)den+=theta2*t.along*t.across;
            // With k <= 144, a visible ray keeps at least
            // 1/sqrt(1+144*(1+(H/W)^2)) > 1/16 of its original
            // depth. The ordinary .25 floor can clip these rays.
            // At k <= 256 the corresponding bound is 1/20.
            float floor=model.twist?(model.rim?.05f:.0625f):.25f;
            float r=16*t.along/(den>floor?den:floor);
            return {r*(u+t.across*du),r*(v+t.across*dv)};
        }
        Flow flow(float t)const{
            if(model.shape==View::Model::Panini || model.shape==View::Model::Equidistant){
                float a,b;
                model.at(x+t*u/W,y+t*v/W,a,b);
                return {t*16*a,t*16*b};
            }
            if(model.rotation.bend)return flow(model.rotation.at(t));
            return straight(t);
        }
        Flow straight(float t)const{
            float r=rate(t);
            return {r*(u+t*du),r*(v+t*dv)};
        }
        Offset travel(int base,View::Model::Interval t)const{
            auto d=flow(t);
            return {base,nearest(d.u),nearest(d.v)};
        }
        Offset tap(int base,float t)const{
            if(model.rotation.bend && model.shape!=View::Model::Panini && model.shape!=View::Model::Equidistant){
                auto p=travel(base,model.rotation.at(t));
                // A guide can look behind the edge of a very wide lens.
                // These displacements already miss the entire image.
                // Keep their direction in the signed Q4 pair record.
                if(model.twist && t==-1){
                    static_assert(W+32<2048 && H+32<2048);
                    auto clip=[](int n){return low(32767,high(-32768,n));};
                    return {base,clip(16*(p.x-base)+p.fx),clip(16*p.y+p.fy)};
                }
                return p;
            }
            auto d=flow(t);
            return {base,nearest(d.u),nearest(d.v)};
        }
    };
#ifdef __hexagon__
    // Adjacent scanlines reuse one of the two filtered source rows.
    // At a repeating texture two stationary samples can be identical
    // while the two projected samples agree on a different color. Keep
    // an isolated match only if the projected sources disagree.
    static HVX_VectorPred stationary(bool check,V l,V r,V p,V q){
        auto still=Q6_Q_vcmp_eq_VwVw(l,r);
        if(check){
            V spread=Q6_Vub_vabsdiff_VubVub(p,q);
            V high=Q6_V_vand_VV(spread,Q6_V_vsplat_R(0xf8f8f8f8));
            V other=Q6_V_vdelta_VV(Q6_V_vxor_VV(l,r),Q6_V_vsplat_R(0x10101010));
            // Confirm the neighbor or require at least one channel to
            // differ by eight. This also covers differing alpha.
            auto supported=Q6_Q_or_QQn(Q6_Q_vcmp_eq_VwVw(other,Q6_V_vzero()),
                                        Q6_Q_vcmp_eq_VwVw(high,Q6_V_vzero()));
            still=Q6_Q_and_QQ(still,supported);
        }
        return still;
    }
    static V compose(bool check,V l,V r,V p,V q,int t){
        return Q6_V_vmux_QVV(stationary(check,l,r,p,q),l,lerp(p,q,t));
    }
    static void interior(const Job& j,int x,int row,int end,int slot,int t,Offset a,Offset b,int lane,bool check){
        V top=a.horizontal(j.a,row),other=b.horizontal(j.b,row);
        for(int y=row;y<end;y++){
            V bottom=a.horizontal(j.a,y+1),next=b.horizontal(j.b,y+1);
            V p=mixed(top,bottom,a.fy),q=mixed(other,next,b.fy);
            int at=pitch*y+x*4;
            V l=*reinterpret_cast<const V*>(j.a+at),r=*reinterpret_cast<const V*>(j.b+at);
            V cur=compose(check,l,r,p,q,t);
            auto dst=reinterpret_cast<V*>(j.output(slot)+at);
            if(lane)cur=Q6_V_vmux_QVV(Q6_Q_vsetq_R(lane*4),*dst,cur);
            *dst=cur;
            top=bottom;other=next;
        }
    }
    static V anchored(V l,V r,V cur){
        V diff=Q6_V_vxor_VV(l,r);
        // Also ask the corresponding pixel in the other four-pixel
        // cell. The permutation stays inside each group of eight.
        V flags=Q6_V_vor_VV(diff,Q6_V_vdelta_VV(diff,Q6_V_vsplat_R(0x10101010)));
        return Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(flags,Q6_V_vzero()),l,cur);
    }
    static V exact(const Job& j,int at,V cur){
        if(j.mode<60)return cur;
        V l=*reinterpret_cast<const V*>(j.a+at);
        V r=*reinterpret_cast<const V*>(j.b+at);
        return anchored(l,r,cur);
    }
    static void edge(const Job& j,const uint8_t* src,int x,int row,int end,int slot,Offset a,int lane,bool check){
        V top=a.horizontal(src,row);
        for(int y=row;y<end;y++){
            V bottom=a.horizontal(src,y+1);
            V cur=mixed(top,bottom,a.fy);
            if(check)cur=exact(j,pitch*y+x*4,cur);
            auto dst=reinterpret_cast<V*>(j.output(slot)+pitch*y+x*4);
            if(lane)cur=Q6_V_vmux_QVV(Q6_Q_vsetq_R(lane*4),*dst,cur);
            *dst=cur;
            top=bottom;
        }
    }
#endif
    // A linear expansion of two unsharpened anchor coordinates in
    // sixteenths of a pixel. Four samples cost two evaluations of the
    // camera model. Keep the rounding symmetric about each anchor.
    struct Four {
        int z[4];
        Four(int a,int b,bool sharpen=true){
            int d=rnd(b-a,4);
            z[0]=a-d;z[1]=a+d;z[2]=b-d;z[3]=b+d;
            if(sharpen)for(auto& v:z)v=Offset::smooth(v);
        }
        Offset at(int i,const Four& other)const{
            return Offset::parts(z[i],other.z[i]);
        }
    };
    struct Quarters {
        Offset tap[4];
        static Quarters from(const Offset& a,const Offset& b,bool sharpen=true){
            Four u(a.x*16+a.fx,b.x*16+b.fx,sharpen);
            Four v(a.y*16+a.fy,b.y*16+b.fy,sharpen);
            return {{u.at(0,v),u.at(1,v),u.at(2,v),u.at(3,v)}};
        }
        bool local(int row,int end,int first)const{
            // Every component is monotonic after the expansion and
            // remapping. The two extremes bound every inner sample.
            return tap[0].local(row,end,first) && tap[3].local(row,end,first);
        }
        bool outside(int row,int end,int last)const{
            for(auto& o:tap)if(!o.outside(row,end,last))return false;
            return true;
        }
        bool interior(int row,int end,int last)const{
            return tap[0].interior(row,end,last) && tap[3].interior(row,end,last);
        }
    };
#ifdef __hexagon__
    static V weighted(V a,V b,V weight){
        auto v=Q6_Wh_vmpa_WubWub(Q6_W_vcombine_VV(b,a),
            Q6_W_vcombine_VV(weight,Q6_Vw_vsub_VwVw(Q6_V_vsplat_R(0x10101010),weight)));
        return Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(v),Q6_V_lo_W(v),4);
    }
    template<int N>
    static V select(V left,V right){
        return Q6_V_vmux_QVV(Q6_Q_vsetq_R(N*4),left,right);
    }
    static V fraction(int x){return Q6_V_vsplat_R(x*0x01010101);}
    struct HalfRows {
        const uint8_t* lo;
        const uint8_t* hi;
        V fx,fy;
        HalfRows(const uint8_t* src,int row,Offset a,Offset b):
            lo(src+(row+a.y)*pitch+4*a.x),hi(src+(row+b.y)*pitch+4*(b.x+1)),
            fx(select<16>(fraction(a.fx),fraction(b.fx))),
            fy(select<16>(fraction(a.fy),fraction(b.fy))){}
        V next(int delta)const{
            V l=load(lo+delta),r=load(hi+delta);
            V a=select<16>(l,Q6_V_valign_VVR(r,l,124));
            V b=select<16>(Q6_V_valign_VVR(r,l,4),r);
            return weighted(a,b,fx);
        }
    };
    struct QuarterRows {
        const uint8_t* p[4];
        V fx,fy;
        static V weights(int a,int b,int c,int d){
            return select<16>(select<8>(fraction(a),fraction(b)),select<24>(fraction(c),fraction(d)));
        }
        QuarterRows(const uint8_t* src,int row,const Quarters& q){
            auto z=q.tap;
            for(int i=0;i<4;i++)
                p[i]=src+(row+z[i].y)*pitch+4*(z[i].x+(i&1));
            fx=weights(z[0].fx,z[1].fx,z[2].fx,z[3].fx);
            fy=weights(z[0].fy,z[1].fy,z[2].fy,z[3].fy);
        }
        V next(int delta)const{
            V a=load(p[0]+delta),b=load(p[1]+delta),c=load(p[2]+delta),d=load(p[3]+delta);
            // Lanes 0..7 and 16..23 start at the left texel.
            // Lanes 8..15 and 24..31 start at the right texel.
            // The unused lane next to each group holds its other
            // neighbor. Both rotations stay within that group's load.
            V l=select<16>(a,c),r=select<16>(b,d);
            auto left=Q6_Q_xor_QQ(Q6_Q_vsetq_R(32),Q6_Q_xor_QQ(
                Q6_Q_vsetq_R(64),Q6_Q_vsetq_R(96)));
            V first=Q6_V_vmux_QVV(left,l,Q6_V_vror_VR(r,124));
            V second=Q6_V_vmux_QVV(left,Q6_V_vror_VR(l,4),r);
            return weighted(first,second,fx);
        }
    };
    template<class Rows>
    static void resample(const Job& j,int x,int row,int end,int slot,int t,Rows left,Rows right){
        // Plane selection, source locations and the stationary rule
        // remain fixed through a strip, including a rebased window.
        const uint8_t* src0=j.a;
        const uint8_t* src1=j.b;
        auto dst=j.output(slot);
        const bool check=j.mode>=60;
        V a=left.next(0),b=right.next(0);
        for(int y=row;y<end;y++){
            int offset=(y+1-row)*pitch;
            V c=left.next(offset),d=right.next(offset);
            V p=weighted(a,c,left.fy),q=weighted(b,d,right.fy);
            int at=pitch*y+x*4;
            V l=*reinterpret_cast<const V*>(src0+at),r=*reinterpret_cast<const V*>(src1+at);
            V cur=compose(check,l,r,p,q,t);
            *reinterpret_cast<V*>(dst+at)=cur;
            a=c;b=d;
        }
    }
    template<class Rows>
    static void single(const Job& j,int x,int row,int end,int slot,Rows visible){
        const uint8_t* src0=j.a;
        const uint8_t* src1=j.b;
        auto dst=j.output(slot);
        const bool check=j.mode>=60;
        V a=visible.next(0);
        for(int y=row;y<end;y++){
            V b=visible.next((y+1-row)*pitch);
            int at=pitch*y+x*4;
            V cur=weighted(a,b,visible.fy);
            if(check){
                V l=*reinterpret_cast<const V*>(src0+at),r=*reinterpret_cast<const V*>(src1+at);
                cur=anchored(l,r,cur);
            }
            *reinterpret_cast<V*>(dst+at)=cur;
            a=b;
        }
    }
    static void paired(const Job& j,int x,int row,int end,int slot,int t,Offset a,Offset b,Offset c,Offset d){
        resample(j,x,row,end,slot,t,HalfRows(j.a,row,a,c),HalfRows(j.b,row,b,d));
    }
    // Two neighboring fragments with identical integer sample
    // positions need a single source read. Keep their separate
    // fractional weights even when the integer parts agree.
    struct HalfQuarters : HalfRows {
        static bool fits(const Quarters& q){
            auto a=q.tap;
            return a[0].x==a[1].x && a[0].y==a[1].y &&
                   a[2].x==a[3].x && a[2].y==a[3].y;
        }
        HalfQuarters(const uint8_t* src,int row,const Quarters& q):
            HalfRows(src,row,q.tap[0],q.tap[3]){
            auto z=q.tap;
            fx=QuarterRows::weights(z[0].fx,z[1].fx,z[2].fx,z[3].fx);
            fy=QuarterRows::weights(z[0].fy,z[1].fy,z[2].fy,z[3].fy);
        }
    };
    static void quarters(const Job& j,int x,int row,int end,int slot,int t,const Quarters& a,const Quarters& b){
        if(j.mode>=70 && HalfQuarters::fits(a) && HalfQuarters::fits(b))
            return resample(j,x,row,end,slot,t,HalfQuarters(j.a,row,a),HalfQuarters(j.b,row,b));
        resample(j,x,row,end,slot,t,QuarterRows(j.a,row,a),QuarterRows(j.b,row,b));
    }
    // Four full-width masked draws would reload the same destination
    // repeatedly. Keep all four interior strips in one vector. Each
    // eight-pixel group still owns its own tap, visibility and limits.
    enum Donor { UseA=16, UseB=32 };
    template<class Rows>
    __attribute__((noinline)) static void restore_rows(const Job& j,int x,int row,int end,int slot,int t,
                                                       const Quarters& left,const Quarters& right,
                                                       const int* masks,int combined){
        Rows a(j.a,row,left),b(j.b,row,right);
        if(masks[0]==masks[1] && masks[1]==masks[2] && masks[2]==masks[3]){
            if(masks[0]==UseA)return single(j,x,row,end,slot,a);
            if(masks[0]==UseB)return single(j,x,row,end,slot,b);
        }
        Rows other_a(j.b,row,left),other_b(j.a,row,right);
        V mask=QuarterRows::weights(masks[0],masks[1],masks[2],masks[3]);
        auto has=[&](int bit){
            V value=Q6_V_vand_VV(mask,Q6_V_vsplat_R(bit));
            return Q6_Q_vcmp_gt_VwVw(value,Q6_V_vzero());
        };
        V ta=a.next(0),tb=b.next(0);
        V ua=(combined&CheckA)?other_a.next(0):Q6_V_vzero();
        V ub=(combined&CheckB)?other_b.next(0):Q6_V_vzero();
        for(int y=row;y<end;y++){
            auto advance=[&](const Rows& src,V& top){
                V next=src.next((y+1-row)*pitch);
                V result=weighted(top,next,src.fy);
                top=next;
                return result;
            };
            V p=advance(a,ta),q=advance(b,tb);
            int at=pitch*y+x*4;
            V l=*reinterpret_cast<const V*>(j.a+at),r=*reinterpret_cast<const V*>(j.b+at);
            auto fixed=stationary(true,l,r,p,q);
            V value=Q6_V_vmux_QVV(fixed,l,lerp(p,q,t));
            if(combined&Replaced){
                value=Q6_V_vmux_QVV(has(UseA),p,value);
                value=Q6_V_vmux_QVV(has(UseB),q,value);
                value=anchored(l,r,value);
            }
            if(combined&(CheckA|CheckB)){
                V absent=Q6_V_vsplat_R(1024);
                V u=(combined&CheckA)?Q6_V_vmux_QVV(has(CheckA),sad(p,advance(other_a,ua)),absent):absent;
                V v=(combined&CheckB)?Q6_V_vmux_QVV(has(CheckB),sad(q,advance(other_b,ub)),absent):absent;
                V gap=Q6_Vw_vmin_VwVw(u,v);
                V full=Q6_V_vsplat_R(fixed_limit),limit=Q6_V_vsplat_R(near_limit);
                if(combined&Extended){
                    V contrast=Q6_V_vmux_QVV(has(Extended),sad(p,q),Q6_V_vzero());
                    full=Q6_Vw_vmax_VwVw(full,Q6_Vuw_vlsr_VuwR(contrast,3));
                    limit=Q6_Vw_vmax_VwVw(limit,Q6_Vuw_vlsr_VuwR(contrast,2));
                }
                V screen=lerp(l,r,t);
                V choice=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(u,limit),p,
                         Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(v,limit),q,screen));
                choice=Q6_V_vmux_QVV(fixed,screen,choice);
                V soft=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(gap,limit),value,mean(value,choice));
                value=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(gap,full),soft,choice);
            }
            *reinterpret_cast<V*>(j.output(slot)+at)=value;
        }
    }
    __attribute__((noinline)) static void recover_four(const Job& j,int x,int row,int end,int slot,int t,
                                                       const Quarters& left,const Quarters& right,
                                                       const int* masks,int combined){
        if(HalfQuarters::fits(left) && HalfQuarters::fits(right))
            return restore_rows<HalfQuarters>(j,x,row,end,slot,t,left,right,masks,combined);
        restore_rows<QuarterRows>(j,x,row,end,slot,t,left,right,masks,combined);
    }
    // The same for a strip that crosses the edge of an image: N taps
    // side by side, clamped rows and columns, and a mask of the lanes
    // that are inside. A row is the lower one of one line and the
    // upper one of the next, so read it only once.
    template<int N>
    struct Fringe {
        const uint8_t* src;
        const Offset* tap;
        int last;
        V fx,fy;
        static V join(const V* v){
            if constexpr(N==1)return v[0];
            else if constexpr(N==2)return select<16>(v[0],v[1]);
            else return select<16>(select<8>(v[0],v[1]),select<24>(v[2],v[3]));
        }
        Fringe(const uint8_t* image,const Offset* q,int bottom):src(image),tap(q),last(bottom){
            V a[N],b[N];
            for(int i=0;i<N;i++){a[i]=fraction(q[i].fx);b[i]=fraction(q[i].fy);}
            fx=join(a);fy=join(b);
        }
        V line(int row)const{
            V a[N],b[N];
            for(int i=0;i<N;i++){
                const int y=low(row+tap[i].y,last);
                a[i]=strip(src,tap[i].x,y);
                b[i]=tap[i].fx?strip(src,tap[i].x+1,y):a[i];
            }
            return weighted(join(a),join(b),fx);
        }
        V visible(int row)const{
            V a[N];
            for(int i=0;i<N;i++)a[i]=tap[i].visible(row,last);
            return join(a);
        }
    };
    template<int N>
    static void fringe(const Job& j,int x,int row,int end,int slot,int t,const Offset* left,const Offset* right,
                       int lane=0,bool check=true){
        const int last=H-1-j.first_row;
        Fringe<N> a(j.a,left,last),b(j.b,right,last);
        V u=a.line(row),v=b.line(row);
        for(int y=row;y<end;y++){
            V m=a.line(y+1),n=b.line(y+1);
            V p=weighted(u,m,a.fy),q=weighted(v,n,b.fy);
            const int at=pitch*y+x*4;
            V l=*reinterpret_cast<const V*>(j.a+at),r=*reinterpret_cast<const V*>(j.b+at);
            V va=a.visible(y),vb=b.visible(y);
            V value=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(va,vb),compose(check,l,r,p,q,t),
                                  Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(va,Q6_V_vzero()),q,p));
            auto dst=reinterpret_cast<V*>(j.output(slot)+at);
            if(check)value=anchored(l,r,value);
            if(lane)value=Q6_V_vmux_QVV(Q6_Q_vsetq_R(lane*4),*dst,value);
            *dst=value;
            u=m;v=n;
        }
    }
    // A fixed graphic can otherwise reappear far from its screen
    // position. Read each suspect tap at the same coordinates in the
    // other real image. Prefer the clean donor if it is visible. If
    // neither is usable, interpolate the undistorted screen pixels.
    __attribute__((noinline)) static void recover(const Job& j,int x,int row,int end,int slot,int t,
                                                 Offset a,Offset b,int lane,int risk){
        const int last=H-1-j.first_row;
        V absent=Q6_V_vsplat_R(1024);
        for(int y=row;y<end;y++){
            int at=pitch*y+x*4;
            auto dst=reinterpret_cast<V*>(j.output(slot)+at);
            V l=load(j.a+at),r=load(j.b+at);
            V p=a.read(j.a,y,last),q=b.read(j.b,y,last);
            V va=a.visible(y,last),vb=b.visible(y,last);
            auto fixed=stationary(true,l,r,p,q);
            V pair=Q6_V_vmux_QVV(fixed,l,lerp(p,q,t));
            auto see_a=Q6_Q_vcmp_eq_VwVw(va,Q6_V_vsplat_R(-1));
            auto see_b=Q6_Q_vcmp_eq_VwVw(vb,Q6_V_vsplat_R(-1));
            V value=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(va,vb),pair,Q6_V_vmux_QVV(see_a,p,q));
            value=anchored(l,r,value);
            V u=(risk&CheckA)?Q6_V_vmux_QVV(see_a,sad(p,a.read(j.b,y,last)),absent):absent;
            V v=(risk&CheckB)?Q6_V_vmux_QVV(see_b,sad(q,b.read(j.a,y,last)),absent):absent;
            V gap=Q6_Vw_vmin_VwVw(u,v);
            // The sum of four absolute byte differences fits in
            // ten bits. Never let a hidden donor pass the test.
            V screen=lerp(l,r,t);
            V full=Q6_V_vsplat_R(fixed_limit),limit=Q6_V_vsplat_R(near_limit);
            if(risk&Extended){
                V contrast=Q6_V_vmux_QVV(Q6_Q_and_QQ(see_a,see_b),sad(p,q),sad(screen,value));
                full=Q6_Vw_vmax_VwVw(full,Q6_Vuw_vlsr_VuwR(contrast,3));
                limit=Q6_Vw_vmax_VwVw(limit,Q6_Vuw_vlsr_VuwR(contrast,2));
            }
            auto use_a=Q6_Q_and_QQ(see_a,Q6_Q_vcmp_gt_VwVw(u,limit));
            auto use_b=Q6_Q_and_QQ(see_b,Q6_Q_vcmp_gt_VwVw(v,limit));
            V choice=Q6_V_vmux_QVV(use_a,p,Q6_V_vmux_QVV(use_b,q,screen));
            choice=Q6_V_vmux_QVV(fixed,screen,choice);
            V soft=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(gap,limit),value,mean(value,choice));
            value=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(gap,full),soft,choice);
            if(lane)value=Q6_V_vmux_QVV(Q6_Q_vsetq_R(lane*4),*dst,value);
            *dst=value;
        }
    }
#endif
    static void write(const Job& j,int x,int y,int end,int slot,int t,Offset a,Offset b,int lane,int width,bool pan=false,int risk=0){
        const bool check=j.mode>=60 && !pan;
        const int last=H-1-j.first_row;
        y-=j.first_row;
        end-=j.first_row;
#ifdef __hexagon__
        (void)width;
        if(risk&(CheckA|CheckB))return recover(j,x,y,end,slot,t,a,b,lane,risk);
        // A strip that is visible in only one input is a single
        // resample. Do not read the other source or mix in its border.
        if(a.outside(y,end,last) && b.interior(y,end,last))return edge(j,j.b,x,y,end,slot,b,lane,check);
        if(b.outside(y,end,last) && a.interior(y,end,last))return edge(j,j.a,x,y,end,slot,a,lane,check);
        if(a.interior(y,end,last) && b.interior(y,end,last)){
            interior(j,x,y,end,slot,t,a,b,lane,check);
            return;
        }
        fringe<1>(j,x,y,end,slot,t,&a,&b,lane,check);
#else
        for(;y<end;y++){
            int at=pitch*y+x*4;
            auto out=j.output(slot)+at;
            for(int i=lane;i<lane+width;i++){
                bool left=a.visible(y,last,i),right=b.visible(y,last,i);
                int p[4],q[4],s=0;
                for(int c=0;c<4;c++){
                    p[c]=a.read(j.a,y,last,i,c);q[c]=b.read(j.b,y,last,i,c);
                    s+=diff(j.a[at+4*i+c],j.b[at+4*i+c]);
                }
                int addr=at+4*(i^4);
                bool keep=check && !s && !memcmp(j.a+addr,j.b+addr,4);
                if(check && !s && !keep){
                    int spread=0;
                    for(int c=0;c<4;c++)spread=high(spread,diff(p[c],q[c]));
                    if(spread<8)s=1;
                }
                for(int c=0;c<4;c++){
                    int v=lerp(p[c],q[c],t),f=lerp(j.a[at+4*i+c],j.b[at+4*i+c],t);
                    int z=s?v:f;
                    out[4*i+c]=uint8_t(left!=right && !keep?(left?p[c]:q[c]):z);
                }
                if((risk&CheckA && left) || (risk&CheckB && right)){
                    auto compare=[&](Offset h,const int* val,const uint8_t* other){
                        int gap=0;
                        for(int c=0;c<4;c++)gap+=diff(val[c],h.read(other,y,last,i,c));
                        return gap;
                    };
                    int u=(risk&CheckA) && left?compare(a,p,j.b):1024;
                    int v=(risk&CheckB) && right?compare(b,q,j.a):1024;
                    int gap=low(u,v),contrast=0,screen[4];
                    for(int c=0;c<4;c++){
                        int k=4*i+c;
                        screen[c]=lerp(j.a[at+k],j.b[at+k],t);
                        if(risk&Extended)contrast+=left && right?diff(p[c],q[c]):diff(out[k],screen[c]);
                    }
                    int full=high(fixed_limit,contrast/8),limit=high(near_limit,contrast/4);
                    if(gap<=limit){
                        const int* donor=left && u>limit?p:right && v>limit?q:nullptr;
                        for(int c=0;c<4;c++){
                            int k=4*i+c;
                            int choice=s && donor?donor[c]:screen[c];
                            out[k]=uint8_t(gap<=full?choice:(out[k]+choice+1)/2);
                        }
                    }
                }
            }
        }
#endif
    }
    // A verified scrolling proposal is an integer displacement.
    // On the quarter grid each endpoint is displaced by eighths of a
    // sample. Compute the same bilinear residuals in units of 1/64.
    // Only positions strictly inside both image borders are sampled.
    struct Shift {
        int dx,dy;
        bool inside(int x,int y)const{
            return diff(dx,0)<low(x,8*(qw-1)-x) && diff(dy,0)<low(y,8*(qh-1)-y);
        }
        static int sample(const Grid& g,int x,int y){
            // inside() uses strict integer bounds. Even when a tap
            // reaches the last eighth, the next row is in the grid.
            auto p=g.y[y>>3]+zr::edge+(x>>3);
            auto q=g.y[(y>>3)+1]+zr::edge+(x>>3);
            int a=x&7,b=y&7;
            int top=8*p[0]+a*(p[1]-p[0]);
            int bottom=8*q[0]+a*(q[1]-q[0]);
            return top*8+b*(bottom-top);
        }
        int error(const Grid& a,const Grid& b,int x,int y)const{
            return low(32*64,diff(sample(a,x-dx,y-dy),sample(b,x+dx,y+dy)));
        }
    };
    bool use_shift(const Job& j,const Plan& p,int x,int y)const{
        Shift cam{int(view.model.p[0]),int(view.model.p[1])};
        Shift move{p.main.x,p.main.y};
        // Equal residuals can never satisfy the strict improvement.
        if(cam.dx==move.dx && cam.dy==move.dy)return false;
        auto& a=j.s->g[j.src&1];
        auto& b=j.s->g[(j.src+1)&1];
        int tested=0,cost=0,local=0,still=0;
        for(int v=y/4+2;v<low(qh,y/4+8);v+=4)for(int u=x/4+1;u<x/4+8;u+=2){
            if(!cam.inside(8*u,8*v))continue;
            int z=64*low(32,diff(a.row(v)[u],b.row(v)[u]));
            cost+=cam.error(a,b,8*u,8*v);
            local+=move.inside(8*u,8*v)?move.error(a,b,8*u,8*v):z;
            still+=z;
            ++tested;
        }
        return tested>=3 && cost<.55f*local && cost<.45f*still;
    }
    // The strict camera bounds are checked before this call.
    // Rounding a sum at the far edge can still reach the last row.
    static float observed(const Grid& a,const Grid& b,int x,int y,float u,float v){
        return absf(View::sample<true>(a,x-u,y-v).value-View::sample<true>(b,x+u,y+v).value);
    }
    // Select the ray equation before walking probes. Keep the guarded
    // evaluator for small twists, folded rims and constrained lenses.
    // A tile can clip, so the visibility test stays inside the loop.
    enum class Probe { Generic, General, Twist };
    bool bare(const Job& j,const Plan& p,int x,int y,const View::Rays& rays) const{
        if(rays.model.twist){
            if(!rays.model.rim && !rays.ordinary)return vote<Probe::Twist>(j,p,x,y,rays);
        }else if(rays.model.shape==View::Model::General)return vote<Probe::General>(j,p,x,y,rays);
        return vote<Probe::Generic>(j,p,x,y,rays);
    }
    // For a bare tile, each camera probe must beat the sum
    // on *both* cheaper hypotheses by a fixed margin. Accumulate
    // upper bounds assuming every probe is observable, lowering
    // them at clipped positions. Local displacement is in integer
    // pixels, so bilinear errors on the quarter grid are exact
    // multiples of 1/64. Every camera residual is nonnegative.
    template<Probe kind>
    bool vote(const Job& j,const Plan& p,int x,int y,const View::Rays& rays) const{
        auto& a=j.s->g[j.src&1];
        auto& b=j.s->g[(j.src+1)&1];
        const Shift move{p.main.x,p.main.y};
        auto static_loss=[&](int u,int v){
            return low(32,diff(a.row(v)[u],b.row(v)[u]));
        };
        auto local_loss=[&](int u,int v,int fixed){
            return move.inside(8*u,8*v)?move.error(a,b,8*u,8*v):64*fixed;
        };
        int local=0,still=0;
        for(int v=y/4+2;v<low(qh,y/4+8);v+=4)for(int u=x/4+1;u<x/4+8;u+=2){
            int fixed=static_loss(u,v);
            still+=fixed;
            local+=local_loss(u,v,fixed);
        }
        if(!still || !local)return false;
        float cost=0;
        auto limit=[&](){
            const float fit=.55f*(local*(1.f/64));
            const float quiet=.45f*still;
            return fit<quiet?fit:quiet;
        };
        float bound=limit();
        int tested=0;
        for(int v=y/4+2;v<low(qh,y/4+8);v+=4)for(int u=x/4+1;u<x/4+8;u+=2){
            float dx,dy;
            float px=coord(u*4+2-W/2),py=coord(v*4+2-H/2);
            if constexpr(kind==Probe::Twist){
                auto q=rays.axes.at(px,py,false);
                dx=q.u*W;dy=q.v*W;
            }else if constexpr(kind==Probe::General){
                rays.model.polynomial(px,py,dx,dy);
                View::chord<true>(rays.model,px,py,dx,dy);
            }else rays.at(px,py,dx,dy);
            if(View::inside(u,v,dx*.125f,dy*.125f)){
                ++tested;
                cost+=View::cap(observed(a,b,u,v,dx*.125f,dy*.125f));
            }else{
                int fixed=static_loss(u,v);
                still-=fixed;
                local-=local_loss(u,v,fixed);
                bound=limit();
            }
            if(cost>=bound)return false;
        }
        return tested>=3;
    }
    // A merely plausible fit can compete on a tile, but has to beat
    // both the local motion and staying still on additional luma probes.
    template<bool Proposal=false>
    bool use(const Job& j,const Plan& p,int x,int y,bool direct=false) const{
        return use<Proposal>(j,p,x,y,View::Rays(view.model),direct);
    }
    template<bool Proposal=false>
    bool use(const Job& j,const Plan& p,int x,int y,const View::Rays& rays,bool direct=false) const{
        if(view.translation)return use_shift(j,p,x,y);
        auto& a=j.s->g[j.src&1];
        auto& b=j.s->g[(j.src+1)&1];
        const bool fg_here=Proposal || (fg && fg->active && (fg->tile_fg[y/32][x/32] || fg->tile_halo[y/32][x/32]));
        if(!fg_here)return bare(j,p,x,y,rays);
        auto occupied=[&](int u,int v){
            if constexpr(Proposal)
                return unsigned(u)<qw && unsigned(v)<qh && fg->mask[v>>1][u>>1]!=0;
            return fg->at_quarter(u,v)!=0;
        };
        // The local displacement is integral in full-resolution
        // pixels. Reuse the exact 1/64 residual from a bare tile.
        const Shift move{p.main.x,p.main.y};
        float cost=0;
        int local=0,still=0,tested=0;
        for(int v=y/4+2;v<low(qh,y/4+8);v+=4)for(int u=x/4+1;u<x/4+8;u+=2){
            if(occupied(u,v))continue;
            float dx,dy;
            rays.at(coord(u*4+2-W/2),coord(v*4+2-H/2),dx,dy);
            if(!View::inside(u,v,dx*.125f,dy*.125f))continue;
            int au=u-nearest(dx*.125f),av=v-nearest(dy*.125f);
            int bu=u+nearest(dx*.125f),bv=v+nearest(dy*.125f);
            if(occupied(au,av) || occupied(bu,bv))continue;
            ++tested;
            cost+=View::cap(observed(a,b,u,v,dx*.125f,dy*.125f));
            int fixed=low(32,diff(a.row(v)[u],b.row(v)[u]));
            local+=move.inside(8*u,8*v)?move.error(a,b,8*u,8*v):64*fixed;
            still+=fixed;
        }
        if(tested<2)return Proposal?direct:fg->tile_fg[y/32][x/32]!=0;
        return cost<=1.20f*(local*(1.f/64))+2.5f*tested && cost<0.85f*still+2.0f*tested;
    }
    // When both endpoints do not cover the camera trajectory, a local
    // motion derived at the frame edge may run in the opposite direction.
    // Rejected foreground does not hide or paint anything. It can nominate
    // a tile for an independent check of the available endpoint samples.
    bool confirm_edge(const Job& j,const Plan& plan,const Foreground& f,int x,int y) const{
        return confirm_edge(j,plan,f,x,y,View::Rays(view.model));
    }
    bool confirm_edge(const Job& j,const Plan& plan,const Foreground& f,int x,int y,
                      const View::Rays& rays,bool* visible=nullptr,bool* taper=nullptr) const{
        if(taper)*taper=false;
        if(visible)*visible=false;
        int end=low(H,y+32);
        int cx=x+16,cy=(y+end)/2;
        float u,v;
        View::symmetric(view.model,coord(cx-W/2),coord(cy-H/2),u,v);
        int dx=nearest(u),dy=nearest(v);
        int travel=diff(dx,0)+diff(dy,0);
        if(travel<48)return false;
        auto p=plan.main;
        int drift=diff(p.x,0)+diff(p.y,0);
        int beyond=high(diff(dx,0)-low(cx,W-cx),diff(dy,0)-low(cy,H-cy));
        bool clipped=beyond>=0;
        bool opposing=dx*p.x+dy*p.y<0 && drift>=48 &&
                       diff(dx,p.x)+diff(dy,p.y)>=128;
        // A single short local plan can still miss the camera when
        // it moves beyond the whole search and its 4+2+1 refinement.
        bool single=!view.translation && !plan.dual && !plan.layers && !plan.bracket;
        bool in_range=diff(dx,0)<200 && diff(dy,0)<72;
        bool distant=single && 3*drift<=travel && !in_range;
        if(!opposing && !clipped && !distant)return false;
        // Require a proposal in this tile or at a camera landing. Never
        // use these unconfirmed cells to reject a donor or color a pixel.
        auto touches=[&](int x0,int y0,int need=1){
            for(int v=high(0,y0/8);v<low(eh,(y0+39)/8);v++)
                for(int u=high(0,x0/8);u<low(ew,(x0+39)/8);u++)
                    if(f.mask[v][u] && !--need)return true;
            return false;
        };
        bool direct=touches(x,y);
        // A proposal on an interior tile may be a moving object.
        // Only let a landing nominate the background there.
        if(direct && !clipped){
            if(!opposing)return false;
            distant=false;
        }
        if(!direct && (clipped || (!touches(x-dx/2,y-dy/2) && !touches(x+dx/2,y+dy/2))))return false;
        if(!Project{view,overlay,nullptr,&f}.use<true>(j,plan,x,y,rays,direct))return false;
        struct Cost {
            int n=0,sum=0;
            void add(const uint8_t* from,const uint8_t* to){
                sum+=low(128,diff(*from,*to)+diff(from[1],to[1])+diff(from[2],to[2]));
                n++;
            }
            int mean()const{return (sum+n/2)/n;}
        } still,cam,local;
        bool shared=false;
        int direction=0;
        const int samples=4*(end-y)/8;
        for(int y0=y+6;y0<end;y0+=8)for(int x0=x+6;x0<x+32;x0+=8){
            int at=y0*pitch+4*x0;
            still.add(j.a+at,j.b+at);
            Step step{coord(x0-W/2),coord(y0-H/2),view.model};
            for(int sign=-1;sign<=1;sign+=2){
                auto tap=step.tap(0,float(sign));
                auto add=[&](Cost& cost,int ox,int oy){
                    if(unsigned(x0+ox)>=W || unsigned(y0+oy)>=H)return false;
                    cost.add((sign<0?j.b:j.a)+at,(sign<0?j.a:j.b)+at+ox*4+oy*pitch);
                    return true;
                };
                bool a=add(cam,tap.x+(tap.fx>=8),tap.y+(tap.fy>=8));
                bool b=add(local,p.x*sign,p.y*sign);
                shared|=a && b;
                if(a)direction|=sign<0?1:2;
            }
        }
        if(cam.n<samples/2 || local.n<samples/2)return false;
        int m=cam.mean(),n=local.mean(),s=still.mean();
        // On a wide turn the camera can run a full tile beyond the
        // image. A much shorter local vector can then sample a different
        // part of the scene. Keep the camera if both staying still and
        // the local fit are poor and the camera still explains the
        // visible probes. This does not mask donors or repaint an object.
        if((opposing && s>=72 && n>=72 && m<s && m<n+16) ||
           (clipped && n>=96 && 3*m<2*n) ||
           (beyond>=32 && travel>=128 && 2*drift<=travel && n>=48 && s>=48 && m<s+8))return true;
        // Preserve the existing camera selections exactly. Only
        // newly accepted single trajectories taper at tile borders.
        auto accept=[&](){
            if(taper)*taper=true;
            return true;
        };
        // A good endpoint fit can still pull background through a
        // moving foreground. Confirm the same advantage at halfway.
        // Partial clipping on an occupied tile can be the edge of a
        // moving graphic. Require one unobstructed direction across
        // the entire footprint before changing a direct vote.
        bool clear=!direct || (direction!=3 && cam.n==samples);
        // A stationary graphic can occupy only part of the footprint.
        // Keep the old decision near one, even when a narrow strip of
        // visible background gives an excellent camera residual.
        auto graphic=[&](){
            return overlay && (overlay->region(x,y,true) || overlay->region(x+16,y,true) ||
                (y+16<end && (overlay->region(x,y+16,true) || overlay->region(x+16,y+16,true))));
        };
        // At a boundary a local plan and camera can agree on which
        // endpoint is outside for the entire half step. If neither
        // direct fit improves on staying still, an ordinary local
        // blend may stretch a single edge color over the tile.
        // Keep the local vector only if it beats the camera on the
        // common visible side at both pitches and on most dense taps.
        // At a corner both axes can clip. Require a single border
        // and a full tile of support in the orthogonal direction.
        auto one_side=[](int a,int b,int far,int u,int v,int margin){
            return low(diff(a,0),diff(b,0))>=2*far &&
                   high(diff(u,0),diff(v,0))<=margin;
        };
        if(visible && single && direct && 8*n<7*m && n<96 && n>=s && s>=48 &&
           clear && local.n==samples && !graphic() && diff(dx,p.x)<=4 && diff(dy,p.y)<=4 &&
           (one_side(dx,p.x,low(x+32,W-x),dy,p.y,low(y,H-end)) ||
            one_side(dy,p.y,low(end,H-y),dx,p.x,low(x,W-x-32)))){
            Cost fine_camera,fine_local;
            int sign=direction==1?-1:1,wins=0;
            for(int y0=y+2;y0<end;y0+=4)for(int x0=x+2;x0<x+32;x0+=4){
                Step step{coord(x0-W/2),coord(y0-H/2),view.model};
                auto tap=step.tap(0,float(sign));
                int u=x0+tap.x+(tap.fx>=8),v=y0+tap.y+(tap.fy>=8);
                int px=x0+sign*p.x,py=y0+sign*p.y;
                if(unsigned(u)>=W || unsigned(v)>=H || unsigned(px)>=W || unsigned(py)>=H)
                    return false;
                auto from=(sign<0?j.b:j.a)+y0*pitch+4*x0;
                auto to=sign<0?j.a:j.b;
                int prior=fine_camera.sum-fine_local.sum;
                fine_camera.add(from,to+v*pitch+4*u);
                fine_local.add(from,to+py*pitch+4*px);
                wins+=fine_camera.sum-fine_local.sum>prior+9;
            }
            *visible=2*wins>fine_local.n && 8*fine_local.sum<7*fine_camera.sum;
            if(*visible && taper)*taper=true;
            return false;
        }
        // A single strip of support spans four cells of a tile.
        // One or two cells at a far landing can be a grazing edge.
        if(distant && clear && m<=32 && 3*m<2*n && 3*m<2*s && !graphic() &&
           (direct || touches(x-dx/2,y-dy/2,4) || touches(x+dx/2,y+dy/2,4))){
            Cost across,shorter;
            int ux=(p.x+1)>>1,uy=(p.y+1)>>1;
            for(int y0=y+6;y0<end;y0+=8)for(int x0=x+6;x0<x+32;x0+=8){
                auto pair=[&](Cost& cost,int ax,int ay,int bx,int by){
                    if(unsigned(x0+ax)>=W || unsigned(y0+ay)>=H ||
                       unsigned(x0+bx)>=W || unsigned(y0+by)>=H)return;
                    cost.add(j.a+(y0+ay)*pitch+4*(x0+ax),j.b+(y0+by)*pitch+4*(x0+bx));
                };
                Step step{coord(x0-W/2),coord(y0-H/2),view.model};
                auto a=step.tap(0,-.5f),b=step.tap(0,.5f);
                pair(across,a.x+(a.fx>=8),a.y+(a.fy>=8),b.x+(b.fx>=8),b.y+(b.fy>=8));
                pair(shorter,ux-p.x,uy-p.y,ux,uy);
            }
            // The two paths can be visible in opposite directions
            // at a corner. With no camera midpoints, also require
            // a marked landing and a visible local alternative.
            // Both sides must support movement over a stationary fit.
            if(!across.n && direct && !shared && s>=48 && 8*n<7*s &&
               cam.n==samples && local.n==samples &&
               shorter.n>=samples/2 &&
               (touches(x-dx/2,y-dy/2) || touches(x+dx/2,y+dy/2)))return accept();
            // In the interior, require both comparisons to halve the
            // local residual. At a clipped edge, the visible endpoint
            // alone can be misleading. Demand midpoint agreement within
            // eight levels per color on average.
            if(across.n>=samples/2 && shorter.n>=samples/2){
                int camera=across.mean(),alternative=shorter.mean();
                if(direct?(camera<=24 && 3*camera<2*alternative):
                          (camera<=32 && 2*m<=n && 2*camera<=alternative))return accept();
            }
        }
        // An in-range proposal can lose the local vote on a clipped
        // tile before crossing a full tile width. Require a poor local
        // fit and a clear color advantage over one unambiguous path.
        bool short_path=clipped && single && in_range &&
                        n>=96 && 8*m<7*n && !graphic();
        return short_path && travel>=128 && 2*drift<=travel && s>=48 && m<s+8 && accept();
    }
    // An independently moving shape can hide one background donor.
    // Never change the camera vote or enlarge the foreground paint mask
    // for this. Correct the visible background only when one camera
    // landing can be explained by the verified object, and the other
    // cannot. Leave uncertain target pixels and screen graphics alone.
    void expose(const Job& j,int count,int task,const Foreground& f) const{
        if(acceleration)return;
        const int row=task/(nx/group),first=task%(nx/group)*group;
        const int dx=f.reveal_x,dy=f.reveal_y;
        const int y=row*32,end=low(H,y+32);
        const int pad=1+high(8,high(diff(dx,0),diff(dy,0)));
        if(y<pad || end+pad>H)return;
        for(int tx=first;tx<first+group;tx++){
            if(!f.tile_fg[row][tx] && !f.tile_halo[row][tx])continue;
            const int x=tx*32;
            if(x<pad || x+32+pad>W)continue;
            if(overlay && (overlay->region(x,y,true) || overlay->region(x+16,y,true) ||
                           overlay->region(x,y+16,true) || overlay->region(x+16,y+16,true)))continue;
            Step step{coord(x+16-W/2),coord((y+end)/2-H/2),view.model};
            for(int k=0;k<count;k++){
                float t=j.schedule.time(count,k);
                auto l=step.tap(x,-t),r=step.tap(x,1-t);
                auto valid=[&](Offset q){
                    return q.x>=pad && q.x+32+pad<=W && q.y+y>=pad && q.y+end+pad<=H;
                };
                if(!valid(l) || !valid(r))continue;
                // Don't pull screen lettering into a newly revealed
                // background. A bilinear donor covers at most three
                // 16-pixel columns and three rows of the overlay map.
                auto graphic=[&](Offset q){
                    int first=q.x&~15,top=(y+q.y)&~15;
                    for(int v=top;v<end+q.y+(q.fy!=0);v+=16)
                        for(int u=first;u<q.x+32+(q.fx!=0);u+=16)
                            if(overlay->region(u,v))return true;
                    return false;
                };
                const bool protect=overlay && (graphic(l) || graphic(r));
                auto held=[&](Offset q,int row){
                    // The detector owns four-pixel cells. Include every
                    // texel of a fractional tap, even over a cell edge.
                    uint64_t mask=0;
                    int y=row+q.y;
                    for(int i=0;i<9;i++){
                        int x=q.x+4*i;
                        if(overlay->includes(x,y) || (q.fy && (y&3)==3 && overlay->includes(x,y+1)))
                            mask|=uint64_t(15)<<(4*i);
                    }
                    if(q.fx)mask|=mask>>1;
                    return uint32_t(mask>>(q.x&3));
                };
                const int ax=l.x+(l.fx>=8),ay=l.y+(l.fy>=8);
                const int bx=r.x+(r.fx>=8),by=r.y+(r.fy>=8);
                const int object=dx*4+dy*pitch;
                const int off=4*(x+nearest(-dx*t))+pitch*nearest(-dy*t);
                // Up to five consecutive cells overlap a 32-pixel span.
                auto covered=[&](int u,int v){
                    uint64_t mask=0;
                    for(int i=0;i<5;i++)if(f.mask[v/8][u/8+i])mask|=uint64_t(255)<<(8*i);
                    return uint32_t(mask>>(u&7));
                };
                uint32_t early=0,late=0,blocked_a=0,blocked_b=0;
#ifdef __hexagon__
                auto residual=[&](int row){
                    int at=row*pitch+off;
                    return sad(load(j.a+at),load(j.b+at+object));
                };
                V previous=residual(y-1),current=residual(y);
#endif
                for(int v=y;v<end;v++){
                    if(v==y || !((v+ay)&7))early=covered(ax,v+ay);
                    if(v==y || !((v+by)&7))late=covered(bx,v+by);
                    if(protect){
                        auto refresh=[&](Offset q){
                            int y=(v+q.y)&3;
                            return v==row*32 || !y || (y==3 && q.fy);
                        };
                        if(refresh(l))blocked_a=held(l,v);
                        if(refresh(r))blocked_b=held(r,v);
                    }
                    uint32_t free_ink=~(blocked_a|blocked_b);
                    int base=v*pitch+4*x;
                    auto a=j.a+(v+ay)*pitch+4*ax,b=j.b+(v+by)*pitch+4*bx;
                    auto next_a=j.b+(v+ay)*pitch+4*ax+object;
                    auto last_b=j.a+(v+by)*pitch+4*bx-object;
                    auto out=j.output(k)+base;
#ifdef __hexagon__
                    V next=residual(v+1);
                    V motion=Q6_Vw_vmin_VwVw(current,Q6_Vw_vmin_VwVw(previous,next));
                    previous=current;current=next;
                    if(!((early|late)&free_ink))continue;
                    motion=Q6_Vw_vmin_VwVw(motion,Q6_Vw_vmin_VwVw(Q6_V_vror_VR(motion,4),Q6_V_vror_VR(motion,124)));
                    auto gt=[](V a,int b){return Q6_Q_vcmp_gt_VwVw(a,Q6_V_vsplat_R(b));};
                    V p=load(a),q=load(b),sa=sad(p,load(next_a)),sb=sad(q,load(last_b));
                    auto hidden=[](uint32_t bits,V l,V r){
                        auto yes=Q6_Q_vcmp_gt_VwVw(r,Q6_V_vsplat_R(35));
                        auto no=Q6_Q_vcmp_gt_VwVw(l,Q6_V_vsplat_R(18));
                        return Q6_Q_and_QQn(Q6_Q_and_QQ(Foreground::mask_pred(bits&0x7ffffffeu),yes),no);
                    };
                    auto left=hidden(early&free_ink,sa,sb),right=hidden(late&free_ink,sb,sa);
                    auto select=Q6_Q_and_QQ(Q6_Q_or_QQ(left,right),gt(motion,47));
                    select=Q6_Q_and_QQ(select,gt(sad(p,q),36));
                    select=Q6_Q_and_QQ(select,gt(sad(load(j.a+base),load(j.b+base)),11));
                    V clear=Q6_V_vmux_QVV(left,r.read(j.b,v,H-1),l.read(j.a,v,H-1));
                    *reinterpret_cast<V*>(out)=Q6_V_vmux_QVV(select,clear,load(out));
#else
                    auto difference=[](const uint8_t* p,const uint8_t* q){
                        int s=0;
                        for(int c=0;c<4;c++)s+=diff(p[c],q[c]);
                        return s;
                    };
                    // Keep one pixel of margin on either side of the
                    // vector. Do not accept a target if the object can
                    // explain any pixel of its 3x3 neighborhood.
                    for(auto bits=(early|late)&free_ink&0x7ffffffeu;bits;bits&=bits-1){
                        int i=__builtin_ctz(bits),p=4*i;
                        int sa=difference(a+p,next_a+p),sb=difference(b+p,last_b+p);
                        bool left=(early>>i&1) && sa<=18 && sb>=36;
                        bool right=(late>>i&1) && sb<=18 && sa>=36;
                        if(!(left||right) || difference(a+p,b+p)<=36 ||
                           difference(j.a+base+p,j.b+base+p)<12)continue;
                        bool free=true;
                        for(int u=v-1;u<=v+1 && free;u++)for(int z=p-4;z<=p+4;z+=4){
                            int at=u*pitch+off+z;
                            if(difference(j.a+at,j.b+at+object)<48)free=false;
                        }
                        if(free)for(int c=0;c<4;c++)
                            out[p+c]=uint8_t((left?r:l).read(left?j.b:j.a,v,H-1,i,c));
                    }
#endif
                }
            }
        }
    }
    // Whole-frame projection can skip the fine field and both votes.
    // Require a large residual reduction versus both the original
    // pixels and the best flat explanation. The restricted models
    // have fewer degrees of freedom than the general fit.
    // The rotation seed ties the two perspective terms together.
    // On a shallower turn, translation and changing scale may leave
    // visible residual motion. Try the ordinary eight-coefficient
    // field only after a strong, continuous rotation. The trial
    // cannot create a guide, rescue a cut or displace a weak fit.
    template<class Run>
    static int relax(const Job& j,View& v,Run run){
        if(v.partial || !v.valid || !v.continuity || !v.model.twist || !Project{v}.strong())return 0;
        const auto& p=v.model.p;
        float shift=p[0]*p[0]+p[1]*p[1],radial=p[0]*p[4]+p[1]*p[5];
        if(!(shift>=1 && radial>0 && radial<5*shift))return 0;
        View trial=v;
        auto& m=trial.model;
        m.twist=false;m.rotation={};
        float bend=(radial+p[3]*p[3])*(1.f/(W*W));
        if(!(bend>0 && bend<.19f))return 0;
        float scale=1.f/(1.f-bend);
        for(float& c:m.p)c*=scale;
        View::Batch b{j,m};
        Settled<8> track;
        for(int i=0;i<12;i++){
            // The rotation this starts from already fits. Tighten the
            // weights at once.
            b.k=i<2?i+1:i+1;
            int rc=run(View::Batch::adjust,&b,View::jobs);if(rc)return rc;
            View::Model d;
            if(!b.sum().solve(d,1.f,true))return 0;
            for(int k=0;k<8;k++)m.p[k]+=.8f*d.p[k];
            if(!m.legal(false,true))return 0;
            if(i && track.add(m.p)){track.mean(m.p);break;}
        }
        for(auto& c:m.p)c=nearest(128*c)*(1.f/128);
        if(m.flat() || !m.legal(false,true))return 0;
        b.u=m.p[0];b.v=m.p[1];
        int rc=run(View::Batch::validate,&b,View::jobs);if(rc)return rc;
        if(!trial.accept(b) || !trial.continuity || !Project{trial}.strong() ||
           trial.ratio>.92f*v.ratio || trial.relative>.95f*v.relative)return 0;

        // The rotation renderer clips invisible rays for the signed
        // Q4 guide. Keep that model if an unconstrained trial exceeds
        // the record range, even at the outermost tile centers.
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            Step s(coord(x*32+16-W/2),coord(y*32+16-H/2),m);
            auto d=s.tap(0,-1);
            int u=16*d.x+d.fx,w=16*d.y+d.fy;
            if(u < -32768 || u > 32767 || w < -32768 || w > 32767)return 0;
        }
        v=trial;
        return 0;
    }
    bool consistent()const{
        return view.continuity && view.ratio<.45f && view.relative<.67f;
    }
    bool strong()const{
        // With independently moving objects a plausible fit can
        // still be a poor replacement for the entire local field.
        if(view.partial)return true;
        if(view.paired)return consistent();
        if(view.ratio<.27f && view.relative<.46f)return true;
        if(view.ratio<.20f && view.relative<.52f)return true;
        if(view.model.shape && view.ratio<.245f && view.relative<.56f)return true;
        bool pitch=view.model.shape==View::Model::Pitch;
        return (view.model.shape==View::Model::Perspective || pitch) && absf(view.model.p[pitch?5:4])>=100 &&
               view.ratio<.36f && view.relative<.55f;
    }
    void render(const Job& j,const Job* source,int count,int k)const{
        int row=k/(nx/group),i0=k%(nx/group)*group;
        fixed::Map<group> panel;
        panel.make(*j.s,i0,row);
        draw(j,source,nullptr,count,k);
        int y=row*32-j.first_row;
        if(count==1)fixed::restore<1>(j,panel,i0,y);
        if(count==2)fixed::restore<2>(j,panel,i0,y);
        if(count==3)fixed::restore<3>(j,panel,i0,y);
    }
    // Approximate the displacement change across half a tile on each
    // axis. Use the fitted projection, including cross-axis curvature.
    // Estimate both rates once per tile, shared by all output phases.
    struct Density {
        int width,height;
        static Density choose(const View::Model& m,float x,float y){
            const auto p=m.p;
            float rx,ry;
            if(m.shape==View::Model::Depth){
                float ax=p[4]+(x>0?p[6]:-p[6]),ay=p[5]+(y>0?p[7]:-p[7]);
                float s=p[2]+ax*x+ay*y;
                rx=32.f/W*(absf(s+ax*x)+absf(p[3]+ax*y));
                ry=32.f/W*(absf(-p[3]+ay*x)+absf(s+ay*y));
            }else if(m.shape==View::Model::Equidistant){
                // A short central difference also captures the radial
                // correction away from the optical center.
                float u,v,a,b;
                m.at(x-.03125f,y,u,v);m.at(x+.03125f,y,a,b);
                rx=512.f/W*(absf(a-u)+absf(b-v));
                m.at(x,y-.03125f,u,v);m.at(x,y+.03125f,a,b);
                ry=512.f/W*(absf(a-u)+absf(b-v));
            }else if(m.shape==View::Model::Pitch){
                float q=32.f/W*absf(p[5]);
                rx=q*absf(y);
                ry=q*(absf(x)+2*absf(y));
            }else if(m.shape){
                float q=32.f/W*absf(p[4]);
                float z=m.shape==View::Model::Panini?2.f:1.f;
                rx=q*(2*absf(x)+z*absf(y));
                ry=q*z*absf(x);
            }else{
                float a=p[5]+p[7],b=p[4]+p[6];
                rx=32.f/W*(absf(p[2]+2*p[4]*x+a*y)+absf(p[3]+b*y-2*p[7]*x));
                ry=32.f/W*(absf(-p[3]+a*x-2*p[6]*y)+absf(p[2]+b*x+2*p[5]*y));
            }
            return {rx>1.05f?8:rx>.5f?16:32,ry>=1.8f?4:ry>=.55f?8:16};
        }
    };
    // The four sub-strips share a destination vector. Use the full
    // resident frames for the whole vector if any sample escapes a
    // cached band. Apply the visibility rules independently at borders.
    // The original strip decision still takes priority. On an
    // ambiguous strip a near or exact hit enables per-pixel checks
    // only for the flagged inputs. The band bounds stay unchanged.
    bool has_mask()const{return overlay || hud_state || (fg && fg->active);}
    // The four samples of a strip lie between its first and last one,
    // to a pixel or so. If no silhouette is in or next to any tile
    // they can touch, no sample needs a look of its own. Most of the
    // image is like this, and the looks cost as much as the pixels.
    // The four monotone displacements lie between the first and last.
    // At most 12 pixels separate a lane center from the tile center.
    // Allow another 3 for the displacement and 1 for rounding. Even
    // the extended overlay check then stays within a one-tile halo.
    bool unmasked(int y,const Offset& a,const Offset& b)const{
        if(diff(a.x,b.x)>6 || diff(a.y,b.y)>12)return false;
        int px=16+((a.x+b.x)>>1),py=y+((a.y+b.y)>>1);
        const auto* grid=panel?panel:fg->tile_near;
        return grid[bound(py,H-1)>>5][bound(px,W-1)>>5]==Foreground::joined;
    }
    bool clear_hud_span(int y,const Offset& a,const Offset& b)const{
        if(!hud_state)return true;
        if(diff(a.x,b.x)>6 || diff(a.y,b.y)>12)return false;
        int px=16+((a.x+b.x)>>1),py=y+((a.y+b.y)>>1);
        return !(hud_state->hud_tile[bound(py,H-1)>>5][bound(px,W-1)>>5]&2);
    }
    bool clear(int row,int end,const Quarters& l,const Quarters& r)const{
        const int y=(row+end)/2;
        if(!clear_hud_span(y,l.tap[0],l.tap[3]) || !clear_hud_span(y,r.tap[0],r.tap[3]))return false;
        if(overlay){
            return (panel || (fg && fg->active && !fg->paint_only)) &&
                   unmasked(y,l.tap[0],l.tap[3]) && unmasked(y,r.tap[0],r.tap[3]);
        }
        if(!fg || !fg->active)return true;
        auto far=[&](const Quarters& q){
            const auto &a=q.tap[0],&b=q.tap[3];
            const int x0=a.x+4,x1=b.x+28,y0=y+a.y,y1=y+b.y;
            if(diff(x0,x1)>32 || diff(y0,y1)>32)return false;
            return !(fg->near_pixel(x0,y0) || fg->near_pixel(x1,y1) ||
                     fg->near_pixel(x0,y1) || fg->near_pixel(x1,y0));
        };
        return far(l) && far(r);
    }
    template<bool fixed_only=false>
    int visible_pair(int row,int end,int ox,Offset& a,Offset& b,bool repair)const{
        const int y=(row+end)/2;
        const int ya=end-row>4?row+1:y,yb=end-row>4?end-2:y;
        auto test=[&](Offset v,bool& from_fg,bool later){
            int x=v.x+ox+(v.fx>=8),z=y+v.y+(v.fy>=8);
            if constexpr(fixed_only){
                from_fg=false;
                return overlay->region(x,z);
            }
            // A joined tile records the true neighborhood of both masks.
            // In narrower tests the two donors often land on opposite
            // sides of the silhouette. Only visit the masks marked here.
            unsigned near=fg && fg->active && !fg->paint_only ?
                fg->tile_near[bound(z,H-1)>>5][bound(x,W-1)>>5]:0;
            bool graphic=overlay && (!(near&Foreground::joined) || (near&Foreground::nearby_graphic));
            auto ov=graphic?overlay->region(x,z,repair && extra):fixed::Overlay::Empty;
            if(ov==fixed::Overlay::Held){from_fg=false;return ov;}
            if(hud_state && ov==fixed::Overlay::Empty && unsigned(x)<unsigned(W) && unsigned(z)<unsigned(H)){
                if(hud_state->hud_tile[z>>5][x>>5]&2){
                    int cx=x>>3,cy=z>>3;
                    if(hud_state->hud_active[cy][cx] ||
                       (cx>0 && hud_state->hud_active[cy][cx-1]) ||
                       (cx+1<ew && hud_state->hud_active[cy][cx+1]))
                        ov=fixed::Overlay::Nearby;
                }
            }
            auto fm=fixed::Overlay::Empty;
            // The four places below lie within 8 pixels of this one.
            static_assert(32/4>=8);
            if(near&(Foreground::joined-1)){
                int dy=v.y+(v.fy>=8);
#ifdef __hexagon__
                fm=fg->corners(x,ya+dy,yb+dy,later);
#else
                auto take=[&](int px,int py){
                    auto r=fg->region(px,py,later);
                    if(r>fm)fm=r;
                };
                take(x-3,ya+dy);take(x+3,ya+dy);
                if(yb!=ya){take(x-3,yb+dy);take(x+3,yb+dy);}
#endif
            }
            from_fg=fm>ov;
            return fm>ov?fm:ov;
        };
        bool fg_l=false,fg_r=false;
        auto left=test(a,fg_l,false),right=test(b,fg_r,true);
        if(!left && !right)return 0;
        bool l=left==fixed::Overlay::Held,r=right==fixed::Overlay::Held;
        if(l && !r && b.interior(row,end,H-1)){a=Offset(-32,0,0);return Replaced;}
        if(r && !l && a.interior(row,end,H-1)){b=Offset(-32,0,0);return Replaced;}
        if(!repair)return 0;
        return (left?CheckA:0)|(right?CheckB:0)|((!fixed_only && (extra||fg_l||fg_r))?Extended:0);
    }
    void four(const Job& window,const Job* source,int x,int y,int end,
              int slot,int part,const Quarters& left,const Quarters& right)const{
        if(!has_mask() || clear(y,end,left,right))return quarter_strip(window,source,x,y,end,slot,part,left,right);
        // Replacing a projected source with an off-screen sentinel
        // invalidates the monotonic bound used by quarter_strip. Check
        // every pair independently if any of the four sources is hidden.
        auto a=left,b=right;
        int masked=0,risk[4];
        for(int i=0;i<4;i++){
            if(window.mode>=70 && overlay && !fg && !extra && !hud_state)
                risk[i]=visible_pair<true>(y,end,8*i+4,a.tap[i],b.tap[i],true);
            else risk[i]=visible_pair(y,end,8*i+4,a.tap[i],b.tap[i],window.mode>=65);
            masked|=risk[i];
        }
        if(masked){
#ifdef __hexagon__
            // Test the original, monotone trajectories before interpreting
            // a visibility replacement as a donor selection.
            if(window.mode>=70 && left.interior(y,end,H-1) && right.interior(y,end,H-1)){
                const int first=window.first_row;
                bool here=left.local(y,end,first) && right.local(y,end,first);
                const Job& j=source && !here?*source:window;
                for(int i=0;i<4;i++)if(risk[i]==Replaced)risk[i]=a.tap[i].x<0?UseB:UseA;
                return recover_four(j,x,y-j.first_row,end-j.first_row,slot,part,left,right,risk,masked);
            }
#endif
            for(int i=0;i<4;i++){
                auto& l=a.tap[i];auto& r=b.tap[i];
                bool here=l.local(y,end,window.first_row) && r.local(y,end,window.first_row);
                write(source && !here?*source:window,x,y,end,slot,part,l,r,8*i,8,false,risk[i]);
            }
            return;
        }
        quarter_strip(window,source,x,y,end,slot,part,left,right);
    }
    static void quarter_strip(const Job& window,const Job* source,int x,int y,int end,
                              int slot,int part,const Quarters& a,const Quarters& b){
        const int first=window.first_row;
        bool external=source && !(a.local(y,end,first) && b.local(y,end,first));
        const Job& j=external?*source:window;
#ifdef __hexagon__
        const int row=y-j.first_row,stop=end-j.first_row;
        bool left=a.interior(y,end,H-1),right=b.interior(y,end,H-1);
        if(left && right)return quarters(j,x,row,stop,slot,part,a,b);
        if(left && b.outside(y,end,H-1))
            return single(j,x,row,stop,slot,QuarterRows(j.a,row,a));
        if(right && a.outside(y,end,H-1))
            return single(j,x,row,stop,slot,QuarterRows(j.b,row,b));
        fringe<4>(j,x,row,stop,slot,part,a.tap,b.tap,0,j.mode>=60);
#else
        for(int i=0;i<4;i++)
            write(j,x,y,end,slot,part,a.tap[i],b.tap[i],8*i,8);
#endif
    }
    // In yaw the horizontal component depends only on x. Both
    // the vertical component and its derivative are linear in y.
    // Evaluate them at unit y and share the slope through the tile.
    struct Column {
        int dx;
        float scale;
        Column(const Step& step,float t) {
            const float r=step.rate(t);
            dx=nearest(r*(step.u+t*step.du));
            scale=r*(step.v+t*step.dv);
        }
        int shift(float y)const{return nearest(scale*y);}
    };
    struct Arc {
        Column a,b;
        Four x;
        Arc(const Step& l,const Step& r,float t,int base):a(l,t),b(r,t),
            x(16*base+a.dx,16*base+b.dx){}
        Quarters taps(float y)const{
            Four v(a.shift(y),b.shift(y));
            return {{x.at(0,v),x.at(1,v),x.at(2,v),x.at(3,v)}};
        }
    };
    void column(const Job& window,const Job* source,int count,int x,int y,int end,int height) const{
        Step left{coord(x+8-W/2),1,view.model};
        Step right{coord(x+24-W/2),1,view.model};
        for(int slot=0;slot<count;slot++){
            float t=window.schedule.time(count,slot);
            int part=phase(window,count,slot);
            Arc a(left,right,-t,x),b(left,right,1-t,x);
            for(int v=y;v<end;v+=height){
                int h=low(height,end-v);
                float cy=coord(v+h/2-H/2);
                four(window,source,x,v,v+h,slot,part,a.taps(cy),b.taps(cy));
            }
        }
    }
    bool clear_pair(int y,int end,bool narrow,Offset a,Offset b,Offset c,Offset d)const{
        int mid=(y+end)/2;
        if(!clear_hud_span(mid,a,narrow?c:a) || !clear_hud_span(mid,b,narrow?d:b))return false;
        if(overlay){
            return (panel || (fg && fg->active && !fg->paint_only)) &&
                   unmasked(mid,a,narrow?c:a) && unmasked(mid,b,narrow?d:b);
        }
        return !fg || !fg->active;
    }
    void pair_lines(const Job& window,const Job* source,int x,int y,int end,int slot,int part,bool narrow,
                    Offset a,Offset b,Offset c,Offset d)const{
        int risk=0,other=0;
        // A rejected foreground leaves only stationary display bits.
        // A narrow or wide view may need extra neighbors.
        if(window.mode>=70 && overlay && !fg && !extra && !hud_state){
            if(!panel || !clear_pair(y,end,narrow,a,b,c,d)){
                risk=visible_pair<true>(y,end,narrow?8:16,a,b,true);
                if(narrow)other=visible_pair<true>(y,end,24,c,d,true);
            }
        }else if(has_mask() && !clear_pair(y,end,narrow,a,b,c,d)){
            risk=visible_pair(y,end,narrow?8:16,a,b,window.mode>=65);
            if(narrow)other=visible_pair(y,end,24,c,d,window.mode>=65);
        }
        // The camera can reach far outside the usual motion limits.
        // Use the resident originals if any tap escapes this window.
        auto fits=[&](const Offset& v){return v.local(y,end,window.first_row);};
        bool external=source && !(fits(a) && fits(b) && (!narrow || (fits(c) && fits(d))));
        const Job& j=external?*source:window;
#ifdef __hexagon__
        // Both halves may have different visibility. Route wholly interior
        // donors through one masked vector, including when one was replaced.
        if(narrow && (risk|other) && window.mode>=70){
            auto safe=[](Offset& l,Offset& r,int flags){
                if(flags!=Replaced)return flags;
                if(l.x<0){l=r;return int(UseB);}
                r=l;return int(UseA);
            };
            Offset l=a,r=b,u=c,v=d;
            int lo=safe(l,r,risk),hi=safe(u,v,other);
            if(l.interior(y,end,H-1) && r.interior(y,end,H-1) &&
               u.interior(y,end,H-1) && v.interior(y,end,H-1)){
                int masks[4]={lo,lo,hi,hi};
                return restore_rows<HalfQuarters>(j,x,y-j.first_row,end-j.first_row,slot,part,
                                                  Quarters{{l,l,u,u}},Quarters{{r,r,v,v}},masks,risk|other);
            }
        }
        if(narrow && !risk && !other && a.interior(y,end,H-1) && b.interior(y,end,H-1) &&
           c.interior(y,end,H-1) && d.interior(y,end,H-1)){
            paired(j,x,y-j.first_row,end-j.first_row,slot,part,a,b,c,d);
            return;
        }
        if(narrow && !risk && !other){
            // When the same endpoint is invisible on both halves, the
            // general fringe path would discard every one of its samples.
            // Keep the visible halves' independent positions and weights.
            // Each unaligned read still needs all 32 pixels in the image.
            if(j.mode>=70){
                const int row=y-j.first_row,stop=end-j.first_row;
                if(a.outside(y,end,H-1) && c.outside(y,end,H-1) &&
                   b.interior(y,end,H-1) && d.interior(y,end,H-1))
                    return single(j,x,row,stop,slot,HalfRows(j.b,row,b,d));
                if(b.outside(y,end,H-1) && d.outside(y,end,H-1) &&
                   a.interior(y,end,H-1) && c.interior(y,end,H-1))
                    return single(j,x,row,stop,slot,HalfRows(j.a,row,a,c));
            }
            const Offset l[2]={a,c},r[2]={b,d};
            fringe<2>(j,x,y-j.first_row,end-j.first_row,slot,part,l,r,0,j.mode>=60);
            return;
        }
#endif
        // On HVX the first call writes a full vector. An optional
        // second call replaces its upper half within this same task.
        write(j,x,y,end,slot,part,a,b,0,narrow?16:32,false,risk);
        if(narrow)write(j,x,y,end,slot,part,c,d,16,16,false,other);
    }
    // During pitch a row has one vertical shift and a horizontal
    // shift proportional to x. All columns in it share the rate.
    struct Pitch {
        float u,du,v,k,theta;
        Pitch(float y,const View::Model& m){
            float a=m.p[5];
            u=y*a;du=m.p[1]*a/W;
            v=m.p[1]+y*u;
            k=2.f/W*u;theta=4.f/(W*W)*(a*m.p[1]);
        }
        // The projective denominator depends on y only. Substituting
        // u = xyq and v = ty + yyq in Step gives du = x*ty*q/W, dv = 0.
        struct Tap {
            float coeff;
            int y;
            int column(int base,float col)const{return 16*base+nearest(coeff*col);}
            Offset at(int base,float col)const{return Offset::parts(Offset::smooth(column(base,col)),y);}
            Quarters four(int base,float l,float r)const{
                Four u(column(base,l),column(base,r));
                return {{Offset::parts(u.z[0],y),Offset::parts(u.z[1],y),
                          Offset::parts(u.z[2],y),Offset::parts(u.z[3],y)}};
            }
        };
        Tap tap(float t)const{
            float rate=Step::multiply(t,k,theta);
            return {rate*(u+t*du),Offset::smooth(nearest(rate*v))};
        }
    };
    struct PitchSteps {
        struct Row {Pitch::Tap a,b;};
        // One instance per draw task. The model, output schedule and
        // tile row stay fixed. Only the vertical interval affects this
        // table as the sampling density changes from tile to tile.
        int spacing=0;
        Row cache[32/4][outputs];
        void prepare(const Job& window,const View::Model& m,int count,int y,int end,int height){
            if(spacing==height)return;
            spacing=height;
            int row=0;
            for(int v=y;v<end;v+=height,row++){
                int h=low(height,end-v);
                Pitch line(coord(v+h/2-H/2),m);
                for(int slot=0;slot<count;slot++){
                    float t=window.schedule.time(count,slot);
                    cache[row][slot]={line.tap(-t),line.tap(1-t)};
                }
            }
        }
    };
    void pitch_tile(const Job& window,const Job* source,int count,int x,int y,int last,
                    Density grid,PitchSteps& steps)const{
        bool narrow=grid.width<32;
        float left=coord(x+(narrow?8:16)-W/2),right=coord(x+24-W/2);
        steps.prepare(window,view.model,count,y,last,grid.height);
        int row=0;
        for(int v=y;v<last;v+=grid.height,row++)for(int slot=0;slot<count;slot++){
            const auto& pair=steps.cache[row][slot];
            int end=low(last,v+grid.height);
            int part=phase(window,count,slot);
            if(grid.width==8){
                four(window,source,x,v,end,slot,part,pair.a.four(x,left,right),pair.b.four(x,left,right));
            }else{
                auto a=pair.a.at(x,left),b=pair.b.at(x,left);
                auto c=narrow?pair.a.at(x,right):a,d=narrow?pair.b.at(x,right):b;
                pair_lines(window,source,x,v,end,slot,part,narrow,a,b,c,d);
            }
        }
    }
    struct Times { View::Model::Interval a,b; };
    // Fractional drift within a projected eight-pixel strip.
    // The integer taps stay in the original four neighborhoods.
    // Both slopes are in sixteenths over a 16-pixel baseline.
    struct Slope {
        int u,v;
        static int clamp(int a){return low(256,high(-256,a));}
        static Slope between(Offset a,Offset b){
            return {clamp(16*(b.x-a.x)+b.fx-a.fx),clamp(16*(b.y-a.y)+b.fy-a.fy)};
        }
    };
#ifdef __hexagon__
    struct alignas(128) Ramp {
        int16_t pos[64]{};
        uint16_t table[64]{};
        constexpr Ramp(){
            for(int i=0;i<64;i++)pos[i]=(i&14)-7;
            for(int i=0;i<=16;i++)table[i]=Offset::smooth(i);
        }
    };
    // Each word carries horizontal and vertical phase in signed
    // halfwords. The lower source row is reused as the next upper
    // row, so evaluate its horizontal phase a line ahead. The
    // vertical weight belongs to the midpoint between those rows.
    static const Ramp& ramp(){
        static constexpr Ramp table{};
        return table;
    }
    struct Inclined {
        QuarterRows rows;
        V acc,step,fy;
        static int pack(int a,int b){return int(unsigned(a&65535)|(unsigned(b)<<16));}
        static V pair(int a,int b){return Q6_V_vsplat_R(pack(a,b));}
        Inclined(const uint8_t* src,int row,int height,const Quarters& q,Slope dx,Slope dy):rows(src,row,q){
            auto line=[&](const Offset& z){
                return pair(32*z.fx+16-dy.u*height,32*z.fy+16-dy.v*(height+1));
            };
            auto p=q.tap;
            V centers=select<16>(select<8>(line(p[0]),line(p[1])),select<24>(line(p[2]),line(p[3])));
            V tilt=Q6_Vh_vmpyi_VhVh(*reinterpret_cast<const V*>(ramp().pos),pair(dx.u,dx.v));
            acc=Q6_Vh_vadd_VhVh(centers,tilt);
            step=pair(2*dy.u,2*dy.v);
        }
        V next(int delta){
            V i=Q6_Vh_vasr_VhR(acc,5);
            acc=Q6_Vh_vadd_VhVh(acc,step);
            i=Q6_Vh_vmax_VhVh(Q6_V_vzero(),Q6_Vh_vmin_VhVh(i,Q6_Vh_vsplat_R(16)));
            V w=Q6_Vb_vlut32_VbVbR(i,*reinterpret_cast<const V*>(ramp().table),0);
            rows.fx=Q6_V_vdelta_VV(w,Q6_V_vsplat_R(0x03020100));
            fy=Q6_V_vdelta_VV(w,Q6_V_vsplat_R(0x01000302));
            return rows.next(delta);
        }
    };
#endif
    void slant(const Job& window,const Job* source,int x,int y,int end,int slot,int part,
               Offset a,Offset b,Offset c,Offset d,Slope da,Slope db)const{
        auto l=Quarters::from(a,c,false),r=Quarters::from(b,d,false);
        bool left=l.interior(y,end,H-1),right=r.interior(y,end,H-1);
        bool fast=(left && right) || (left && r.outside(y,end,H-1)) ||
                  (right && l.outside(y,end,H-1));
        const bool look=has_mask() && !clear(y,end,l,r);
        if(fast && look){
            for(int i=0;i<4;i++){
                auto u=l.tap[i],v=r.tap[i];u.sharpen();v.sharpen();
                if(visible_pair(y,end,8*i+4,u,v,window.mode>=65)){fast=false;break;}
            }
        }
        if(!fast)
            return four(window,source,x,y,end,slot,part,Quarters::from(a,c),Quarters::from(b,d));
        int first=window.first_row;
        bool external=source && !(l.local(y,end,first)&&r.local(y,end,first));
        const Job& j=external?*source:window;
        auto u=Slope::between(a,c),v=Slope::between(b,d);
        int n=end-y;
#ifdef __hexagon__
        int row=y-j.first_row,stop=end-j.first_row;
        if(left && right)return resample(j,x,row,stop,slot,part,
            Inclined(j.a,row,n,l,u,da),Inclined(j.b,row,n,r,v,db));
        if(left)return single(j,x,row,stop,slot,Inclined(j.a,row,n,l,u,da));
        return single(j,x,row,stop,slot,Inclined(j.b,row,n,r,v,db));
#else
        for(int k=0;k<32;k++)for(int z=y;z<end;z++){
            auto shift=[&](Offset h,Slope p,Slope q){
                int i=2*(k&7)-7,t=2*(z-y)-n;
                auto f=[](int a,int b){return Offset::smooth(high(0,low(16,a+((b+16)>>5))));};
                h.lastx=f(h.fx,p.u*i+q.u*(t+2));
                h.fx=f(h.fx,p.u*i+q.u*t);
                h.fy=f(h.fy,p.v*i+q.v*(t+1));
                return h;
            };
            auto p=shift(l.tap[k>>3],u,da),q=shift(r.tap[k>>3],v,db);
            write(j,x,z,z+1,slot,part,p,q,k,1);
        }
#endif
    }
    void angled(const Job& window,const Job* source,int count,int x,int y,int end,
                float cx,float cy,int rows,const Times* times)const{
        Step top{cx,cy-16.f/W,view.model},bottom{cx,cy+16.f/W,view.model};
        Slope da[outputs],db[outputs];
        for(int k=0;k<count;k++){
            auto calc=[&](View::Model::Interval t){
                return Slope::between(top.travel(x,t),bottom.travel(x,t));};
            da[k]=calc(times[k].a);db[k]=calc(times[k].b);
        }
        for(int j=y;j<end;j+=rows){
            int stop=low(end,j+rows);
            float mid=(j+stop-H)*(1.f/W);
            Step left{coord(x+8-W/2),mid,view.model};
            Step right{coord(x+24-W/2),mid,view.model};
            for(int k=0;k<count;k++){
                slant(window,source,x,j,stop,k,phase(window,count,k),
                     left.travel(x,times[k].a),left.travel(x,times[k].b),
                     right.travel(x,times[k].a),right.travel(x,times[k].b),da[k],db[k]);
            }
        }
    }
    void bow(float t,float x,float y,Offset& l,Offset& r)const{
        float gain=8*t*(1-t),u,v;
        acceleration->change.at(x,y,u,v);
        int dx=nearest(u*gain),dy=nearest(v*gain);
        l=Offset(0,16*l.x+l.fx+dx,16*l.y+l.fy+dy);
        r=Offset(0,16*r.x+r.fx+dx,16*r.y+r.fy+dy);
    }
    template<bool simple=false>
    void strip_pair(const Job& window,const Job* source,int count,int x,int y,
                    int end,int height,bool narrow,bool full,bool quarter=false,
                    const Times* angles=nullptr) const{
        if constexpr(simple)narrow=true;
        float cy=coord(y+height/2-H/2);
        Step left{coord(x+(narrow?8:16)-W/2),cy,view.model,simple};
        Step right=narrow?Step{coord(x+24-W/2),cy,view.model,simple}:left;
        for(int slot=0;slot<count;slot++){
            float t=window.schedule.time(count,slot);
            int part=phase(window,count,slot);
            auto at=[&](const Step& s,float u){
                if constexpr(simple){
                    auto d=s.straight(u);
                    return Offset{x,nearest(d.u),nearest(d.v)};
                }
                return s.tap(x,u);
            };
            auto a=angles?left.travel(x,angles[slot].a):at(left,-t);
            auto b=angles?left.travel(x,angles[slot].b):at(left,1-t);
            auto c=!narrow?a:angles?right.travel(x,angles[slot].a):at(right,-t);
            auto d=!narrow?b:angles?right.travel(x,angles[slot].b):at(right,1-t);
            if(!simple && acceleration){
                // Shift the sampling origin along a quadratic path.
                // Endpoints stay put. Both taps move together, retaining
                // the displacement used to test agreement and visibility.
                bow(t,left.x,left.y,a,b);
                if(narrow)bow(t,right.x,right.y,c,d);
            }
            if(!simple && quarter){
                four(window,source,x,y,end,slot,part,Quarters::from(a,c),Quarters::from(b,d));
                continue;
            }
            if(!simple && full){
                a.sharpen();b.sharpen();
                if(narrow){c.sharpen();d.sharpen();}
            }
            pair_lines(window,source,x,y,end,slot,part,narrow,a,b,c,d);
        }
    }
    // The displacement of a view is smooth. Narrow strips evaluated it
    // at two points each, up to 16 times in a tile, and that arithmetic
    // cost more than their pixels. Evaluate it once at the corners and
    // edge centers of the tiles in a drawing task instead, and
    // interpolate with the second differences of the same mesh.
    struct Mesh {
        using Flow=Step::Flow;
        static constexpr int cols=group+1;
        Flow node[3][cols][outputs][2];
        int count;
        void build(const Project& p,const Job& j,int outs,int i0,int row,const Times* times){
            count=outs;
            for(int r=0;r<3;r++)for(int c=0;c<cols;c++){
                Step s{coord((i0+c)*32-W/2),coord(row*32+16*r-H/2),p.view.model};
                for(int k=0;k<count;k++){
                    float t=j.schedule.time(count,k);
                    node[r][c][k][0]=times?s.flow(times[k].a):s.flow(-t);
                    node[r][c][k][1]=times?s.flow(times[k].b):s.flow(1-t);
                }
            }
        }
        // One place across a tile: a parabola down the tile, in units of
        // half its height from the center.
        struct Line {
            Flow mid[outputs][2],slope[outputs][2],bend[outputs][2];
            Flow at(int k,int side,float t)const{
                auto &m=mid[k][side],&s=slope[k][side],&b=bend[k][side];
                return {m.u+t*(s.u+t*b.u),m.v+t*(s.v+t*b.v)};
            }
            Offset tap(int base,int k,int side,float t)const{
                auto d=at(k,side,t);
                return {base,nearest(d.u),nearest(d.v)};
            }
        };
        // Beyond this second difference, in sixteenths, the edge of a
        // very wide view is not a parabola any more.
        static constexpr float limit=48;
        bool line(int tile,float s,Line& out)const{
            const float inner=.5f*s*(1-s);
            float worst=0;
            for(int k=0;k<count;k++)for(int side=0;side<2;side++){
                Flow q[3];
                for(int r=0;r<3;r++){
                    auto n=[&](int c)->const Flow&{return node[r][c][k][side];};
                    auto &a=n(tile),&b=n(tile+1);
                    auto second=[&](int c){
                        auto &l=n(c-1),&m=n(c),&z=n(c+1);
                        return Flow{l.u-2*m.u+z.u,l.v-2*m.v+z.v};
                    };
                    Flow d=tile?second(tile):second(tile+1);
                    if(tile && tile+2<cols){
                        Flow e=second(tile+1);
                        d={.5f*(d.u+e.u),.5f*(d.v+e.v)};
                    }
                    q[r]={a.u+s*(b.u-a.u)-inner*d.u,a.v+s*(b.v-a.v)-inner*d.v};
                    worst=highest(worst,absf(d.u),absf(d.v));
                }
                out.mid[k][side]=q[1];
                out.slope[k][side]={.5f*(q[2].u-q[0].u),.5f*(q[2].v-q[0].v)};
                auto& b=out.bend[k][side]={.5f*(q[0].u+q[2].u)-q[1].u,.5f*(q[0].v+q[2].v)-q[1].v};
                worst=highest(worst,2*absf(b.u),2*absf(b.v));
            }
            return worst<limit;
        }
        static float highest(float a,float b,float c){
            if(b>a)a=b;
            return c>a?c:a;
        }
    };
    // Same strips as angled() and strip_pair(), from the mesh. False
    // leaves the tile to them.
    bool meshed(const Mesh& mesh,int tile,const Job& window,const Job* source,int count,
                int x,int y,int end,Density grid,bool steep)const{
        const bool narrow=grid.width<32;
        Mesh::Line left,right,center;
        if(!mesh.line(tile,narrow?.25f:.5f,left) || (narrow && !mesh.line(tile,.75f,right)))return false;
        const bool angle=steep && grid.width==8;
        if(angle && !mesh.line(tile,.5f,center))return false;
        const auto& other=narrow?right:left;
        for(int v=y;v<end;v+=grid.height){
            const int stop=low(end,v+grid.height);
            const float t=(v+stop-2*y-32)*(1.f/32);
            for(int k=0;k<count;k++){
                const int part=phase(window,count,k);
                auto a=left.tap(x,k,0,t),b=left.tap(x,k,1,t);
                auto c=narrow?other.tap(x,k,0,t):a,d=narrow?other.tap(x,k,1,t):b;
                if(angle){
                    auto slope=[&](int side){
                        auto z=center.slope[k][side];
                        return Slope{Slope::clamp(nearest(z.u)),Slope::clamp(nearest(z.v))};
                    };
                    slant(window,source,x,v,stop,k,part,a,b,c,d,slope(0),slope(1));
                    continue;
                }
                if(acceleration){
                    float cy=(v+stop-H)*(1.f/W);
                    bow(window.schedule.time(count,k),coord(x+(narrow?8:16)-W/2),cy,a,b);
                    if(narrow)bow(window.schedule.time(count,k),coord(x+24-W/2),cy,c,d);
                    else{c=a;d=b;}
                }
                if(grid.width==8){
                    four(window,source,x,v,stop,k,part,Quarters::from(a,c),Quarters::from(b,d));
                    continue;
                }
                a.sharpen();b.sharpen();c.sharpen();d.sharpen();
                pair_lines(window,source,x,v,stop,k,part,narrow,a,b,c,d);
            }
        }
        return true;
    }
    // A local estimate and the camera can round to exactly the
    // same pair of RGB addresses despite different subpixel motion.
    // Resolve only these complete ties with bilinear sampling, using
    // the same horizontal then vertical rounding as the renderer.
    static int subpixel_cost(const Job& j,int at,float u,float v){
        int sx=nearest(64*u),sy=nearest(64*v);
        auto sample=[&](const uint8_t* src,int sign,int k){
            auto s=Offset::parts(sign*sx,sign*sy);
            const uint8_t* p=src+at+pitch*s.y+4*s.x+k;
            auto mix=[](int a,int b,int f){return (a*(16-f)+b*f+8)>>4;};
            return mix(mix(p[0],p[4],s.fx),mix(p[pitch],p[pitch+4],s.fx),s.fy);
        };
        int loss=0;
        for(int k=0;k<3;k++)loss+=diff(sample(j.a,-1,k),sample(j.b,1,k));
        return low(loss,128);
    }
    // A small local translation can beat the view on the decimated
    // luma grid by locking onto a repeated edge. Check all three other
    // sampling phases directly in the full-resolution endpoint colors.
    // Only a completely visible tile can overturn the original decision.
    template<bool Fine=false>
    bool color_conflict(const Job& j,int x,int y,float tx,float ty)const{
        return color_conflict<Fine>(j,x,y,tx,ty,View::Rays(view.model));
    }
    template<bool Fine=false>
    bool color_conflict(const Job& j,int x,int y,float tx,float ty,const View::Rays& rays)const{
        if(j.first_row || y+32>H)return false;
        int wins=0,support=0,local=0,camera=0;
        auto offset=[](float dx,float dy){return 4*nearest(4*dx)+pitch*nearest(4*dy);};
        const int object=offset(tx,ty);
        bool distinct=false;
        for(int r=0;r<8;r++)for(int c=0;c<8;c++){
            if(!(r&1) && (c&1))continue;
            int p=x/4+c,q=y/4+r;
            int cx=4*p+2,cy=4*q+2;
            float u,v;
            rays.at(coord(cx-W/2),coord(cy-H/2),u,v);
            u*=.125f;v*=.125f;
            if(!View::inside(p,q,u,v) || !View::inside(p,q,tx,ty))return false;
            // Bounds on the quarter grid leave room for rounding in RGB.
            int at=4*cx+pitch*cy;
            int l,z;
            if constexpr(Fine){
                l=subpixel_cost(j,at,tx,ty);
                z=subpixel_cost(j,at,u,v);
                support+=l<=near_limit && l<z;
                wins+=l<=near_limit && l+4<z;
            }else{
                auto error=[&](int delta){
                    int sum=0;
                    for(int k=0;k<3;k++)sum+=diff(j.a[at-delta+k],j.b[at+delta+k]);
                    return low(128,sum);
                };
                int projected=offset(u,v);
                distinct|=object!=projected;
                l=error(object);z=error(projected);
                wins+=l+4<z;
            }
            local+=l;camera+=z;
        }
        // Interpolation can lower error even on an alias. Require a
        // twofold reduction and half the samples to win clearly. On
        // softer edges accept one third clear wins only when two thirds
        // improve and agree closely. Flat ties never count as support.
        if constexpr(Fine)return 2*local>=camera || (wins<24 && (wins<16 || support<32));
        if(!distinct)return color_conflict<true>(j,x,y,tx,ty,rays);
        return wins<24 && local+48>=camera;
    }
    // A strongly supported object can move differently from the view.
    // Refine its translation with one set of samples, then check it
    // against the projected scene on a fixed, staggered sample grid.
    bool secondary(const Job& j,int x,int y,float& tx,float& ty)const{
        return secondary(j,x,y,tx,ty,View::Rays(view.model));
    }
    bool secondary(const Job& j,int x,int y,float& tx,float& ty,const View::Rays& rays)const{
        int r=y/32,i=x/32;
        auto m=j.s->coarse[r][i];
        if(!m.x && !m.y)return false;
        float u,v;
        rays.at(coord(x+16-W/2),coord(y+16-H/2),u,v);
        float gap=absf(m.x-u)+absf(m.y-v);
        if(gap<5 || gap>180)return false;
        int support=0;
        for(int k=high(0,r-1);k<=low(ny-1,r+1);k++)
            for(int l=high(0,i-1);l<=low(nx-1,i+1);l++)
                support+=distance(j.s->coarse[k][l],m)<=8;
        if(support<3)return false;
        auto& a=j.s->g[j.src&1];auto& b=j.s->g[(j.src+1)&1];
        // The object has to explain these 16 places a good deal better
        // than the view does. Look at the view first: where it already
        // fits, no motion can pass, and hardly any tile gets past this.
        constexpr float factor=.66f;
        const int left=x/4+1,top=y/4;
        float corner[2][2][2];
        for(int r=0;r<2;r++)for(int c=0;c<2;c++){
            rays.at(coord((left+6*c)*4+2-W/2),coord((top+6*r)*4+2-H/2),
                    corner[r][c][0],corner[r][c][1]);
        }
        float loss[4][4],total=0;
        int seen=0;
        for(int r=0;r<4;r++)for(int c=0;c<4;c++){
            loss[r][c]=-1;
            const int p=left+2*c,q=top+2*r;
            if(q>=qh)continue;
            const float s=c*(1.f/3),t=r*(1.f/3);
            float d[2];
            for(int k=0;k<2;k++){
                float up=corner[0][0][k]+s*(corner[0][1][k]-corner[0][0][k]);
                float down=corner[1][0][k]+s*(corner[1][1][k]-corner[1][0][k]);
                d[k]=.125f*(up+t*(down-up));
            }
            if(!View::inside(p,q,d[0],d[1]))continue;
            total+=loss[r][c]=View::cap(View::error(a,b,p,q,d[0],d[1]));
            seen++;
        }
        const float room=factor*total-seen;
        if(seen<6 || room<=0)return false;
        tx=m.x*.125f;ty=m.y*.125f;
        for(int k=0;k<4;k++){
            float xx=48,xy=0,yy=48,ex=0,ey=0,own=0;
            int used=0;
            for(int l=1;l<7;l+=2)for(int h=0;h<8;h+=2){
                float p=x/4+h+((k+l/2)&1),q=y/4+l-.5f*(k&1);
                if(!View::inside(p,q,tx,ty))continue;
                auto t=View::sample(a,p-tx,q-ty),z=View::sample(b,p+tx,q+ty);
                float dx=t.dx+z.dx,dy=t.dy+z.dy;
                float diff=t.value-z.value;
                float w=1.f/(1.f+diff*diff*(k?1.f/225:1.f/900));
                xx+=w*dx*dx;yy+=w*dy*dy;xy+=w*dx*dy;
                ex+=w*dx*diff;ey+=w*dy*diff;
                own+=View::cap(absf(diff));used++;
            }
            // After one step the rest is fine adjustment. It does not
            // halve the error of a motion that is simply wrong.
            if(k && own*seen>used*(2*room+8))return false;
            float det=1.f/(xx*yy-xy*xy);
            float dx=(ex*yy-ey*xy)*det,dy=(ey*xx-ex*xy)*det;
            if(absf(dx)+absf(dy)>1.15f)return false;
            tx+=dx;ty+=dy;
        }
        float local=0;
        int n=0,wins=0;
        total=0;
        for(int r=0;r<4;r++)for(int c=0;c<4;c++){
            const int p=left+2*c,q=top+2*r;
            const float z=loss[r][c];
            if(z<0 || !View::inside(p,q,tx,ty))continue;
            float w=View::cap(View::error(a,b,p,q,tx,ty));
            local+=w;total+=z;
            wins+=w+1<z;n++;
        }
        if(!(n>=6 && wins*2>=n && local+n<factor*total))return false;
        // Preserve strong objects and large independent motion. Recheck
        // only marginal luma fits within half a tile of the camera.
        if(j.mode>=70 && n==16 && local+3*n>=factor*total &&
           absf(8*tx-u)+absf(8*ty-v)<=16 && color_conflict(j,x,y,tx,ty,rays))return false;
        tx*=8;ty*=8;
        return true;
    }
    // A translation uses one pair of taps throughout the tile.
    void pan(const Job& window,const Job* source,int count,int x,int y,int end,const float* p)const{
        for(int slot=0;slot<count;slot++){
            float t=window.schedule.time(count,slot);
            auto tap=[&](float u){return Offset{x,nearest(u*16*p[0]),nearest(u*16*p[1])};};
            auto a=tap(-t),b=tap(1-t);
            auto fits=[&](const Offset& v){return v.local(y,end,window.first_row);};
            const Job& j=source && !(fits(a) && fits(b))?*source:window;
            write(j,x,y,end,slot,phase(window,count,slot),a,b,0,32,view.translation);
        }
    }
    // Reconstruct the existing edge first. Skip every other tile,
    // including in the stationary-overlay pass. No job may sample
    // another job's unfinished output.
#ifdef __hexagon__
    __attribute__((noinline))
#endif
    static void local_border(Job window,const Plans& plans,int count,int task,int tile){
        unsigned skip=~(1u<<(tile%group));
        if(count==1){
            bool refine=!window.schedule.partial && phase(window,1,0)==2;
            stagger<1>(window,plans,task,skip,0,0,false,refine);
        }else if(count==2)stagger<2>(window,plans,task,skip);
        else stagger<3>(window,plans,task,skip);
    }
#ifdef __hexagon__
    // Four full rows at each end and a pair of four-pixel strips
    // in the middle. Keep the right strip just before the left so
    // one rotated vector can recover both. Interior weights are
    // zero, so unrelated pixels in that vector have no effect.
    struct Rim {
        static constexpr int margin=4;
        static_assert(H%32==0 || H%32>=2*margin);
        struct Weights {
            alignas(128) uint8_t sides[3][128]{};
            constexpr Weights(){
                for(int i=0;i<3;i++)for(int d=0;d<margin;d++)for(int c=0;c<3;c++){
                    if(i!=1)sides[i][4*d+c]=8-2*d;
                    if(i!=2)sides[i][4*(31-d)+c]=8-2*d;
                }
            }
        };
        alignas(128) uint8_t edge[2*margin*128+(32-2*margin)*32];
        static constexpr int middle(int r){return margin*128+(r-margin)*32+16;}
        static constexpr int line(int r,int h){
            return r<margin?r*128:margin*128+(h-2*margin)*32+(r-h+margin)*128;
        }
        void save(const uint8_t* src,int h){
            for(int r=0;r<h;r++){
                auto p=src+r*pitch;
                if(r<margin || r>=h-margin)memcpy(edge+line(r,h),p,128);
                else{
                    auto q=edge+middle(r);
                    memcpy(q-16,p+112,16);
                    memcpy(q,p,16);
                }
            }
        }
        void blend(uint8_t* dst,int h,int x,int y)const{
            static constexpr Weights weights{};
            V sides=load(weights.sides[x==0?1:x+32==W?2:0]);
            for(int r=0;r<h;r++){
                auto p=dst+r*pitch;
                V old=r<margin || r>=h-margin?load(edge+line(r,h)):Q6_V_vror_VR(load(edge+middle(r)-64),64);
                int d=low(y?r:margin,y+h<H?h-1-r:margin);
                int weight=high(0,8-2*d);
                V a=Q6_Vub_vmax_VubVub(sides,Q6_V_vsplat_R(weight*0x00010101));
                V b=Q6_Vb_vsub_VbVb(Q6_V_vsplat_R(0x10101010),a);
                auto sum=Q6_Wuh_vmpyacc_WuhVubVub(Q6_Wuh_vmpy_VubVub(old,a),load(p),b);
                *reinterpret_cast<HVX_UVector*>(p)=Q6_Vub_vasr_VhVhR_rnd_sat(Q6_V_hi_W(sum),Q6_V_lo_W(sum),4);
            }
        }
    };
#endif
    // A change of trajectory can stop at a tile edge. Taper it only
    // inside the repaired tile. Store a narrow border, never a full
    // intermediate picture, and leave the real picture edge alone.
    template<class Paint>
#ifdef __hexagon__
    __attribute__((noinline))
#endif
    static void feather_border(const Job& window,const Job* source,int count,int x,int y,
                               const Times* angles,Paint paint){
#ifdef __hexagon__
        Rim rim;
        int height=low(32,H-y);
#else
        constexpr int width=4,amount=8;
        // Work on one phase at a time to bound stack use even at 4×.
        // The slice keeps its exact fractional phase and its actual
        // output pointer, including noncontiguous presentation buffers.
        uint8_t edge[4*32*width][3];
#endif
        for(int k=0;k<count;k++){
            auto slice=[&](Job job){
                job.dest=job.output(k);
                job.schedule.d=window.schedule.span(count);
                job.schedule.n[0]=window.schedule.step(k);
                job.schedule.part[0]=phase(window,count,k);
                job.schedule.partial=count>1 || window.schedule.partial;
                return job;
            };
            Job part=slice(window),full=source?slice(*source):Job{};
#ifdef __hexagon__
            auto base=part.dest+(y-window.first_row)*pitch+4*x;
            rim.save(base,height);
            paint(part,source?&full:nullptr,1,angles?angles+k:nullptr);
            rim.blend(base,height,x,y);
#else
            auto pass=[&](bool save){
                int n=0;
                for(int r=0;r<low(32,H-y);r++)for(int c=0;c<32;c++){
                    int h=low(x?c:32,x+32<W?31-c:32);
                    int v=low(y?r:32,y+32<H?31-r:32);
                    int d=low(h,v);
                    if(d>=width)continue;
                    int a=(amount*(width-d)+width/2)/width;
                    auto dst=part.dest+(y+r-window.first_row)*pitch+(x+c)*4;
                    for(int ch=0;ch<3;ch++){
                        if(save)edge[n][ch]=dst[ch];
                        else dst[ch]=uint8_t((a*edge[n][ch]+(16-a)*dst[ch]+8)>>4);
                    }
                    n++;
                }
            };
            pass(true);
            paint(part,source?&full:nullptr,1,angles?angles+k:nullptr);
            pass(false);
#endif
        }
    }

    // A rejected foreground proposal can still warn against replacing
    // local motion. Each set bit below reserves the proposal's own tile
    // and its two surrounding rings. Include stationary display words.
    // One ring allowed thin independently moving slats to lose their
    // local motion even when the full image improved.
    static unsigned background(const Foreground& f,const fixed::Overlay* display,int first,int row){
        static_assert(group+4<32 && nx*4==ew && (ny-1)*4<eh && ny*4>=eh);
        unsigned busy=0;
        for(int y=high(0,row-2);y<low(ny,row+3);y++){
            for(int x=high(0,first-2);x<low(nx,first+group+2);x++){
                uint32_t marks=0;
                for(int v=y*4;v<low(y*4+4,eh);v++){
                    uint32_t cells;
                    memcpy(&cells,f.mask[v]+x*4,sizeof(cells));
                    marks|=cells;
                }
                if(display){
                    constexpr int width=fixed::Overlay::width;
                    const auto& p=display->part[y][x/width].value;
                    int i=2*(x%width);
                    marks|=p[i]|p[i+1];
                }
                busy|=unsigned(marks!=0)<<(x+2-first);
            }
        }
        unsigned next=busy|(busy>>1);
        return ((1u<<group)-1)&~(next|(next>>2)|(busy>>4));
    }
    unsigned background(int mode,const Foreground* rejected,int first,int row)const{
        if(mode<70 || (row+1)*32>H || !rejected || !rejected->rejected || fg || !view.valid || !view.guide ||
           !view.continuity || view.translation || view.partial || view.model.rim ||
           view.model.shape!=View::Model::General)return 0;
        const auto& p=view.model.p;
        if(!(view.ratio<.40f && view.relative<.45f && absf(p[0])+absf(p[1])>=W/16 &&
             absf(p[3])>=.005f*W && p[0]*p[4]+p[1]*p[5]>0))return 0;
        return background(*rejected,overlay,first,row);
    }
    // The integer plan already describes a camera whose center
    // displacement rounds to that vector. Keep the existing vote
    // there and on short, bottom-edge tiles with incomplete support.
    static bool alternative(const View::Rays& rays,int x,int y,const Plan& plan){
        float u,v;
        rays.at(coord(x+16-W/2),coord(y+16-H/2),u,v);
        return nearest(u)!=plan.main.x || nearest(v)!=plan.main.y;
    }
    unsigned draw(const Job& window,const Job* source,const Plans* plans,int count,int k,const Foreground* rejected=nullptr,bool repaint=false) const{
        int row=k/(nx/group),i0=k%(nx/group)*group;
        unsigned done=0;
        PitchSteps steps;
        Times times[outputs];
        const auto& turn=view.model.rotation;
        bool steep=false;
        if(window.mode>=64 && view.model.twist && turn.bend){
            const auto& p=view.model.p;
            float shift=p[0]*p[0]+p[1]*p[1];
            steep=shift>0 && p[0]*p[4]+p[1]*p[5]>=5*shift;
        }
        if(turn.bend){
            for(int slot=0;slot<count;slot++){
                float t=window.schedule.time(count,slot);
                times[slot]={turn.at(-t),turn.at(1-t)};
            }
        }
        Density grids[group];
        Mesh mesh;
        bool share=false;
        if(!plans && window.mode>=58){
            const auto shape=view.model.shape;
            const int height=low(32,H-row*32);
            int points=0;
            for(int i=0;i<group;i++){
                auto& grid=grids[i];
                grid=Density::choose(view.model,coord((i0+i)*32+16-W/2),coord(row*32+16-H/2));
                if(fg && fg->active && (fg->tile_fg[row][i0+i] || fg->tile_halo[row][i0+i])){
                    grid.width=8;grid.height=low(grid.height,8);
                }
                points+=(height+grid.height-1)/grid.height*(grid.width<32?2:1)+(steep && grid.width==8?2:0);
            }
            // A crease runs through the middle of a Depth view. The two
            // one-axis views have a cheaper form of their own.
            share=points>3*Mesh::cols && shape!=View::Model::Depth && shape!=View::Model::Pitch &&
                  !(shape==View::Model::Perspective && !fg);
            if(share)mesh.build(*this,window,count,i0,row,turn.bend?times:nullptr);
        }
        // The five tiles and each optional overlay check use the
        // same fitted model. Normalize the axes once per draw task.
        // For a continuous, level bank use the camera in the clear
        // background. Keep local and stationary evidence near objects.
        unsigned backdrop=plans?background(window.mode,rejected,i0,row):0;
        const View::Rays rays(view.model);
        for(int i=i0;i<i0+group;i++){
            int x=i*32,y=row*32;
            bool taper=false;
            auto draw_tile=[&](auto paint){
                const auto* angles=turn.bend?times:nullptr;
                if(!taper){paint(window,source,count,angles);return;}
                local_border(window,*plans,count,k,i);
                feather_border(window,source,count,x,y,angles,paint);
            };
            if(plans && !((backdrop&(1u<<(i-i0))) && alternative(rays,x,y,plans->p[row][i])) && !use(window,plans->p[row][i],x,y,rays)){
                if(!rejected)continue;
                bool visible;
                const auto& plan=plans->p[row][i];
                if(!confirm_edge(source?*source:window,plan,*rejected,x,y,rays,&visible,&taper)){
                    if(!visible)continue;
                    // Use the established translation path to keep the
                    // visible endpoint instead of a clamped border.
                    float t[2]={float(plan.main.x),float(plan.main.y)};
                    draw_tile([&](const Job& w,const Job* src,int n,const Times*){
                        pan(w,src,n,x,y,low(y+32,H),t);
                    });
                    done|=1u<<(i-i0);
                    continue;
                }
            }
            done|=1u<<(i-i0);
            if(plans && view.translation){
                pan(window,source,count,x,y,low(y+32,H),view.model.p);
                continue;
            }
            // Use smaller strips where the fitted displacement changes
            // quickly. Reuse the local derivative for all timestamps.
            int end=low(H,y+32);
            float cx=coord(x+16-W/2),cy=coord(y+16-H/2);
            const bool fg_fine=fg && fg->active && (fg->tile_fg[row][i] || fg->tile_halo[row][i]);
            if(!plans && window.mode>=58){
                if(window.mode>=60 && !(fg && fg->near_tile(i,row))){
                    float t[2];
                    if(secondary(source?*source:window,x,y,t[0],t[1],rays)){
                        pan(window,source,count,x,y,end,t);
                        continue;
                    }
                }
                const auto grid=grids[i-i0];
                if(share && !(grid.width==8 && view.model.shape==View::Model::Perspective) &&
                   meshed(mesh,i-i0,window,source,count,x,y,end,grid,steep))continue;
                if(steep && grid.width==8){
                    angled(window,source,count,x,y,end,cx,cy,grid.height,times);
                    continue;
                }
                if(view.model.shape==View::Model::Pitch){
                    pitch_tile(window,source,count,x,y,end,grid,steps);
                    continue;
                }
                if(grid.width==8 && view.model.shape==View::Model::Perspective){
                    column(window,source,count,x,y,end,grid.height);
                    continue;
                }
                for(int v=y;v<end;v+=grid.height){
                    int h=low(grid.height,end-v);
                    strip_pair(window,source,count,x,v,v+h,h,grid.width<32,true,grid.width==8,turn.bend?times:nullptr);
                }
                continue;
            }
            const auto* p=view.model.p;
            float rate=32.f/W*(absf(p[2]+2*p[4]*cx+p[5]*cy)+absf(p[3]+p[4]*cy));
            int height=fg_fine?8:rate>=1?8:16;
            const bool cover=repaint && fg_fine && count==1 && window.mode>=70 &&
                             !window.schedule.partial && phase(window,1,0)==2;
            draw_tile([&](const Job& w,const Job* src,int n,const Times* angles){
                for(int v=y;v<end;v+=height){
                    if(cover && v+8<=end && fg->covered(window,i,v))continue;
                    // Strip pairs over the local plan retain bilinear taps.
                    // A fixed-axis turn carries its intervals in angles.
                    if(w.mode>=70 && plans && !fg_fine && rate>.70f && !acceleration &&
                       view.model.shape==View::Model::General && (angles || !turn.bend))
                        strip_pair<true>(w,src,n,x,v,low(v+height,end),low(height,end-v),true,false,false,angles);
                    else
                        strip_pair(w,src,n,x,v,low(v+height,end),low(height,end-v),fg_fine||rate>.70f,!plans,fg_fine,angles);
                }
            });
        }
        return done;
    }
};
} // namespace zr::adaptive
