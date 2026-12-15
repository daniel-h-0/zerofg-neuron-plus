// A fixed-axis rectilinear turn, fitted directly to both luma grids.
#pragma once
#include "view.h"

namespace zr::adaptive {
struct Orbit {
    static constexpr int step=View::step;
    float x,y,k;
    float norm()const{return (x*x+y*y)*(1.f/(W*W));}
    // x,y describe the displacement between the two images of the
    // central ray at half time, in pixels from A to B. The fitted
    // curvature k = tan(horizontal field of view / 2)^2.
    // Fit only these three parameters. This keeps changes in apparent
    // focal length from explaining a foreground object as a shear.
    struct Eq {
        float a=0,b=0,c=0,d=0,e=0,f=0,p=0,q=0,r=0;
        float support=0;
        int count=0;
        void add(float i,float j,float k,float z,float w){
            support+=w;
            ++count;
            float l=i*w,m=j*w,n=k*w;
            a+=l*i;b+=l*j;c+=l*k;d+=m*j;e+=m*k;f+=n*k;
            p+=l*z;q+=m*z;r+=n*z;
        }
        void merge(const Eq& t){
            support+=t.support;count+=t.count;
            a+=t.a;b+=t.b;c+=t.c;d+=t.d;e+=t.e;f+=t.f;
            p+=t.p;q+=t.q;r+=t.r;
        }
        bool solve(float& tx,float& ty,float& dk){
            a+=.05f;d+=.05f;f+=.05f;
            float g=b/a,h=c/a;
            d-=b*g;e-=c*g;q-=p*g;f-=c*h;r-=p*h;
            if(!(d>.01f))return false;
            float j=e/d;
            f-=e*j;r-=q*j;
            if(!(f>.01f))return false;
            dk=r/f;ty=(q-e*dk)/d;tx=(p-b*ty-c*dk)/a;
            return View::absf(tx)<96 && View::absf(ty)<96 && View::absf(dk)<W/3;
        }
    };
    struct Fit {
        const Job& j;
        Orbit& o;
        int iteration=0;
        Eq part[View::jobs]{};
    };
    static void update(void* ptr,int slot,int){
        auto& t=*static_cast<Fit*>(ptr);
        auto& o=t.o;
        const auto& a=t.j.s->g[t.j.src&1];
        const auto& b=t.j.s->g[1-(t.j.src&1)];
        auto& e=t.part[slot];e={};
        int it=t.iteration;
        float scale=it<3?1.f/225:it<5?1.f/64:1.f/25;
        float n=o.norm(),q=o.k*n;
        float inv=1/(1+q);
        constexpr float unit=4.f/W;
        for(int y=2+it*3%step+slot*step;y<qh-2;y+=step*View::jobs)for(int x=2+it*5%step;x<qw-2;x+=step){
            int ox=it<2?0:2*((x/step+y/step)&1),oy=it<2?0:2*(x/step&1);
            float u=View::coord(4*x+2+ox-W/2),v=View::coord(4*y+2+oy-H/2);
            // At the midpoint of a pair of samples the scalar perspective
            // correction d satisfies
            //   (1+q)d = k (u*x+v*y) (1-d²/W²).
            // Use the bounded rational approximation to the small root.
            // Differentiate the equation implicitly for the three columns.
            float z=u*o.x+v*o.y,proj=z*o.k*inv;
            float h=proj*proj*(1.f/(W*W));
            float delta=proj*(1+2*h)/(1+h*(3+h));
            float dx=.125f*(o.x+u*delta),dy=.125f*(o.y+v*delta);
            float xx=x+.25f*ox,yy=y+.25f*oy;
            if(!View::inside(xx,yy,dx,dy))continue;
            auto p=View::sample(a,xx-dx,yy-dy),r=View::sample(b,xx+dx,yy+dy);
            float diff=p.value-r.value,w=1/(1+scale*diff*diff);
            float gx=.125f*(p.dx+r.dx),gy=.125f*(p.dy+r.dy);
            float s=(gx*u+gy*v)/(1+q+2.f/(W*W)*o.k*z*delta);
            float b1=s*(1-delta*delta*(1.f/(W*W)));
            float b2=s*delta;
            float i=gx+o.k*(u*b1-o.x*b2*(2.f/(W*W)));
            float j=gy+o.k*(v*b1-o.y*b2*(2.f/(W*W)));
            e.add(i,j,unit*(z*b1-n*b2),diff,w);
        }
    }
    template<class Run>
    int fit(const Job& j,Run run,View& result){
        Fit t{j,*this};
        constexpr float unit=4.f/W;
        bool weak=false;
        for(int r=0;r<8;r++){
            t.iteration=r;
            int rc=run(update,&t,View::jobs);if(rc)return rc;
            Eq a=t.part[0];for(int i=1;i<View::jobs;i++)a.merge(t.part[i]);
            // Even a good seed can initially miss sharp texture. The
            // first two passes use different sites and the same generous
            // brightness tolerance. Stop this proposal only when neither
            // pass supports it. Other motion models remain available.
            if(j.mode>=63 && r<2){
                bool poor=5*a.support<2*a.count;
                if(poor && weak)return 0;
                weak=poor;
            }
            float dx,dy,dk;if(!a.solve(dx,dy,dk))return 0;
            float mag=View::absf(dx)+View::absf(dy)+View::absf(dk);
            float rate=mag>42?42/mag:r>=4?.9f:1.f;
            x+=rate*dx;y+=rate*dy;k+=rate*unit*dk;
            if(k<-.04f || k>8 || k*norm()>.18f ||
               View::absf(x)>.45f*W || View::absf(y)>.69f*H)return 0;
            if(r>=4 && mag<.12f)break;
        }
        if(k<.018f)return 0;
        // The central chord is proportional to 2*tan(theta/2).
        // Convert it to tan(theta) for the endpoint-to-endpoint model.
        float gain=1/(1-k*norm());
        View::Model& m=result.model;
        m.oblique=true;
        m.p[0]=gain*x;m.p[1]=gain*y;
        m.p[4]=m.p[0]*k;m.p[5]=m.p[1]*k;
        if(m.variation()>W*.5f || m.flat())return 0;
        for(auto& c:m.p)c=View::nearest(128*c)*(1.f/128);
        View::Batch b{j,m};b.u=m.p[0];b.v=m.p[1];
        int rc=run(View::Batch::validate,&b,View::jobs);if(rc)return rc;
        if(result.accept(b)){
            // Recover steep pitches with little vertical overlap only
            // when a large majority of independent matches support it.
            if(!result.continuity && result.ratio<.21f && result.relative<.29f && View::absf(m.p[1])>.4f*H){
                int support=0,wins=0;
                for(auto& part:b.t){support+=part.support;wins+=part.wins;}
                if(support>70 && 3*wins>2*support)result.continuity=true;
            }
            m.rotation.prepare(m.p);
            result.valid=result.continuity && result.ratio<.25f && result.relative<.41f;
        }
        return 0;
    }
};
} // namespace zr::adaptive
