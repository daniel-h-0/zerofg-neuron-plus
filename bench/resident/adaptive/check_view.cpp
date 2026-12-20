// Exercise a known camera without sending any of its pose to the
// estimator. Also check the limits of the rolling two-source window.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "bands.h"
#include "check_meter.h"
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
using namespace zr::adaptive::fixture;
using Model=View::Model;
static int reverse_tasks(void(*fn)(void*,int,int),void* context,int n){
    for(int i=n;i-->0;)fn(context,i,0);
    return 0;
}
static void algebra(){
    Model known{{15,-6,3,4,7,-5,2,-1}};
    View::Equations joint,single;
    for(int i=-7;i<=7;i++)for(int j=-4;j<=4;j++){
        float x=i*.125f,y=j*.125f,u,v;
        known.at(x,y,u,v);
        float w=1.f/(1.f+std::abs(i)+std::abs(j));
        joint.pair(x,y,u,v,w);
        single.add(1,0,x,y,u,w);
        single.add(0,1,x,y,v,w);
    }
    for(int i=0;i<8;i++)for(int k=i;k<=8;k++)
        assert(std::abs(joint.h[i][k]-single.h[i][k])<.0004f);
    Model fit;
    assert(joint.solve(fit,0));
    for(int i=0;i<8;i++)assert(std::abs(known.p[i]-fit.p[i])<.001f);
    Model flat{{10,0,0,0,-18,0,18,0}};
    assert(flat.flat() && !known.flat());
    View bad;
    bad.model.shape=Model::Equidistant;
    bad.model.calibrate();
    assert(bad.model.radius==0);
    assert(bad.motion(10,15).x==0);
    for(int f=-160;f<=160;f++){
        Project::Offset off(0,f,-f);
        assert(16*off.x+off.fx==f && 16*off.y+off.fy==-f);
        off.sharpen();
        assert(off.fx>=0 && off.fx<16 && off.fy>=0 && off.fy<16);
        assert(16*off.x+off.fx==-(16*off.y+off.fy));
    }
    Project::Offset last(0,0,16);
    assert(last.local(200,518,0) && !last.local(200,519,0));
    assert(!last.local(96,128,128));
    assert(last.local(H-32,H,H-Project::window_rows));
}
// Compare all five synthesis phases to directly rotating a ray and
// projecting it back. Positions are measured in original pixels.
static void trajectory(){
    for(float focal:{W*.2f,W*.5f,W*1.25f})for(float turn:{-.047f,.036f}){
        Model m;
        m.p[0]=focal*std::tan(turn);
        m.p[4]=m.p[0]*(W*.5f/focal)*(W*.5f/focal);
        for(int y:{-H/2+2,0,H/2-1})for(int x:{-W/2+4,0,W/2-3}){
            Project::Step step(View::coord(x),View::coord(y),m);
            for(int n=2;n<=4;n++)for(int k=1;k<n;k++)for(int dir:{-1,1}){
                float t=dir*float(k)/n,theta=turn*t;
                auto a=step.tap(0,t);
                float z=std::cos(theta)-x/focal*std::sin(theta);
                float dx=(x*std::cos(theta)+focal*std::sin(theta))/z-x;
                float dy=y/z-y;
                assert(std::abs(a.x+a.fx/16.f-dx)<.06f);
                assert(std::abs(a.y+a.fy/16.f-dy)<.06f);
            }
        }
    }
}
void turn(Bytes& a,float angle){
    float f=W*.32f,c=std::cos(angle),s=std::sin(angle);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        float u=x+.5f-W/2,v=y+.5f-H/2;
        float z=c-u/f*s;
        float px=(u*c+f*s)/z,py=v/z;
        int i=int(std::floor(px/14)),j=int(std::floor(py/14));
        put(a,x,y,hash(i,j));
    }
}
void scroll(Bytes& a,int t,bool layers){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        int u=x+t*(layers && y<H/2?-8:24),v=y+(layers?0:8*t);
        put(a,x,y,hash((u+120)/8,(v+120)/8));
    }
}
void prepare(Work& w){
    for(int i=0;i<eh;i++)w.prepare_row(i);
    w.prepared();
    if(w.kind==Pair::Maybe)for(int i=0;i<eh;i++)w.compare(i);
    w.checked();
    assert(w.moving());
    for(int i=0;i<ny;i++)w.search_row(i);
    w.searched();
}
// Separate layers can have different horizontal speeds while jumping
// at one vertical speed. Test both axes and a full-screen control.
void check_axis(){
    auto state=std::make_unique<State>();
    Job j{state.get(),nullptr,nullptr,nullptr,0,52,2,false};
    for(bool swap:{false,true}){
        for(int height:{ny/2,ny}){
            for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
                int speed=x<nx/2?40:-24;
                Move v=swap?Move{-8,speed,0}:Move{speed,-8,0};
                state->coarse[y][x]=y<height?v:Move{};
            }
            bool sparse=false;
            int result=View::evaluate(j,sparse);
            assert(sparse==(height!=ny) && bool(result)==(height==ny));
        }
    }
    View camera;
    View::Batch batch{j,camera.model};
    auto& t=batch.t[0];
    t.strong=t.support=t.wins=24;
    for(auto& a:t.sectors){a[0]=20;a[1]=40;a[2]=80;}
    t.side=t.up=t.fixed_x=400;
    t.fixed_y=245;
    assert(camera.accept(batch));
    batch.sparse=true;
    assert(!camera.accept(batch));
    t.fixed_y=400;
    assert(camera.accept(batch));
}
void check_flat(bool layers){
    Bytes a(bytes),b(bytes),out(3*bytes),base(3*bytes);
    auto state=std::make_unique<State>();
    auto grid=std::make_unique<Eighth[]>(2);
    auto plan=std::make_unique<Plans>();
    scroll(a,0,layers);scroll(b,1,layers);
    Job j{state.get(),a.data(),b.data(),base.data(),0,48,2,false};
    Work w{j,grid.get(),3,false,plan.get()};
    w.run();
    j.mode=52;j.dest=out.data();
    w.run();
    assert(!w.camera.valid && !w.projected && !j.cut && base==out);
    j.mode=57;j.dest=base.data();
    w.run();
    j.mode=58;j.dest=out.data();
    w.run();
    assert(!w.projected && !j.cut && base==out);
}
// Rotate about an axis in the image plane. The middle view is an
// independent, unrotated render. Both components of the center motion
// exceed the simultaneous search reach of an ordinary 32-pixel tile.
// The image plane moves around a diagonal axis. The translucent meter
// stays fixed. Neither the pose nor the reference enters Work.
void check_meter(){
    constexpr float focal=.21f*W,angle=.067f;
    Bytes a(bytes),b(bytes),truth(bytes),base(bytes),out(bytes),again(bytes);
    diagonal(a,angle,focal);diagonal(b,-angle,focal);diagonal(truth,0,focal);
    meter(a);meter(b);meter(truth);
    auto state=std::make_unique<State>();
    auto grid=std::make_unique<Eighth[]>(2);
    auto plan=std::make_unique<Plans>();
    Job j{state.get(),a.data(),b.data(),base.data(),0,59,2,false};
    Work w{j,grid.get(),1,false,plan.get()};
    w.run();
    assert(!w.overlay);
    j.mode=60;
    j.dest=out.data();
    w.run();
    auto& m=w.camera.model;
    float target=focal*std::tan(2*angle);
    assert(w.projected && w.camera.paired && !j.cut);
    assert(std::abs(m.p[0]-.8f*target)<2 && std::abs(m.p[1]-.6f*target)<2);
    assert(w.overlay==&plan->overlay && w.overlay->includes(W/2,label_y+32));
    assert(!w.overlay->includes(-1,0) && !w.overlay->includes(W,H-1));
    assert(score(out,truth,0,false)<score(base,truth,0,false));
    assert(score(out,truth,0,true)<score(base,truth,0,true));
    std::printf("oblique full %lld -> %lld meter %lld -> %lld\n",
        score(base,truth,0,false),score(out,truth,0,false),
        score(base,truth,0,true),score(out,truth,0,true));

    // The scalar one-shot runner may supply its own plan storage.
    // No pointer into that storage may outlive the draw.
    j.dest=again.data();
    Work single{j,grid.get(),1};
    single.run();
    assert(again==out && !single.overlay && !single.plans);
    Bytes cache(Bands::storage,0xbb);
    memset(again.data(),0xb5,bytes);
    Bands bands{w,cache.data(),j,true};
    int rc=bands.execute([&](Bands::Stage stage,auto fn,void* ctx,int tasks){
        assert(stage==Bands::Copy || stage==Bands::Shift || stage==Bands::Draw);
        return reverse_tasks(fn,ctx,tasks);
    });
    assert(rc==0 && again==out && j.first_row==0 && j.a==a.data() && j.b==b.data());

    // A failed mask job may have written part of the map. The next
    // pair cannot use it before its own completion barrier.
    prepare(w);
    bool reached=false;
    rc=w.separate([&](auto fn,void* ctx,int n){
        if(fn==fixed::Overlay::Build::task){
            reached=true;
            fn(ctx,0,0);
            return 19;
        }
        return reverse_tasks(fn,ctx,n);
    });
    assert(reached && rc==19 && !w.overlay);
    prepare(w);
    w.separate_serial();
    assert(w.overlay && !w.overlay->empty(4));
    // A duplicate should not inherit a camera or a mask.
    j.b=j.a;
    w.run();
    assert(w.kind==Pair::Same && !w.overlay && !w.camera.valid && again==a);
}
// A far patch agrees exactly at the center but is unrelated to the
// rest of the image. Check that the same scan retains the closer turn.
void check_decoy(){
    Bytes a(bytes),b(bytes),out(bytes);
    const float focal=W*.385f,angle=.116f;
    diagonal(a,angle,focal);diagonal(b,-angle,focal);
    auto state=std::make_unique<State>();
    auto grid=std::make_unique<Eighth[]>(2);
    auto plan=std::make_unique<Plans>();
    Job j{state.get(),a.data(),b.data(),out.data(),0,60,2,false};
    Work w{j,grid.get(),1,false,plan.get()};
    prepare(w);
    constexpr int dx=-50,dy=Turn::normal,half=Turn::half;
    for(int y=-half;y<half;y++){
        const auto* l=grid[0].row(eh/2+y-dy/2)+ew/2-dx/2-half;
        auto* r=grid[1].y[eh/2+y+dy/2]+128+ew/2+dx/2-half;
        std::copy_n(l,2*half,r);
    }
    for(int order:{0,1,2}){
        Turn test(grid.get(),0);
        View q;
        int count=0;
        auto run=[&](auto fn,void* ctx,int tasks){
            if(tasks==int(std::size(test.options))){
                count++;
                if(order==2 && count==2)return 67;
            }
            if(order)return reverse_tasks(fn,ctx,tasks);
            for(int i=0;i<tasks;i++)fn(ctx,i,0);
            return 0;
        };
        int rc=test.find(j,q,run);
        if(order==2){
            assert(rc==67 && count==2 && !q.valid);
            continue;
        }
        auto decoy=test.row[Turn::extra+dy];
        float expect=focal*std::tan(2*angle);
        assert(!rc && count==2 && decoy.cost==0 && decoy.x==dx);
        assert(q.valid && std::abs(q.model.p[0]-.8f*expect)<4 && std::abs(q.model.p[1]-.6f*expect)<4);
    }
}
void check_orbit(){
    // Pinhole projection through a known turn. The production kernel
    // caches two time coefficients for each output. Check both against
    // the direct projection at the center and near the image edges.
    for(float factor:{.35f,.72f,1.4f}){
        float f=factor*W;
        float bend=.25f/(factor*factor);
        for(float angle:{-.48f,.21f,.57f}){
            Model m;
            m.oblique=true;
            float h=f*std::tan(angle);
            m.p[0]=.8f*h;m.p[1]=.6f*h;
            m.p[4]=m.p[0]*bend;m.p[5]=m.p[1]*bend;
            m.rotation.prepare(m.p);
            assert(m.rotation.bend>0);
            float peak=0;
            for(float t:{-1.f,-.75f,-1.f/3,.1f,.5f,.97f,1.f})
                for(int r=-2;r<=2;r++)for(int c=-3;c<=3;c++){
                    int x=c*(W/8),y=r*(H/5);
                    float a=.8f*x+.6f*y,b=.8f*y-.6f*x;
                    float s=std::sin(angle*t),z=std::cos(angle*t);
                    float den=z-a*s/f;
                    if(den<.4f)continue;
                    float du=(a*z+f*s)/den-a,dv=b/den-b;
                    Project::Step p(View::coord(x),View::coord(y),m);
                    auto d=p.tap(0,t);
                    auto cache=p.travel(0,m.rotation.at(t));
                    assert(d.x==cache.x && d.y==cache.y && d.fx==cache.fx && d.fy==cache.fy);
                    peak=std::max(peak,std::abs(d.x+d.fx/16.f-(.8f*du-.6f*dv)));
                    peak=std::max(peak,std::abs(d.y+d.fy/16.f-(.6f*du+.8f*dv)));
                }
            // Rounding to a sixteenth accounts for up to 0.03125 px.
            assert(peak<.041f);
            m.p[0]=m.p[1]=0;
            m.rotation.prepare(m.p);
            assert(!m.rotation.bend);
        }
    }
    // A rapid diagonal turn at a narrow field of view. The output
    // positions are uneven and the same shift fits both endpoints.
    Bytes a(bytes),b(bytes),ref(bytes),out(3*bytes,1),again(3*bytes,1);
    auto state=std::make_unique<State>();
    auto grid=std::make_unique<Eighth[]>(2);
    auto plan=std::make_unique<Plans>();
    Job j{state.get(),a.data(),b.data(),out.data(),0,61,2,false};
    Work w{j,grid.get(),3,false,plan.get()};
    assert(j.schedule.set(0x06040207u,3));
    for(float sign:{-1.f,1.f}){
        float f=.9f,angle=sign*std::atan(.5f*.31f/f);
        diagonal(a,angle,W*f);diagonal(b,-angle,W*f);
        j.dest=out.data();
        w.run();
        auto& m=w.camera.model;
        auto target=f*W*std::tan(2*angle);
        assert(!j.cut && w.projected && w.camera.valid && w.camera.continuity && m.rotation.bend);
        assert(std::abs(m.p[0]-.8f*target)<2 && std::abs(m.p[1]-.6f*target)<2);
        for(int n=0;n<3;n++){
            diagonal(ref,angle*(1-(4.f+4*n)/7),W*f);
            assert(score(out,ref,n*bytes,false)<10LL*3*W*H);
        }
        j.dest=again.data();
        Bytes cache(Bands::storage,0xba);
        Bands bands{w,cache.data(),j,sign>0};
        assert(!bands.execute([](auto,auto fn,void* ctx,int n){
            return reverse_tasks(fn,ctx,n);
        }));
        assert(again==out && !j.first_row && j.a==a.data() && j.b==b.data());
        // Failure after a partial update must not license a camera
        // projection or carry a stale turn into the next pair.
        prepare(w);
        Turn turn(grid.get(),0);
        View v;
        bool hit=false;
        int rc=turn.find(j,v,[&](auto fn,void* p,int n){
            if(fn==Orbit::update){
                hit=true;
                fn(p,0,0);
                return 32;
            }
            return reverse_tasks(fn,p,n);
        });
        assert(hit && rc==32 && !v.valid && !v.continuity);
        Turn retry(grid.get(),0);
        assert(!retry.find(j,v,reverse_tasks) && v.valid && v.model.rotation.bend);
    }
}
void check_diagonal(){
    Bytes a(bytes),b(bytes),ref(bytes),out(bytes);
    const float focal=W*.385f,angle=.116f;
    diagonal(a,angle,focal);diagonal(b,-angle,focal);diagonal(ref,0,focal);
    auto state=std::make_unique<State>();
    auto grid=std::make_unique<Eighth[]>(2);
    auto plan=std::make_unique<Plans>();
    Job j{state.get(),a.data(),b.data(),out.data(),0,53,2,false};
    Work w{j,grid.get(),1,false,plan.get()};
    auto error=[&](){
        long long sum=0;
        for(int i=0;i<bytes;i++)sum+=diff(ref[i],out[i]);
        return sum;
    };
    w.run();
    auto base=error();
    j.mode=54;
    for(int direction:{1,-1}){
        w.run();
        auto& q=w.camera;
        float expect=direction*focal*std::tan(angle*2);
        std::printf("turn %d %d (%.2f %.2f) target %.2f residual %.3f base %lld error %lld\n",
                    int(q.valid),w.projected,q.model.p[0],q.model.p[1],expect,q.ratio,base,error());
        assert(q.valid && w.projected && !j.cut && !w.needs_plans());
        assert(std::abs(q.model.p[0]-.8f*expect)<4 && std::abs(q.model.p[1]-.6f*expect)<4);
        assert(error()*3<base);
        std::swap(j.a,j.b);
    }
    View empty;
    Turn t(grid.get(),0);
    for(int stop:{1,2,3}){
        int n=0;
        assert(t.find(j,empty,[&](auto fn,void* ctx,int tasks){
            if(++n==stop)return 26;
            return reverse_tasks(fn,ctx,tasks);
        })==26);
        assert(!empty.valid);
    }
}
void check_turn(){
    Bytes a(bytes),b(bytes),ref(bytes),out(bytes);
    turn(a,.023f);turn(b,-.023f);turn(ref,0);
    auto state=std::make_unique<State>();
    auto grid=std::make_unique<Eighth[]>(2);
    auto plan=std::make_unique<Plans>();
    Job j{state.get(),a.data(),b.data(),out.data(),0,50,2,false};
    Work w{j,grid.get(),1,false,plan.get()};
    prepare(w);
    int calls=0;
    int rc=w.camera.find(j,[&](auto fn,void* data,int n){
        if(++calls==3)return 37;
        return reverse_tasks(fn,data,n);
    });
    assert(rc==37 && !w.camera.valid);
    assert(!w.separate(reverse_tasks));
    assert(w.camera.valid && w.camera.guide && !w.projected && w.moving());
    float expect=W*.32f*std::tan(.046f);
    assert(std::abs(w.camera.model.p[0]-expect)<1);
    auto error=[&](){
        long long sum=0;
        for(int i=0;i<bytes;i++)sum+=diff(ref[i],out[i]);
        return sum;
    };
    j.mode=48;w.run();
    auto base=error();
    j.mode=51;w.run();
    std::printf("fit %d project %d center %.2f expected %.2f relative %.3f ratio %.3f base %lld proposed %lld\n",
        int(w.camera.valid),w.projected,w.camera.model.p[0],expect,w.camera.relative,w.camera.ratio,base,error());
    assert(w.projected && !w.moving() && !j.cut && error()<base);
    // Put a moving panel over the turn, then force the mixed route
    // even if this texture still passes whole-frame validation.
    for(int y=H/3;y<H/2;y++)for(int x=W/3;x<W/2;x++){
        auto p=hash(550+x/4,700+y/4);
        put(a,x,y,p);
        put(b,x-20,y,p);
    }
    j.mode=52;
    prepare(w);
    assert(!w.separate(reverse_tasks));
    assert(w.camera.valid && w.camera.guide);
    w.projected=false;
    for(int row=0;row<ny;row++)w.refine(row);
    w.refined();
    assert(w.needs_plans());
    w.plan_all();
    int used=0,panel=0;
    for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        if(Project{w.camera}.use(j,plan->p[y][x],x*32,y*32)){
            used++;
            if(x*32>=W/3 && x*32+32<W/2-20 && y*32>=H/3 && y*32+32<H/2)panel++;
        }
    }
    assert(used>10 && used<nx*ny && !panel);
    Bytes normal(bytes),mixed(bytes),local(Bands::storage);
    j.mode=51;j.dest=normal.data();
    for(int k=0;k<draw_tasks;k++)w.render(k);
    j.mode=52;j.dest=out.data();
    for(int k=0;k<draw_tasks;k++)w.render(k);
    assert(out!=normal);
    j.dest=mixed.data();
    Bands bands{w,local.data(),j,true};
    assert(!bands.execute([](Bands::Stage,auto fn,void* ctx,int n){
        return reverse_tasks(fn,ctx,n);
    }));
    assert(mixed==out);
    j.dest=out.data();
    // Reusing the work object must not apply the previous fit to
    // identical frames, a cut or a mode that did not request it.
    j.b=j.a;w.run();
    assert(!w.camera.valid && !w.projected && !j.cut && out==a);
    j.b=b.data();
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)
        put(b,x,y,hash(2900+x,3500+y));
    w.run();
    assert(!w.camera.valid && !w.projected && j.cut);
}
// Audit the specialized integer translation scorer against the
// unrestricted floating-point projection, including strict edge rules.
void check_shift(){
    auto state=std::make_unique<State>();
    std::vector<uint8_t> a(bytes),b(bytes),base(3*bytes),test(3*bytes);
    unsigned seed=223;
    auto noise=[&](){seed=1664525*seed+1013904223;return int(seed>>24);};
    for(auto& g:state->g)for(auto& row:g.y)for(auto& v:row)v=uint8_t(noise());
    for(int k=0;k<bytes;k++){
        a[k]=uint8_t(noise());
        b[k]=k/4%19==0?a[k]:uint8_t(noise());
    }
    View fast;
    fast.valid=fast.translation=fast.guide=true;
    Job j{state.get(),a.data(),b.data(),base.data(),0,57,2,false};
    int hits=0,miss=0,rendered=0;
    for(int k=0;k<40000;k++){
        int x=(noise()%nx)*32,y=(noise()%ny)*32;
        if(k%8==0)x=0;
        if(k%8==1)x=W-32;
        if(k%8==2)y=(ny-1)*32;
        if(k%8==3)y=0;
        int dx=((k*37)%400)-199,dy=k%4==0?0:(k*11)%143-71;
        if(k%16==0)dx=0;
        int u=k%5==0?dx:noise()-128,v=k%3==0?dy:noise()%143-71;
        int atx=noise(),aty=noise();
        atx=(atx+256*noise())%qw;aty=(aty+256*noise())%qh;
        fast.model.p[0]=dx;fast.model.p[1]=dy;
        View general=fast;
        general.translation=false;
        Plan p{};
        p.main={u,v,0};
        j.src=k&1;
        bool old=Project{general}.use(j,p,x,y);
        bool win=Project{fast}.use(j,p,x,y);
        assert(win==old);
        win?++hits:++miss;
        assert(!distance(fast.motion(x,y),general.motion(x,y)));
        Project::Shift m{dx,dy};
        bool allowed=m.inside(8*atx,8*aty);
        assert(allowed==View::inside(atx,aty,dx*.125f,dy*.125f));
        if(allowed){
            auto& g=state->g[j.src];auto& h=state->g[1-j.src];
            assert(m.error(g,h,8*atx,8*aty)==64*View::cap(View::error(g,h,atx,aty,dx*.125f,dy*.125f)));
        }
        // Replaying both 16-row halves must give the same image
        // as reusing the tap pair across all 32 rows.
        if(k>=512)continue;
        int count=1+(k%3);
        j.schedule={};
        if(k%2){
            unsigned schedule=count==1?0x0000010bu:count==2?0x00040105u:0xfe7f01ffu;
            assert(j.schedule.set(schedule,count));
        }
        int end=low(H,y+32);
        j.dest=base.data();
        for(int l=y;l<end;l+=16)Project{general}.strip_pair(j,nullptr,count,x,l,low(l+16,end),16,false,false);
        j.dest=test.data();
        Project{fast}.pan(j,nullptr,count,x,y,end,fast.model.p);
        for(int i=0;i<count;i++)for(int l=y;l<end;l++){
            int at=i*bytes+l*pitch+x*4;
            assert(!memcmp(base.data()+at,test.data()+at,128));
        }
        ++rendered;
    }
    assert(hits>0 && miss>0);
    assert(rendered==512);
}

