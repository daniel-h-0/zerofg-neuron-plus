// Compare the fitted trajectory against rotation in 3D. Only the
// test knows the viewing direction, angular velocity and focal length.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "pipeline.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;
namespace {
struct LensTest {
    // Unit axis and total angle of a known turn, in radians.
    double f,angle,ax,ay,az;
    struct Point {double x,y,z;};
    Point rotate(double x,double y,double t)const{
        double c=std::cos(t*angle),s=std::sin(t*angle),k=(1-c)*(ax*x+ay*y+az*f);
        return {x*c+ax*k+s*(ay*f-az*y),
                y*c+ay*k+s*(az*x-ax*f),
                f*c+az*k+s*(ax*y-ay*x)};
    }
    View::Model known()const{
        double d=std::tan(angle*.5),k=W*W/(4*f*f);
        View::Model m;
        m.twist=true;
        m.p[0]=float(2*f*ay*d);
        m.p[1]=float(-2*f*ax*d);
        m.p[3]=float(W*az*d);
        m.p[4]=float(m.p[0]*k);
        m.p[5]=float(m.p[1]*k);
        m.rotation.chord(float(d*d));
        return m;
    }
    void check()const{
        auto m=known();
        double peak=0,center=0;
        int n=0,off=0;
        for(int y=-H/2+8;y<H/2;y+=16)for(int x=-W/2+8;x<W/2;x+=16){
            Project::Step step(View::coord(x),View::coord(y),m);
            for(double t:{-1.,-.75,-2./3,-.5,-.25,.25,.5,2./3,.75}){
                auto p=step.tap(0,float(t));
                int u=p.x*16+p.fx,v=p.y*16+p.fy;
                if(t==-1){
                    assert(u>=-32768 && u<=32767 && v>=-32768 && v<=32767);
                    if(u==-32768 || u==32767 || v==-32768 || v==32767)off++;
                }
                auto b=rotate(x,y,t);
                if(b.z<=0)continue;
                double bx=f*b.x/b.z,by=f*b.y/b.z;
                if(std::abs(bx)>=W/2 || std::abs(by)>=H/2)continue;
                peak=std::max({peak,std::abs(u/16.-(bx-x)),std::abs(v/16.-(by-y))});
                if(t==-1){
                    float a,bv;
                    View::symmetric(m,float((x+bx)/W),float((y+by)/W),a,bv);
                    center=std::max({center,std::abs(a-(x-bx)),std::abs(bv-(y-by))});
                }
                n++;
            }
        }
        assert(n>1000 && peak<.04 && center<.02);
        if(f<=W/24. && angle>.7)assert(off>100);
    }
};
void math(){
    for(double f:{1.2*W,.38*W,.13*W,.055*W,W/24.})for(double a:{.09,-.28,.48}){
        LensTest{f,a,.36,-.48,.8}.check();
        LensTest{f,-a,.48,.64,-.6}.check();
    }
    // Extreme roll and pitch near the edge. A .25 depth clamp
    // loses visible rays. An ill-conditioned center solve can
    // discard a real chord even when both endpoints are on screen.
    LensTest{W/24.,.802,.48,.64,-.6}.check();
    double z=-.72168,d=std::sqrt(1-z*z),p=4.82842;
    LensTest{W/24.,.802,d*std::sin(p),d*std::cos(p),z}.check();
}
using Bytes=std::vector<uint8_t>;
void paint(const LensTest& scene,Bytes& a,double t){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        auto p=scene.rotate(x+.5-W/2,y+.5-H/2,-t);
        double k=1/std::sqrt(p.x*p.x+p.y*p.y+p.z*p.z);
        double u=p.x*k,v=p.y*k,w=p.z*k;
        double color=124+31*std::sin(11*u+19*v-13*w)+29*std::sin(30*u-18*v+16*w)
                      +18*std::cos(53*u+35*v+6*w)+13*std::sin(27*u-85*v+72*w)
                      +21*(std::cos(25*u+13*v+17*w)>0?1:-1);
        auto dst=a.data()+y*pitch+4*x;
        for(int i=0;i<3;i++)dst[i]=uint8_t(color+.5);
        dst[3]=255;
    }
}
void solve(LensTest scene){
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Bytes a(bytes),b(bytes),out(bytes),truth(bytes);
    paint(scene,a,-.5);paint(scene,b,.5);paint(scene,truth,0);
    Job j{state.get(),a.data(),b.data(),out.data(),0,62,2,false};
    Work w{j,levels.get(),1,false,plans.get()};
    for(int order:{1,-1}){
        w.run();
        long long error=0,hold=0;
        for(int y=H/6;y<5*H/6;y++)for(int x=W/5;x<4*W/5;x++){
            int p=y*pitch+4*x;
            error+=diff(out[p],truth[p]);hold+=diff(j.a[p],truth[p]);
        }
        auto& q=w.camera;
        assert(!j.cut && q.valid && q.model.twist && w.projected);
        assert(error*10<hold);
        auto m=scene.known();
        for(int i:{0,1,3}){
            assert(std::abs(q.model.p[i]-order*m.p[i])<1.);
        }
        std::swap(j.a,j.b);
    }
    // Test the worker error path with the right source order.
    for(int i=0;i<eh;i++)w.prepare_row(i);
    w.prepared();
    auto m=scene.known();
    if(scene.f<.06*W){
        // Accurate roll, large underestimate of radial growth.
        View weak;
        weak.model=m;
        weak.valid=true;
        weak.ratio=weak.relative=.55f;
        weak.model.twist=false;
        weak.model.rotation={};
        weak.model.p[4]*=.25f;
        weak.model.p[5]*=.25f;
        assert(Bank::polish(j,weak,w.levels,[](auto fn,void* ptr,int tasks){
            for(int i=tasks;i-->0;)fn(ptr,i,0);
            return 0;
        })==0);
        assert(weak.model.twist && weak.valid && weak.ratio<.1f);
        for(int i:{4,5})assert(std::abs(weak.model.p[i]-m.p[i])<4.);
    }
    for(int stop=1;stop<40;stop++){
        View out;
        int calls=0;
        Bank z{m.p[0],m.p[1],m.p[3],float(W*W/(4*scene.f*scene.f))};
        int rc=z.fit(j,[&](auto fn,void* ptr,int tasks){
            if(++calls==stop)return 49;
            for(int i=0;i<tasks;i++)fn(ptr,i,0);
            return 0;
        },out,w.levels);
        if(!rc){
            assert(calls>=10 && calls==stop-1 && out.valid && out.model.twist);
            return;
        }
        assert(rc==49 && calls==stop && !out.valid);
    }
    assert(false);
}
} // namespace
int main(){
    math();
    solve(LensTest{.38*W,.22,.36,-.48,.8});
    solve(LensTest{.052*W,.11,.36,-.48,.8});
    std::printf("%dp combined turn checks passed\n",H);
}
