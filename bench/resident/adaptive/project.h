// Backward projection at each output timestamp. No prewarped images
// or intermediate color planes. Mode 51 can render a whole pair here.
// Mode 52 may also use a subset of tiles after local verification.
#pragma once
#include "stagger.h"
#include "view.h"
#include "envelope.h"
namespace zr::adaptive {
struct Project {
    static constexpr int window_rows=520;
    const View& view;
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
        Offset(int base,int u,int v){
            x=Envelope::divides(u);y=Envelope::divides(v);
            fx=u-16*x;fy=v-16*y;x+=base;
        }
        void sharpen(){
            // Cubic smoothstep reduces blur without overshoot. Only
            // use it when the whole frame supports the projection.
            auto adjust=[](int& n,int& f){
                // Round half steps toward the center to keep opposite
                // displacements exact mirrors of one another.
                f=(f*f*(24-f)+(f<8?64:63))>>7;
                if(f==16){n++;f=0;}
            };
            adjust(x,fx);adjust(y,fy);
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
            auto h=[&](int y){
                auto p=src+bound(y,last)*pitch+c;
                return Envelope::blend(p[bound(x+i,W-1)*4],p[bound(x+i+1,W-1)*4],fx);
            };
            return Envelope::blend(h(y+row),h(y+row+1),fy);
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
        Step(float x,float y,const View::Model& model):x(x),y(y),model(model){
            model.at(x,y,u,v);
            const auto h=model.p;
            float q=h[4]*x+h[5]*y;
            float s=h[2]+q,r=h[3]+h[6]*y-h[7]*x;
            float a=h[4]*u+h[5]*v,b=h[6]*v-h[7]*u;
            k=2.f/W*q;
            du=(u*s+x*a-v*r-y*b)/W-k*u;
            dv=(v*s+y*a+u*r+x*b)/W-k*v;
            theta2=4.f/(W*W)*(h[4]*h[0]+h[5]*h[1]+h[3]*h[3]);
        }
        Offset tap(int base,float t)const{
            if(model.shape==View::Model::Panini || model.shape==View::Model::Equidistant){
                float a,b;
                model.at(x+t*u/W,y+t*v/W,a,b);
                return {base,nearest(t*16*a),nearest(t*16*b)};
            }
            // tan(t*theta) / (t*tan(theta)) to second order.
            float correction=1-(1-t*t)*theta2*(1.f/3);
            float denominator=1-t*k*correction;
            float rate=t*16*correction/(denominator>.25f?denominator:.25f);
            return {base,nearest(rate*(u+t*du)),nearest(rate*(v+t*dv))};
        }
    };
#ifdef __hexagon__
    // Adjacent scanlines reuse one of the two filtered source rows.
    static void interior(const Job& j,int x,int row,int end,int slot,int t,Offset a,Offset b,int lane){
        V top=a.horizontal(j.a,row),other=b.horizontal(j.b,row);
        for(int y=row;y<end;y++){
            V bottom=a.horizontal(j.a,y+1),next=b.horizontal(j.b,y+1);
            V p=mixed(top,bottom,a.fy),q=mixed(other,next,b.fy);
            int at=pitch*y+x*4;
            V l=*reinterpret_cast<const V*>(j.a+at),r=*reinterpret_cast<const V*>(j.b+at);
            V cur=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(l,r),l,lerp(p,q,t));
            auto dst=reinterpret_cast<V*>(j.output(slot)+at);
            if(lane)cur=Q6_V_vmux_QVV(Q6_Q_vsetq_R(lane*4),*dst,cur);
            *dst=cur;
            top=bottom;other=next;
        }
    }
    static void edge(const Job& j,const uint8_t* src,int x,int row,int end,int slot,Offset a,int lane){
        V top=a.horizontal(src,row);
        for(int y=row;y<end;y++){
            V bottom=a.horizontal(src,y+1);
            V cur=mixed(top,bottom,a.fy);
            auto dst=reinterpret_cast<V*>(j.output(slot)+pitch*y+x*4);
            if(lane)cur=Q6_V_vmux_QVV(Q6_Q_vsetq_R(lane*4),*dst,cur);
            *dst=cur;
            top=bottom;
        }
    }
    // Two half-strips share the same real pixels and destination.
    // Combine both halves before the blend and the only output store.
    static void paired(const Job& j,int x,int row,int end,int slot,int t,Offset a,Offset b,Offset c,Offset d){
        V u0=a.horizontal(j.a,row),v0=b.horizontal(j.b,row);
        V u1=c.horizontal(j.a,row),v1=d.horizontal(j.b,row);
        auto left=Q6_Q_vsetq_R(64);
        for(int y=row;y<end;y++){
            V p0=a.horizontal(j.a,y+1),q0=b.horizontal(j.b,y+1);
            V p1=c.horizontal(j.a,y+1),q1=d.horizontal(j.b,y+1);
            V p=Q6_V_vmux_QVV(left,mixed(u0,p0,a.fy),mixed(u1,p1,c.fy));
            V q=Q6_V_vmux_QVV(left,mixed(v0,q0,b.fy),mixed(v1,q1,d.fy));
            int at=pitch*y+x*4;
            V l=*reinterpret_cast<const V*>(j.a+at),r=*reinterpret_cast<const V*>(j.b+at);
            V cur=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(l,r),l,lerp(p,q,t));
            *reinterpret_cast<V*>(j.output(slot)+at)=cur;
            u0=p0;u1=p1;v0=q0;v1=q1;
        }
    }