// Check the packed offsets against the original cubic expression.
// Include negative coordinates and fractions that round to a carry.
int cubic(int v){
    int n=v<0?(v-15)/16:v/16,f=v-n*16;
    return 16*n+(f*f*(24-f)+(f<8?64:63))/128;
}
void strips(){
    using P=Project;
    for(int n=-77;n<=77;n++)for(int d=-440;d<=440;d+=3){
        int base=n<0?W-32:32;
        auto both=P::Quarters::from({base,n,-n},{base,n+d,d-n});
        int shift=d<0?(d-2)/4:(d+2)/4;
        for(int k=0;k<4;k++){
            int delta=(k>=2?d:0)+(k%2?shift:-shift);
            auto v=both.tap[k];
            assert(v.fx>=0 && v.fx<16 && v.fy>=0 && v.fy<16);
            assert(16*(v.x-base)+v.fx==cubic(n+delta));
            assert(16*v.y+v.fy==cubic(-n+delta));
        }
    }
    Model m;
    auto flat=P::Density::choose(m,.9f,.5f);
    assert(flat.width==32 && flat.height==16);
    m.shape=Model::Perspective;m.p[4]=W*.25f;
    auto center=P::Density::choose(m,0.f,0.f),border=P::Density::choose(m,.97f,-.46f);
    assert(center.width==32 && center.height==16 && border.width==8 && border.height==4);
}

