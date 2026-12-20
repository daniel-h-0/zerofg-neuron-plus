// A small, opaque foreground moving independently of an exact scroll.
// Work only on the single midpoint. Leave the real-pair field untouched.
#pragma once
#include "sheets.h"
#include "project.h"

namespace zr::adaptive {
struct ScrollLayer {
    int fx=0,fy=0;
    bool active=false;
    static_assert(nx<=64);
    uint64_t mask[ny]{};
    static uint32_t pixel(const uint8_t* p){
        uint32_t v;
        memcpy(&v,p,4);
        return v;
    }
    // Repeated colors weaken an isolated equality. Look for a second
    // *horizontal* displacement supported by many independent mismatches.
    // The two layers need not have integer velocity in each source interval.
    bool parallax=false;
    static bool lateral(int dx,int dy){
        int v=diff(dx,0);
        return dy==0 && v>=6 && v<=16;
    }
    void fit_pan(const Job& j,int dx){
#ifdef __hexagon__
        V votes=Q6_V_vzero(),one=Q6_V_vsplat_R(1);
#else
        int scores[32]{};
#endif
        int n=0,err=0,stationary=0;
        // One point per 16 x 16 cell. Dither the phase to avoid locking
        // onto a repeating column or the space between two sprites.
        for(int y=8;y<H;y+=16)for(int x=16;x<=W-32;x+=16){
            int k=x+((7*(x/16)+11*(y/16))&15);
            int p=y*pitch+4*k;
            auto a=pixel(j.a+p);
            n++;stationary+=a==pixel(j.b+p);
            if(a==pixel(j.b+(p+4*dx)))continue;
            err++;
            if(3*err>W/16*((H+15)/16))return;
            auto q=j.b+(p-64);
#ifdef __hexagon__
            votes=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_eq_VwVw(load(q),Q6_V_vsplat_R(a)),votes,one);
#else
            for(int t=0;t<32;t++)scores[t]+=a==pixel(q+4*t);
#endif
            mark(k/32,y/32,1);
        }
        if(err<32 || err*3>n || stationary*8<n)return;
#ifdef __hexagon__
        alignas(128) int scores[32];
        memcpy(scores,&votes,128);
#endif
        int best=0,next=0;
        for(int x=-15;x<=15;x++){
            int t=scores[x+16];
            if(t>best){next=best;best=t;fx=x;}
            else next=high(next,t);
        }
        fy=0;
        // Leave small, ambiguous and reversed shifts to the regular warp.
        active=parallax=dx*fx>0 && diff(fx,0)+2<=diff(dx,0) &&
                        best*3>=err && best*4>=next*5;
    }
    void mark(int x,int y,int span){
        // Include one tile on all sides for the midpoint displacement.
        uint64_t bits=(uint64_t((1u<<(span+1))-1)<<x)|(x?uint64_t(1)<<(x-1):0);
        for(int k=high(0,y-1);k<=low(ny-1,y+1);k++)mask[k]|=bits;
    }
    // At an odd displacement the midpoint falls between two samples.
    // Require both source correspondences before averaging. Never fill a
    // hole from an assumed farther layer. There is no depth ordering here.
    void paint_pan(const Job& j,int dx,int x,int first,int end,uint8_t* out)const{
        int q=phase_math::nearest(dx,2),p=phase_math::nearest(fx,2);
        int radius=high(diff(q,0),diff(dx,q));
        bool odd=2*p!=fx;
        int start=high(0,radius-x),stop=low(32,W-radius-x);
        for(int y=first;y<end;y++){
            auto dst=out+(y-first)*pitch;
#ifdef __hexagon__
            auto read=[&](const uint8_t* src,int off){
                return strip(src,x+off,y-j.first_row);
            };
            auto eq=[](V a,V b){return Q6_Q_vcmp_eq_VwVw(a,b);};
            V a=read(j.a,-p),b=read(j.b,fx-p);
            auto fixed=eq(read(j.a,0),read(j.b,0));
            auto clear=eq(read(j.a,-q),read(j.b,dx-q));
            auto use=Q6_Q_and_QQ(eq(a,b),Q6_Q_not_Q(Q6_Q_or_QQ(fixed,clear)));
            if(odd){
                V left=read(j.a,p-fx);
                use=Q6_Q_and_QQ(use,eq(left,read(j.b,p)));
                a=mean(a,left);
            }
            if(start)use=Q6_Q_and_QQ(use,Q6_Q_not_Q(Q6_Q_vsetq_R(4*start)));
            if(stop<32)use=Q6_Q_and_QQ(use,Q6_Q_vsetq_R(4*stop));
            *reinterpret_cast<V*>(dst)=Q6_V_vmux_QVV(use,a,load(dst));
#else
            for(int k=start;k<stop;k++){
                int i=(y-j.first_row)*pitch+(x+k)*4;
                auto a=j.a+(i-4*p),b=j.b+(i+4*(fx-p));
                if(pixel(a)!=pixel(b) || pixel(j.a+i)==pixel(j.b+i) ||
                   pixel(j.a+(i-4*q))==pixel(j.b+(i+4*(dx-q))))continue;
                if(odd){
                    auto left=j.a+(i+4*(p-fx));
                    if(pixel(left)!=pixel(j.b+(i+4*p)))continue;
                    for(int c=0;c<4;c++)dst[4*k+c]=avg(a[c],left[c]);
                }else memcpy(dst+4*k,a,4);
            }
#endif
        }
    }
    // The search sees only the two endpoints. A background match casts no
    // vote. Compare one residual pixel against an entire row of offsets.
    void find(const Job& j,int dx,int dy){
        constexpr int radius=8,height=radius*2+1,limit=384;
        if(diff(dx,0)>16 || diff(dy,0)>16)return;
#ifdef __hexagon__
        V votes[height]{};
        V one=Q6_V_vsplat_R(1);
#else
        int votes[height][32]{};
#endif
        int regions=0,points=0;
        int e=4*dx+dy*pitch;
        for(int y=16;y<H-16;y+=16)for(int x=16;x<=W-48;x+=32){
            int p=y*pitch+x*4;
#ifdef __hexagon__
            if(!Sheets::total(sad(load(j.a+p),load(j.b+(p+e)))))continue;
#endif
            bool region=false;
            for(int i=p;i<p+128;i+=4){
                uint32_t a=pixel(j.a+i);
                if(a==pixel(j.b+(i+e)))continue;
                region=true;
                if(points>=limit)break;
                points++;
                for(int r=0;r<height;r++){
                    auto q=j.b+(i+(r-radius)*pitch-16*4);
#ifdef __hexagon__
                    auto hit=Q6_Q_vcmp_eq_VwVw(load(q),Q6_V_vsplat_R(a));
                    votes[r]=Q6_Vw_condacc_QVwVw(hit,votes[r],one);
#else
                    for(int k=16-radius;k<=16+radius;k++)votes[r][k]+=a==pixel(q+4*k);
#endif
                }
            }
            if(region){
                ++regions;
                // This probe straddles two tiles.
                mark(x/32,y/32,2);
            }
        }
        if(points<12 || regions<2)return;
        int best=0,next=0;
        for(int r=0;r<height;r++){
#ifdef __hexagon__
            alignas(128) int scores[32];
            memcpy(scores,votes+r,128);
#else
            auto scores=votes[r];
#endif
            for(int x=-radius;x<=radius;x++){
                int t=scores[16+x];
                if(t>best){next=best;best=t;fx=x;fy=r-radius;}
                else next=high(next,t);
            }
        }
        active=best>=8 && best*4>=points && best>=next+2;
    }
    // A pair of foreground samples can agree even as the background moves
    // behind them. At a disocclusion use the visible background endpoint
    // only if exactly one of the two taps follows the foreground instead.
    void patch(const Job& source,int dx,int dy,int x,int first,int end,uint8_t* out)const{
        int qx=phase_math::nearest(dx,2),qy=phase_math::nearest(dy,2);
        int px=phase_math::nearest(fx,2),py=phase_math::nearest(fy,2);
#ifndef __hexagon__
        int d=dx*4+dy*pitch,f=fx*4+fy*pitch,q=qx*4+qy*pitch,p=px*4+py*pitch;
#endif
        int rx=diff(dx,0)+diff(fx,0),ry=diff(dy,0)+diff(fy,0);
        int start=high(0,rx-x),stop=low(32,W-rx-x);
        for(int y=high(first,ry);y<low(end,H-ry);y++){
            auto dst=out+(y-first)*pitch;
#ifdef __hexagon__
            auto eq=[](V l,V r){return Q6_Q_vcmp_eq_VwVw(l,r);};
            auto read=[&](const uint8_t* src,int sx,int sy){
                if(!start && stop==32)return load(src+((y+sy-source.first_row)*pitch+(x+sx)*4));
                return Project::Offset{x,sx*16,sy*16}.read(src,y-source.first_row,H-1-source.first_row);
            };
            V u=read(source.a,-px,-py),z=read(source.b,fx-px,fy-py);
            V l=read(source.a,-qx,-qy),r=read(source.b,dx-qx,dy-qy);
            auto clear=eq(l,r);
            auto supported=Q6_Q_and_QQ(eq(u,read(source.b,dx-px,dy-py)),
                                         eq(z,read(source.a,fx-px-dx,fy-py-dy)));
            auto front=Q6_Q_and_QQ(eq(u,z),Q6_Q_not_Q(Q6_Q_and_QQ(clear,supported)));
            auto left=eq(l,read(source.b,fx-qx,fy-qy));
            auto right=eq(r,read(source.a,dx-qx-fx,dy-qy-fy));
            auto hole=Q6_Q_and_QQ(Q6_Q_not_Q(clear),Q6_Q_xor_QQ(left,right));
            auto prior=load(dst);
            V value=Q6_V_vmux_QVV(front,u,Q6_V_vmux_QVV(hole,Q6_V_vmux_QVV(left,r,l),prior));
            if(start)value=Q6_V_vmux_QVV(Q6_Q_vsetq_R(start*4),prior,value);
            if(stop<32)value=Q6_V_vmux_QVV(Q6_Q_vsetq_R(stop*4),value,prior);
            *reinterpret_cast<V*>(dst)=value;
#else
            auto a=source.a+(y-source.first_row)*pitch+x*4;
            auto b=source.b+(y-source.first_row)*pitch+x*4;
            for(int k=start*4;k<stop*4;k+=4){
                auto u=pixel(a+(k-p)),z=pixel(b+(k+f-p));
                auto l=pixel(a+(k-q)),r=pixel(b+(k+d-q));
                if(u==z && (l!=r || u!=pixel(b+(k+d-p)) || z!=pixel(a+(k+f-p-d))))
                    memcpy(dst+k,&u,4);
                else if(l!=r){
                    bool left=l==pixel(b+(k+f-q)),right=r==pixel(a+(k+d-q-f));
                    if(left!=right)memcpy(dst+k,left?&r:&l,4);
                }
            }
#endif
        }
    }
};
} // namespace zr::adaptive