#endif
    static void write(const Job& j,int x,int y,int end,int slot,int t,Offset a,Offset b,int lane,int width){
        const int last=H-1-j.first_row;
        y-=j.first_row;
        end-=j.first_row;
#ifdef __hexagon__
        (void)width;
        // A strip that is visible in only one input is a single
        // resample. Do not read the other source or mix in its border.
        if(a.outside(y,end,last) && b.interior(y,end,last))return edge(j,j.b,x,y,end,slot,b,lane);
        if(b.outside(y,end,last) && a.interior(y,end,last))return edge(j,j.a,x,y,end,slot,a,lane);
        if(a.interior(y,end,last) && b.interior(y,end,last)){
            interior(j,x,y,end,slot,t,a,b,lane);
            return;
        }
#endif
        for(;y<end;y++){
            int at=pitch*y+x*4;
            auto out=j.output(slot)+at;
#ifdef __hexagon__
            V p=a.read(j.a,y,last),q=b.read(j.b,y,last);
            V l=load(j.a+at),r=load(j.b+at);
            V cur=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(l,r),l,lerp(p,q,t));
            V va=a.visible(y,last),vb=b.visible(y,last);
            V value=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(va,vb),cur,Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(va,Q6_V_vzero()),q,p));
            auto dst=reinterpret_cast<V*>(out);
            if(lane)value=Q6_V_vmux_QVV(Q6_Q_vsetq_R(lane*4),*dst,value);
            *dst=value;
#else
            for(int i=lane;i<lane+width;i++){
                bool left=a.visible(y,last,i),right=b.visible(y,last,i);
                int p[4],q[4],s=0;
                for(int c=0;c<4;c++){
                    p[c]=a.read(j.a,y,last,i,c);q[c]=b.read(j.b,y,last,i,c);
                    s+=diff(j.a[at+4*i+c],j.b[at+4*i+c]);
                }
                for(int c=0;c<4;c++){
                    int v=lerp(p[c],q[c],t),f=lerp(j.a[at+4*i+c],j.b[at+4*i+c],t);
                    int z=s?v:f;
                    out[4*i+c]=uint8_t(left!=right?(left?p[c]:q[c]):z);
                }
            }