// Pitch uses the image width to normalize both axes, even at 16:9.
// A transpose of the ray-rotation test catches an aspect-ratio error.
void pitch_trace(){
    for(float focal:{W*.12f,W*.45f,W*1.2f})for(float turn:{-.039f,.042f}){
        Model m;
        m.shape=Model::Pitch;
        m.p[1]=focal*std::tan(turn);
        m.p[5]=m.p[1]*(W*.5f/focal)*(W*.5f/focal);
        for(int y:{-H/2+5,0,H/2-3})for(int x:{-W/2+7,0,W/2-1}){
            Project::Step step(View::coord(x),View::coord(y),m);
            for(float t:{-1.f,-.7f,-.125f,.25f,.5f,.99f}){
                auto a=step.tap(0,t);
                float z=std::cos(t*turn)-y/focal*std::sin(t*turn);
                float dx=x/z-x,dy=(y*std::cos(t*turn)+focal*std::sin(t*turn))/z-y;
                assert(std::abs(a.x+a.fx/16.f-dx)<.07f);
                assert(std::abs(a.y+a.fy/16.f-dy)<.07f);
            }
        }
    }
}

// Reuse the same row of the same model across neighboring tiles.
// Exercise transitions between densities and a partial final strip.
void pitch_rows(){
    using P=Project;
    auto state=std::make_unique<State>();
    Job j{state.get(),nullptr,nullptr,nullptr,0,60,2,false};
    for(int sign:{1,-1})for(int count=1;count<=3;count++){
        Model m;
        m.shape=Model::Pitch;
        m.p[1]=sign*(W*.048f);
        m.p[5]=sign*(W*.24f);
        uint32_t times[]={0,0x070du,0x0d0211u,0xfe7801ffu};
        assert(j.schedule.set(times[count],count));
        for(int y:{0,32,H/64*32,(ny-1)*32}){
            int end=low(y+32,H);
            P::PitchSteps table;
            for(int stride:{16,16,8,4,4,8,16}){
                table.prepare(j,m,count,y,end,stride);
                for(int r=y;r<end;r+=stride){
                    float py=View::coord(r+low(end-r,stride)/2-H/2);
                    for(int s=0;s<count;s++){
                        auto& row=table.cache[(r-y)/stride][s];
                        float t=j.schedule.time(count,s);
                        for(int x:{0,W/2,W-32})for(int offset:{8,16,24}){
                            float px=View::coord(x+offset-W/2);
                            auto check=[&](P::Pitch::Tap tap,float f){
                                auto ref=P::Step(px,py,m).tap(x,f);
                                auto fast=tap.at(x,px);
                                int u=cubic(ref.x*16+ref.fx),v=cubic(ref.y*16+ref.fy);
                                // The two formulas can round on opposite sides
                                // of a sixteenth. Sharpening doubles some steps.
                                assert(diff(u,16*fast.x+fast.fx)<=2 && diff(v,16*fast.y+fast.fy)<=2);
                            };
                            check(row.a,-t);check(row.b,1-t);
                        }
                    }
                }
            }
        }
    }
}

