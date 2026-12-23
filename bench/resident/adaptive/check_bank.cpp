// Compare the fitted trajectory against rotation in 3D. Only the
// test knows the viewing direction, angular velocity and focal length.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "check_project.h"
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
        m.twist=true;m.rim=k>145;
        m.p[0]=float(2*f*ay*d);
        m.p[1]=float(-2*f*ax*d);
        m.p[3]=float(W*az*d);
        m.p[4]=float(m.p[0]*k);
        m.p[5]=float(m.p[1]*k);
        m.rotation.chord(float(d*d));
        return m;
    }
    // Given a known visible correspondence, factor its root out
    // of the midpoint equation in double precision. Check whether
    // either remaining root also puts both ends on screen.
    bool ambiguous(double x,double y,double bx,double by,double depth)const{
        double u=(x+bx)/W,v=(y+by)/W,h=(f-depth)/(f+depth);
        double d=std::tan(.5*angle),k=W*W/(4*f*f);
        double dx=2*f*ay*d/W,dy=-2*f*ax*d/W,r=az*d;
        double s=k*(u*dx+v*dy),w=r*k*(dy*u-dx*v);
        double z=1+k*(dx*dx+dy*dy)+w,t=r*r-w;
        assert(std::abs(s+z*h+h*h*(t*h-s))<1e-9);
        if(std::abs(z-2*s*h+3*t*h*h)<.0201)return true;
        double b=t*h-s,c=b*h+z,disc=b*b-4*t*c;
        if(disc<0 || t<=0)return false;
        for(double sign:{1.,-1.}){
            double q=(sign*std::sqrt(disc)-b)/(2*t);
            if(std::abs(q)>=1)continue;
            double l=dx-v*r-u*q,m=dy+u*r-v*q,a=r*q,div=1+a*a;
            if(std::abs(u)+std::abs((l-a*m)/div)<1 &&
               std::abs(v)+std::abs((m+a*l)/div)<double(H)/W)return true;
        }
        return false;
    }
    void check()const{
        auto m=known();
        double peak=0,center=0;
        int n=0,off=0,skipped=0,ends=0;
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
                    ++ends;
                    if(m.rim && ambiguous(x,y,bx,by,b.z)){
                        assert(a==4*W && bv==4*W);
                        ++skipped;
                        continue;
                    }
                    center=std::max({center,std::abs(a-(x-bx)),std::abs(bv-(y-by))});
                }
                n++;
            }
        }
        assert(n>1000 && peak<.04 && center<.02);
        assert(skipped*50<ends);
        if(m.rim && angle>.7)assert(skipped>0);
        if(f<=W/24. && angle>.7)assert(off>100);
    }
};
void math(){
    for(double f:{1.2*W,.38*W,.13*W,.055*W,W/24.,W/32.})for(double a:{.09,-.28,.48}){
        LensTest{f,a,.36,-.48,.8}.check();
        LensTest{f,-a,.48,.64,-.6}.check();
    }
    // Extreme roll and pitch near the edge. A .25 depth clamp
    // loses visible rays. An ill-conditioned center solve can
    // discard a real chord even when both endpoints are on screen.
    LensTest{W/24.,.802,.48,.64,-.6}.check();
    double z=-.72168,d=std::sqrt(1-z*z),p=4.82842;
    LensTest{W/24.,.802,d*std::sin(p),d*std::cos(p),z}.check();
    LensTest{W/32.,.802,d*std::sin(p),d*std::cos(p),z}.check();
}
using Bytes=std::vector<uint8_t>;
void paint(const LensTest& scene,Bytes& a,double t,double scale=1){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        auto p=scene.rotate((x+.5-W/2)*scale,(y+.5-H/2)*scale,-t);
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

void votes(Meridian& m){
    using M=Meridian;
    // Sum each roll on its own, clamping to the last measured column.
    // Check the winning cost and the full tie break in every row.
    for(int j=M::rows;j-->0;){
        int y=j-M::radius;
        M::Pick want;
        for(int x=-M::radius;x<=M::radius;x++){
            if(x*x+y*y>M::radius*M::radius)continue;
            for(int k=0;k<4;k++){
                float norm=M::Pick{x,y,k,0}.proposal().momentum();
                for(int w=-M::roll;w<=M::roll;w++){
                    if(norm+w*w*M::sweep*M::sweep>=.098f)continue;
                    int score=0;
                    for(int dir=0;dir<M::directions;dir++){
                        float a=M::east[dir],b=M::north(dir);
                        int row=View::nearest(a*x+b*y)+M::radius;
                        float shift=(a*y-b*x)*(M::arc/M::sweep);
                        int i=View::nearest(shift*M::lenses[k])+w;
                        int col=std::clamp(i,-M::yaw,M::yaw)+M::pad+M::yaw;
                        score+=m.field[dir].cost[row][col];
                    }
                    if(score<want.cost)want={x,y,k,w,score};
                }
            }
        }
        m.best[j]=M::Pick{};
        M::vote(&m,j,0);
        auto p=m.best[j];
        assert(p.x==want.x && p.y==want.y && p.lens==want.lens &&
               p.spin==want.spin && p.cost==want.cost);
    }
}

void proposals(Turn& t,const Job& j){
    Meridian m{t.a,t.b,{}};
    for(int i=0;i<Meridian::directions;i++)Meridian::measure(&m,i,0);
    votes(m);
    for(auto& f:m.field)for(auto& row:f.cost)for(auto& u:row)u=Meridian::ceiling;
    votes(m);
    for(int stop=1;stop<=2;stop++)for(int wide:{0,1,2}){
        View v;
        int calls=0;
        // Simulate the previous camera pass leaving arbitrary bytes. The
        // two worker stages borrow only this session's proposal storage.
        memset(j.s->camera,0xa5,sizeof(j.s->camera));
        auto run=[&](auto task,void* data,int count){
            assert(data==j.s->camera);
            if(++calls==stop)return 73;
            for(int i=count;i-->0;)task(data,i,0);
            return 0;
        };
        int rc=wide==2?Compass::attempt<true>(t,j,v,run):
               wide?Meridian::recover(t,j,v,run):Compass::attempt(t,j,v,run);
        assert(rc==73 && calls==stop && !v.valid);
    }
}
void horizon(Turn& turn,const Job& j){
    using Grid=Compass::Horizon;
    Grid h{turn};
    auto trap=[](auto,void*,int){return 75;};
    View v;
    assert(h.recover(j,v,trap,nullptr)==75 && !v.valid);
    Compass::Reserve optional;
    assert(!optional.recover(turn,j,v,trap,nullptr));
    optional.count=1;
    assert(optional.recover(turn,j,v,trap,nullptr)==75 && !optional.turn && !v.valid);
    for(int slot=3;slot>=0;slot--){
        Grid::grade(&h,slot,0);
        const auto& q=h.sample[slot];
        Bank reverse{-q.z.x,-q.z.y,-q.z.r,q.z.k};
        int forward=Bank::score<4,20>(turn.a,turn.b,q.z.axes());
        int backward=Bank::score<4,20>(turn.b,turn.a,reverse.axes());
        assert(forward==backward);
        // A compiler may contract a product at runtime even when
        // its constant evaluator rounds the two operations apart.
        assert(diff(forward,q.cost)<=32);
        for(int i=0;i<Grid::per;i++){
            Grid::Row r;
            auto bank=Grid::guess(slot,i);
            r.compute(bank);
            assert(r.n>=0 && r.n<=Grid::sites);
            int sum=24*(Grid::sites-r.n);
            for(int n=0;n<r.n;n++){
                auto p=r.taps[n];
                assert(p.x<ew && p.y<eh && p.u<ew && p.v<eh);
                sum+=low(32,diff(turn.a.row(p.y)[p.x],turn.b.row(p.v)[p.u]));
            }
            assert((sum==Bank::score<4,20>(turn.a,turn.b,bank.axes())));
        }
    }
}

void solve(LensTest scene,int mode){
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Bytes a(bytes),b(bytes),out(bytes),truth(bytes);
    paint(scene,a,-.5);paint(scene,b,.5);paint(scene,truth,0);
    Job j{state.get(),a.data(),b.data(),out.data(),0,mode,2,false};
    Work w{j,levels.get(),1,false,plans.get()};
    for(int order:{1,-1}){
        w.run();
        if(mode>=63){
            Turn t(w.levels,j.src&1);
            proposals(t,j);
            if(mode>=67)horizon(t,j);
        }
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
// A short turn at a wide angle. The initial non-rotational fit has
// little center motion and roll. Only its outer curvature requests a
// retry. No extra fit is allowed on the mode 62 control.
void repeated(){
    auto s=std::make_unique<State>();
    constexpr int n=(nx/2)*((ny+1)/2);
    auto pattern=[&](int total,int small){
        int i=0;
        for(int y=0;y<ny;y+=2)for(int x=0;x<nx;x+=2,i++){
            auto& a=s->coarse[y][x];
            auto& b=s->coarse[y][x+1];
            a=b={0,0,0};
            if(i<total){
                a=b={-24,8,0};
                if(i<small)a.y=b.y=0;
                a.cost=14;
            }else if(i&1)b.y=8;
        }
        return Bank::repeated(*s);
    };
    int total=(n+5)/6,small=(n+15)/16;
    assert(!pattern(0,0));
    assert(!pattern(total-1,small));
    assert(!pattern(total,small-1));
    assert(pattern(total,small));
}
void shallow(){
    LensTest scene{W*.074,.044,.8,.48,.36};
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Bytes a(bytes),b(bytes);
    paint(scene,a,-.5);paint(scene,b,.5);
    Job j{state.get(),a.data(),b.data(),nullptr,0,62,2,false};
    Work w{j,levels.get(),3};
    for(int i=0;i<eh;i++)w.prepare_row(i);
    auto m=scene.known();
    View v;
    v.model=m;
    v.valid=true;
    v.ratio=v.relative=.58f;
    v.model.twist=false;
    v.model.rotation={};
    v.model.p[4]*=.9f;v.model.p[5]*=.9f;
    int calls=0;
    auto run=[&](auto f,void* data,int n){
        ++calls;
        for(int i=n;i-->0;)f(data,i,0);
        return 0;
    };
    assert(!Bank::polish(j,v,w.levels,run) && !calls && !v.model.twist);
    j.mode=63;
    assert(!Bank::polish(j,v,w.levels,run) && calls && v.valid && v.model.twist);
    for(int i:{0,1,3,4,5})assert(std::abs(v.model.p[i]-m.p[i])<2.);
}
// A small focal change can share the same well-supported rotation
// seed. It must improve both residual checks before leaving that
// trajectory. Preserve the original on weak input or dispatch failure.
void relaxed(double scale){
    LensTest scene{.38*W,.12,.36,-.48,.8};
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Bytes a(bytes),b(bytes);
    paint(scene,a,-.5);
    paint(scene,b,.5,scale);
    Job j{state.get(),a.data(),b.data(),nullptr,0,64,2,false};
    Work w{j,levels.get(),1};
    for(int i=0;i<eh;i++)w.prepare_row(i);
    View v;
    v.model=scene.known();
    View::Batch batch{j,v.model};
    batch.u=v.model.p[0];batch.v=v.model.p[1];
    for(int i=0;i<View::jobs;i++)View::Batch::validate(&batch,i,0);
    v.valid=v.accept(batch);
    assert(v.valid && v.continuity);
    // A fit ends once its steps lead nowhere. Take the number of tasks
    // from the undisturbed first run, then fail an early one, one in
    // the middle and the last.
    int full=0;
    for(int pick=0;pick<4;pick++){
        const int stop=pick<2?pick:pick==2?full-2:full;
        int calls=0;
        View trial=v;
        int rc=Project::relax(j,trial,[&](auto task,void* ctx,int count){
            if(++calls==stop)return 43;
            for(int i=count;i-->0;)task(ctx,i,0);
            return 0;
        });
        if(scale==1.020){
            assert(!Project{v}.strong() && !calls && !rc);
            if(!pick)full=13;
        }else{
            assert(Project{v}.strong());
            if(!stop)full=calls;
            assert(full>=6 && full<=13 && calls==(stop?stop:full) && rc==(stop?43:0));
        }
        if(!stop && scale==1.010){
            assert(!trial.model.twist && !trial.model.rotation.bend && trial.continuity);
            assert(trial.ratio<.25f*v.ratio && trial.relative<.25f*v.relative);
            assert(std::abs(trial.model.p[2]+.005*W)<.4);
        }else{
            assert(trial.model.twist && trial.model.rotation.bend==v.model.rotation.bend);
            assert(trial.ratio==v.ratio && trial.relative==v.relative);
            for(int i=0;i<8;i++)assert(trial.model.p[i]==v.model.p[i]);
        }
    }
    // A strong residual on its own cannot override a cut.
    v.continuity=false;
    assert(!Project::relax(j,v,[](auto,void*,int){return 65;}));
}
// A fast turn can leave just the middle two columns of sectors in
// common. Two independent grids have to support the same trajectory.
void narrow(){
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Bytes a(bytes),b(bytes);
    LensTest scene{1.16*W,2*std::atan(.30/1.16),0,.96,.28};
    paint(scene,a,-.5);paint(scene,b,.5);
    Job j{state.get(),a.data(),b.data(),nullptr,0,65,2,false};
    Work w{j,levels.get(),1};
    for(int i=0;i<eh;i++)w.prepare_row(i);
    auto m=scene.known();
    View::Batch batch{j,m};
    auto& p=batch.t[1];
    for(int i=0;i<8;i++){
        auto& q=batch.t[i%4].sectors[i];
        q[0]=i<6?16:80;q[2]=96;
    }
    p.support=112;p.wins=90;p.strong=56;
    assert(Bank::supported(batch));
    --p.wins;assert(!Bank::supported(batch));++p.wins;
    --p.strong;assert(!Bank::supported(batch));++p.strong;
    --p.support;assert(!Bank::supported(batch));++p.support;
    batch.t[0].sectors[8][2]=96;batch.t[0].sectors[8][0]=64;
    assert(!Bank::supported(batch));
    batch.t[0].sectors[8][2]=64;
    assert(Bank::supported(batch));
    batch.t[0].sectors[0][2]=64;
    assert(!Bank::supported(batch));
    int full=0;
    for(int mode:{65,64})for(int pick=0;pick<4;pick++){
        const int stop=pick<2?pick:full-3+pick;
        j.mode=mode;
        Bank z{m.p[0],m.p[1],m.p[3],float(W*W/(4*scene.f*scene.f))};
        View v;
        int calls=0;
        auto run=[&](auto f,void* data,int n){
            if(++calls==stop)return 49;
            for(int i=n;i-->0;)f(data,i,0);
            return 0;
        };
        int rc=z.fit(j,run,v,w.levels,10,false,true);
        assert(rc==(stop && calls==stop?49:0));
        if(stop || mode==64){
            assert(!v.valid && !v.partial);
            if(mode==64)assert(calls<full || calls==stop);
            else assert(calls==stop);
        }else{
            full=calls;
            assert(calls>=6 && calls<=14 && v.valid && v.partial && v.continuity && Project{v}.strong());
            assert(v.ratio<.06f && v.relative<.08f);
            assert(!Project::relax(j,v,[](auto,void*,int){return 77;}));
        }
    }
}

// Test a small roll starting from a general estimate. Neither a
// failed update nor a discontinuous input can promote a new fit.
void constrain(){
    LensTest scene{.38*W,.12,.36,-.48,.8};
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Bytes a(bytes),b(bytes);
    paint(scene,a,-.5);paint(scene,b,.5);
    Job j{state.get(),a.data(),b.data(),nullptr,0,65,2,false};
    Work w{j,levels.get(),1};
    for(int i=0;i<eh;i++)w.prepare_row(i);
    View v;
    v.model=scene.known();
    v.model.twist=false;v.model.rotation={};
    v.valid=v.continuity=true;
    int full=0;
    for(int pick=0;pick<4;pick++){
        const int stop=pick<2?pick:pick==2?full-2:full;
        View trial;
        int calls=0;
        auto run=[&](auto f,void* data,int n){
            if(++calls==stop)return 61;
            for(int i=n;i-->0;)f(data,i,0);
            return 0;
        };
        assert(Bank::constrain(j,v,trial,w.levels,run,nullptr)==(stop?61:0));
        if(!stop)full=calls;
        assert(full>=5 && full<=13 && calls==(stop?stop:full) && trial.valid==!stop);
        if(!stop)assert(trial.continuity && trial.model.twist && trial.ratio<.05f);
    }
    View trial;
    auto trap=[](auto,void*,int){return 61;};
    v.translation=true;
    assert(!Bank::constrain(j,v,trial,w.levels,trap,nullptr));
    v.translation=v.continuity=false;
    assert(!Bank::constrain(j,v,trial,w.levels,trap,nullptr) && !trial.valid);
    v.continuity=true;v.ratio=v.relative=.1f;
    for(int axis:{0,1}){
        v.model={};
        v.model.p[axis]=.15f*W;
        v.model.p[4+axis]=.10f*W;
        v.model.p[1-axis]=.08f;
        v.model.p[5-axis]=.25f;
        v.model.p[3]=.125f;
        assert(!Bank::constrain(j,v,trial,w.levels,trap,nullptr) && !trial.valid);
    }
}

// A correct displacement can land between the integer grid samples.
// Abort only when loss remains high on both of the last two lattices.
void test_progress(){
    auto s=std::make_unique<State>();
    Job j{s.get(),nullptr,nullptr,nullptr,0,68,2,false};
    for(int a=0;a<2;a++)for(int y=0;y<qh;y++)for(int x=0;x<qw;x++)
        s->g[a].y[y][edge+x]=uint8_t((x-2*a)*71+y*31);
    for(int wrong=0;wrong<4;wrong++){
        View::Model m;
        View::Batch b{j,m};
        for(int k=2;k<=3;k++){
            b.k=k;
            m.p[0]=wrong&(1<<(k-2))?-8:8;
            for(int t=View::jobs;t-->0;)View::Batch::improve<true>(&b,t,0);
            if(k==2)assert(!b.stalled());
        }
        assert(b.stalled()==(wrong==3));
    }
}
} // namespace
int main(){
    test_progress();
    {
        auto state=std::make_unique<State>();
        auto mask=std::make_unique<fixed::Overlay>();
        Bytes mem(3*bytes);
        assert(fixture::check_rescue(*state,mem.data(),*mask));
    }
    math();
    repeated();
    shallow();
    narrow();
    constrain();
    // A trial that wins by ignoring more sites has no advantage
    // when compared over the common set.
    {
        Job j{};
        View::Model a,b;
        Bank::Overlap score{j,a,b,nullptr};
        score.part[0]={100,89,31};
        assert(!score.better());
        score.part[1]={0,0,1};
        assert(score.better());
        score.part[2]={0,1,20};
        assert(!score.better());
    }
    for(double scale:{1.,1.010,1.020})relaxed(scale);
    for(int mode:{62,63,64,65,67,68}){
        solve(LensTest{.38*W,.22,.36,-.48,.8},mode);
        solve(LensTest{.052*W,.11,.36,-.48,.8},mode);
    }
    std::printf("%dp combined turn checks passed\n",H);
}