#endif
        }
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
            auto p=g.row(y>>3)+(x>>3);
            auto q=g.row((y>>3)+1)+(x>>3);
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
    // A merely plausible fit can compete on a tile, but has to beat
    // both the local motion and staying still on additional luma probes.
    bool use(const Job& j,const Plan& p,int x,int y) const{
        if(view.translation)return use_shift(j,p,x,y);
        auto& a=j.s->g[j.src&1];
        auto& b=j.s->g[(j.src+1)&1];
        float cost=0,local=0,still=0;
        int tested=0;
        for(int v=y/4+2;v<low(qh,y/4+8);v+=4)for(int u=x/4+1;u<x/4+8;u+=2){
            float dx,dy;
            View::symmetric(view.model,coord(u*4+2-W/2),coord(v*4+2-H/2),dx,dy);
            if(!View::inside(u,v,dx*.125f,dy*.125f))continue;
            ++tested;
            cost+=View::cap(View::error(a,b,u,v,dx*.125f,dy*.125f));
            local+=View::cap(View::error(a,b,u,v,p.main.x*.125f,p.main.y*.125f));
            still+=View::cap(float(diff(a.row(v)[u],b.row(v)[u])));
        }
        return tested>=3 && cost<.55f*local && cost<.45f*still;
    }
    // Whole-frame projection can skip the fine field and both votes.
    // Require a large residual reduction versus both the original
    // pixels and the best flat explanation. The restricted models
    // have fewer degrees of freedom than the general fit.
    bool strong()const{
        if(view.ratio<.27f && view.relative<.46f)return true;
        if(view.ratio<.20f && view.relative<.52f)return true;
        if(view.model.shape && view.ratio<.245f && view.relative<.56f)return true;
        return view.model.shape==View::Model::Perspective && absf(view.model.p[4])>=100 &&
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
    void strip_pair(const Job& window,const Job* source,int count,int x,int y,
                    int end,int height,bool narrow,bool full) const{
        float cy=coord(y+height/2-H/2);
        Step left{coord(x+(narrow?8:16)-W/2),cy,view.model};
        Step right=narrow?Step{coord(x+24-W/2),cy,view.model}:left;
        for(int slot=0;slot<count;slot++){
            float t=window.schedule.time(count,slot);
            int part=phase(window,count,slot);
            auto a=left.tap(x,-t),b=left.tap(x,1-t);
            auto c=narrow?right.tap(x,-t):a,d=narrow?right.tap(x,1-t):b;
            if(full){
                a.sharpen();b.sharpen();
                if(narrow){c.sharpen();d.sharpen();}
            }
            // The camera can reach far outside the usual motion limits.
            // Use the resident originals if any tap escapes this window.
            auto fits=[&](const Offset& v){return v.local(y,end,window.first_row);};
            bool external=source && !(fits(a) && fits(b) && (!narrow || (fits(c) && fits(d))));
            const Job& j=external?*source:window;
#ifdef __hexagon__
            if(narrow && a.interior(y,end,H-1) && b.interior(y,end,H-1) &&
               c.interior(y,end,H-1) && d.interior(y,end,H-1)){
                paired(j,x,y-j.first_row,end-j.first_row,slot,part,a,b,c,d);
                continue;
            }
#endif
            // On HVX the first call writes a full vector. An optional
            // second call replaces its upper half within this same task.
            write(j,x,y,end,slot,part,a,b,0,narrow?16:32);
            if(narrow)write(j,x,y,end,slot,part,c,d,16,16);
        }
    }
    // A translation uses one pair of taps throughout the tile.
    void pan(const Job& window,const Job* source,int count,int x,int y,int end)const{
        const float* p=view.model.p;
        for(int slot=0;slot<count;slot++){
            float t=window.schedule.time(count,slot);
            auto tap=[&](float u){return Offset{x,nearest(u*16*p[0]),nearest(u*16*p[1])};};
            auto a=tap(-t),b=tap(1-t);
            auto fits=[&](const Offset& v){return v.local(y,end,window.first_row);};
            const Job& j=source && !(fits(a) && fits(b))?*source:window;
            write(j,x,y,end,slot,phase(window,count,slot),a,b,0,32);
        }
    }
    unsigned draw(const Job& window,const Job* source,const Plans* plans,int count,int k) const{
        int row=k/(nx/group),i0=k%(nx/group)*group;
        unsigned done=0;
        for(int i=i0;i<i0+group;i++){
            int x=i*32,y=row*32;
            if(plans && !use(window,plans->p[row][i],x,y))continue;
            done|=1u<<(i-i0);
            if(plans && view.translation){
                pan(window,source,count,x,y,low(y+32,H));
                continue;
            }
            // Use smaller strips where the fitted displacement changes
            // quickly. Reuse the local derivative for all timestamps.
            const auto* p=view.model.p;
            float cx=coord(x+16-W/2),cy=coord(y+16-H/2);
            float rate=32.f/W*(absf(p[2]+2*p[4]*cx+p[5]*cy)+absf(p[3]+p[4]*cy));
            int height=rate>=1?8:16;
            int end=low(H,y+32);
            for(int v=y;v<end;v+=height)
                strip_pair(window,source,count,x,v,low(v+height,end),height,rate>.70f,!plans);
        }
        return done;
    }
};
} // namespace zr::adaptive