void starting_point(){
    auto state=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Job j{state.get(),nullptr,nullptr,nullptr,0,58,2,false};
    // A retry gets the original wide seed, including an unsuccessful
    // sweep. Neither the axial fit nor another pair may replace it.
    auto check_seed=[&](bool accepted){
        Model axis,direct,retry;
        View::WideSeed seed;
        bool active=View::Axial::begin(j,axis,&seed);
        assert(active==accepted);
        bool expected=View::sweep(j,direct);
        const bool used=seed.tried;
        assert(seed.pick(j,retry)==expected && seed.tried);
        if(expected){
            for(int i=0;i<8;i++)assert(direct.p[i]==retry.p[i]);
            retry.p[0]+=37;
            assert(seed.pick(j,retry) && direct.p[0]==retry.p[0]);
        }
        return used;
    };
    for(bool pitch:{false,true})for(int sign:{1,-1}){
        Model m,guess;
        m.shape=pitch?Model::Pitch:Model::Perspective;
        m.p[pitch]=sign*8;m.p[4+pitch]=sign*W*.22f;
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            float u,v;
            View::symmetric(m,View::coord(x*32+16-W/2),View::coord(y*32+16-H/2),u,v);
            int dx=std::clamp(View::nearest(u/8),-24,24)*8;
            int dy=std::clamp(View::nearest(v/8),-8,8)*8;
            state->coarse[y][x]=Move{dx,dy,0};
        }
        assert(View::Axial::begin(j,guess) && guess.shape==m.shape);
        check_seed(true);
        assert(guess.p[4+pitch]*sign>100 && guess.p[pitch]*sign>0);
        if(!pitch){
            // All original pixels are zero. The proposed curvature
            // has no image support. After rejection, keep the ordinary
            // fit available and propagate errors from either attempt.
            bool sparse=false;
            assert(View::evaluate(j,sparse)==2);
            View retry;
            int spread=0,validated=0;
            auto rc=retry.find(j,[&](auto fn,void* ctx,int tasks){
                if(validated)return 27;
                spread+=fn==View::Batch::spread;
                validated+=fn==View::Batch::validate;
                return reverse_tasks(fn,ctx,tasks);
            });
            assert(rc==27 && spread==1 && validated==1);
            assert(!retry.valid && !retry.continuity);
            assert(retry.find(j,[](auto,void*,int){return 31;})==31);
            assert(!retry.valid && !retry.continuity);
        }
    }
    Turn turn(levels.get(),0);
    Turn::Long scan{turn};
    assert(!scan.pick());
    for(auto& row:scan.cost)for(auto& x:row)x=700;
    constexpr int off=Turn::Long::span;
    for(int d=0;d<3;d++){
        scan.cost[2*d][off-44]=scan.cost[2*d][off-43]=50;
        scan.cost[2*d+1][51]=50;
    }
    assert(scan.pick()==-348);
    bool solved=false;
    View target;
    assert(turn.longer(j,target,[](auto,void*,int){return 19;},solved)==19);
    assert(!target.valid && !solved);
    for(int y=0;y<ny;y++)for(int x=0;x<nx;x++)
        state->coarse[y][x]=Move{y<ny/2?-24:8,0,0};
    Model choice;
    assert(!View::Axial::begin(j,choice));
    check_seed(false);
    for(auto& row:state->coarse)for(auto& v:row)v={};
    assert(check_seed(false));
    // Construct a horizontal turn with support on both sides.
    for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        float u=View::coord(32*x+16-W/2),v=View::coord(32*y+16-H/2);
        int dx=std::clamp(View::nearest((u*u*152+8)/8),-24,24)*8;
        int dy=std::clamp(View::nearest(u*v*152/8),-8,8)*8;
        state->coarse[y][x]=Move{dx,dy,0};
    }
    assert(View::sweep(j,choice));
    assert(check_seed(true));
}

