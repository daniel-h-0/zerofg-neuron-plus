// A short history of successful real pairs in one resident session.
// Only synthesis consumes it. Neither the estimator nor the motion
// record for the next real frame depends on an interpolation time.
#pragma once
#include "view.h"

namespace zr::adaptive {
struct Acceleration {
    bool active=false;
    View::Model change{};
};
struct CameraSequence {
    int count=0,next=0;
    bool reliable=false;
    unsigned period=0;
    View::Model last{},slope{},earlier{};
    float energy=0;
    static float norm(const View::Model& m){
        auto p=m.p;
        // Weight roll and curvature at representative screen radii.
        return p[0]*p[0]+p[1]*p[1]+.5f*p[3]*p[3]+.125f*(p[4]*p[4]+p[5]*p[5]);
    }
    static float product(const View::Model& a,const View::Model& b){
        auto p=a.p,q=b.p;
        return p[0]*q[0]+p[1]*q[1]+.5f*p[3]*q[3]+.125f*(p[4]*q[4]+p[5]*q[5]);
    }
    static View::Model subtract(const View::Model& a,const View::Model& b){
        View::Model d;
        for(int i=0;i<8;i++)d.p[i]=a.p[i]-b.p[i];
        return d;
    }
    static View::Model scaled(View::Model m,float scale){
        for(auto& p:m.p)p*=scale;
        return m;
    }
    void advance(int slot,bool whole,const View& v,Acceleration& out,unsigned elapsed){
        out={};
        if(!slot || slot!=next)count=0;
        if(!elapsed || !whole || !v.valid || !v.continuity || !v.guide || v.partial || v.translation ||
           v.model.shape!=View::Model::General || !(v.ratio<.35f && v.relative<.55f)){
            count=0;
            return;
        }
        constexpr float scale=W/1280.f;
        auto p=v.model.p;
        float radial=p[0]*p[4]+p[1]*p[5],span=p[0]*p[0]+p[1]*p[1];
        bool good=v.ratio<.30f && v.relative<.52f && View::absf(p[2])<=W/160.f &&
                  (span==0 || View::absf(radial)<5.f*span);
        float value=norm(v.model);
        // Express both velocities over this interval, then use the
        // distance between their centers to recover a*dt^2. At equal
        // spacing this is just the change of displacement.
        float ratio=count?float(elapsed)/period:1.f;
        if(ratio<.5f || ratio>2.f)count=0;
        auto delta=count?scaled(subtract(v.model,scaled(last,ratio)),2.f*ratio/(1+ratio)):View::Model{};
        float weight=ratio*ratio;
        int depth=1;
        if(count && reliable && good){
            float prior=energy*weight;
            float slower=value<prior?value:prior;
            float a=norm(delta);
            if(slower>=576*scale*scale && a<1296*scale*scale && a<=.25f*slower){
                // A zoom or tangential cross term can jump while the
                // center and roll look smooth. Do not apply an unbounded
                // shift in the corners on the strength of that evidence.
                const auto x=delta.p;
                float other=x[2]*x[2]+.25f*(x[6]*x[6]+x[7]*x[7]);
                if(count>=2 && a>=4*scale*scale && a<=.16f*slower &&
                   other<=4*a && other<=576*scale*scale &&
                   norm(subtract(delta,scaled(slope,weight)))<a){
                    // Two adjacent slopes can agree on a camera shake.
                    // Compare with the preceding interval, normalized to
                    // the current interval just like the nearest slope.
                    out.active=true;out.change=delta;
                    if(count>=3 && weight*product(earlier,delta)<-.25f*a){
                        if(product(delta,slope)+weight*product(earlier,slope)<.5f*weight*norm(slope))
                            out.active=false;
                        else out.change=scaled(delta,.5f);
                    }
                }
                if(count>=2){
                    earlier=scaled(slope,weight);
                    depth=3;
                }else depth=2;
            }
        }
        count=depth;next=slot+1;period=elapsed;
        last=v.model;slope=delta;energy=value;reliable=good;
    }
};
} // namespace zr::adaptive