void check_window(int count,int sign,bool reuse,bool full,Model::Shape shape=Model::General){
    // Force a wider reach than the normal 54-pixel warp. Include both
    // the four-sided visibility logic and half-vector strips.
    Bytes a(bytes),b(bytes),expected(3*bytes,1),got(3*bytes,1);
    Bytes local(Bands::storage,0xd3);
    auto grid=std::make_unique<Eighth[]>(2);
    auto plan=std::make_unique<Plans>();
    auto state=std::make_unique<State>();
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        put(a,x,y,hash(x/6,y/6));
        put(b,x,y,hash((x+17)/6,(y-11)/6));
    }
    Job j{state.get(),a.data(),b.data(),expected.data(),0,52,2,false};
    j.later[0]=expected.data()+2*bytes;
    j.later[1]=expected.data()+bytes;
    Work w{j,grid.get(),count,false,plan.get()};
    for(int i=0;i<eh;i++)w.prepare_row(i);
    w.prepared();
    w.camera.valid=w.camera.guide=true;
    if(shape!=Model::General){
        j.mode=58;
        assert(j.schedule.set(0xfe7f01ffu,3));
        w.camera.model.shape=shape;
    }
    int index=shape==Model::Pitch;
    w.camera.model.p[index]=sign*7;
    w.camera.model.p[4+index]=sign*370;
    w.projected=full;
    if(!full){
        for(int y=0;y<ny;y++)w.refine(y);
        w.refined();
        assert(w.needs_plans());
        w.plan_all();
    }
    for(int k=0;k<draw_tasks;k++)w.render(k);
    // Re-run everything downstream of the fit in reverse task order.
    j.dest=got.data();j.later[0]=got.data()+2*bytes;j.later[1]=got.data()+bytes;
    Bands bands{w,local.data(),j,reuse};
    int code=bands.execute([&](Bands::Stage stage,auto fn,void* ctx,int n){
        if(full)assert(stage==Bands::Copy || stage==Bands::Shift || stage==Bands::Draw);
        return reverse_tasks(fn,ctx,n);
    });
    assert(code==0 && j.first_row==0 && j.dest==got.data() && !j.cut && got==expected);
    assert(count>=2 || j.later[0][7]==1);
    assert(count==3 || j.later[1][7]==1);
}
}
int main(){
    {
        auto data=std::make_unique<uint8_t[]>(3*bytes);
        auto state=std::make_unique<State>();
        auto mask=std::make_unique<fixed::Overlay>();
        assert(check_pins(*state,data.get()) && check_overlay(*state,*mask));
    }
    std::setvbuf(stdout,nullptr,_IONBF,0);
    algebra();
    strips();
    pitch_trace();
    pitch_rows();
    starting_point();
    trajectory();
    check_axis();
    check_shift();
    check_flat(false);
    check_flat(true);
    check_turn();
    check_diagonal();
    check_decoy();
    check_orbit();
    check_meter();
    for(int n=1;n<=3;n++)for(int sign:{1,-1})check_window(n,sign,n!=2,true);
    check_window(3,1,true,false);
    for(auto shape:{Model::Perspective,Model::Pitch})for(int sign:{1,-1})
        check_window(3,sign,sign>0,true,shape);
    std::printf("%dx%d camera, scrolling, cuts and rolling bands passed\n",W,H);
}
