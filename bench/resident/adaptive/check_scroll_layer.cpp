// Independent endpoint motion, opaque text and repeated scrolling colors.
// These tests inject neither a hidden image nor a class mask into the worker.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "bands.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;
using Image=std::vector<uint8_t>;

static unsigned texture(int x,int y){
    unsigned k=unsigned(x)*1093289u+unsigned(y)*332773u;
    k^=k>>17;k*=0x45d9f3bu;k^=k>>16;k*=0x45d9f3bu;k^=k>>16;
    return k|0xff000000u;
}

static void set(Image& v,int x,int y,unsigned c){
    memcpy(v.data()+y*pitch+x*4,&c,4);
}

static long long error(const Image& out,const Image& ref){
    long long sum=0;
    for(int i=0;i<bytes;i++)sum+=diff(out[i],ref[i]);
    return sum;
}

template<class Fn> static int serial(Fn fn,void* opaque,int n){
    for(int i=n;i-->0;)fn(opaque,i,0);
    return 0;
}

struct Replay {
    Image a=Image(bytes),b=Image(bytes),truth=Image(bytes);
    Image old=Image(3*bytes),now=Image(3*bytes);
    std::unique_ptr<State> state=std::make_unique<State>();
    std::unique_ptr<Eighth[]> levels=std::make_unique<Eighth[]>(2);
    std::unique_ptr<Plans> plans=std::make_unique<Plans>();
    Job j{state.get(),a.data(),b.data(),old.data(),0,70,2,false};
    Work w{j,levels.get(),1,false,plans.get()};

    void bands(){
        Image cache(Bands::storage),out(bytes);
        auto dst=j.dest;
        j.dest=out.data();
        for(bool retain:{false,true}){
            std::memset(out.data(),37,bytes);
            Bands run{w,cache.data(),j,retain};
            assert(!run.execute([](Bands::Stage,auto fn,void* ctx,int n){
                return serial(fn,ctx,n);
            }));
            assert(!std::memcmp(dst,out.data(),bytes) && j.dest==out.data() && !j.first_row);
        }
        j.dest=dst;
    }

    // A textured opaque sprite with thin cutouts. The background and
    // sprite normally move in different directions. The inputs themselves
    // say nothing about the sprite extent or its movement.
    void sprite(int bx,int by,int fx,int fy,int left,int top,bool panel=false){
        const int sx=W/5+3,sy=H/4+3;
        for(int step:{-1,0,1}){
            auto& dst=step<0?a:step>0?b:truth;
            for(int y=0;y<H;y++)for(int x=0;x<W;x++){
                int u=x-left-step*fx,v=y-top-step*fy;
                bool ink=unsigned(u)<133 && unsigned(v)<79 && (u+3*v)%13<7;
                auto c=ink?texture(1123+u,v):texture(x-step*bx,y-step*by);
                if(panel && unsigned(x-sx)<208 && unsigned(y-sy)<128)
                    c=(x+y)&1?0xfff4ede0u:0xff2b140bu;
                set(dst,x,y,c);
            }
        }
        w.count=1;
        j.schedule={};j.dest=old.data();j.mode=70;w.run();
        assert(w.scroll.active && !w.scroll.layer.active && !j.cut);
        Field before;
        std::memcpy(before,j.s->fine,sizeof(before));
        j.dest=now.data();j.mode=71;w.run();
        assert(w.scroll.active && w.scroll.dx==bx*2 && w.scroll.dy==by*2 && !j.cut);
        assert(!std::memcmp(before,j.s->fine,sizeof(before)));
        auto& l=w.scroll.layer;
        assert(l.active && !l.parallax && l.fx==fx*2 && l.fy==fy*2);
        if(panel){
            // A remote sprite must not drag the edges of stationary ink
            // or its exposed background into the new motion.
            assert(w.scroll.npanels);
            for(int y=sy;y<sy+128;y++){
                int at=y*pitch+(sx-12)*4;
                assert(!std::memcmp(old.data()+at,truth.data()+at,232*4));
                assert(!std::memcmp(now.data()+at,truth.data()+at,232*4));
            }
        }
        auto e0=error(old,truth),e1=error(now,truth);
        std::printf("%dx%d scroll (%d,%d) sprite (%d,%d) error %lld to %lld\n",
                    W,H,2*bx,2*by,2*fx,2*fy,e0,e1);
        assert(e1<e0);
        for(int p=3;p<bytes;p+=4)assert(now[p]==255);
        bands();
    }

    void schedule(int count,unsigned word){
        assert(j.schedule.set(word,count));
        w.count=count;
        for(int mode:{70,71}){
            j.mode=mode;
            auto& out=mode==71?now:old;
            std::memset(out.data(),mode,3*bytes);
            j.dest=out.data();
            w.scroll={};
            assert(!w.scroll.find(j,count,[](auto fn,void* arg,int n){return serial(fn,arg,n);}));
            assert(w.scroll.active && !w.scroll.layer.active);
            for(int i=0;i<draw_tasks;i++)w.render(i);
            for(int k=count*bytes;k<3*bytes;k++)assert(out[k]==mode);
        }
        assert(!std::memcmp(old.data(),now.data(),count*bytes));
    }

    // A broad strip moves more slowly than the scroll. Odd shifts
    // require agreeing correspondences on both sides of the midpoint.
    void parallax(int sign,int speed){
        int dx=sign*12,fx=sign*speed;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int shift=y>=H/3 && y<H/3+96?fx:dx;
            auto sample=[&](int col){return y<H/4?0xff897645u:texture(col,y);};
            set(a,x,y,sample(x));set(b,x,y,sample(x-shift));
        }
        ScrollLayer test;
        test.fit_pan(j,dx);
        assert(test.active && test.parallax && test.fx==fx && !test.fy);
        int top=H/3;
        std::memset(now.data(),19,bytes);
        for(int x=0;x<W;x+=32){
            assert(test.mask[top/32]>>(x/32)&1);
            test.paint_pan(j,dx,x,top,top+96,now.data()+top*pitch+x*4);
        }
        int checked=0;
        for(int y=top;y<top+96;y++)for(int x=0;x<W;x++){
            int at=y*pitch+4*x;
            if(x<6 || x>=W-6){assert(now[at]==19);continue;}
            auto read=[&](const Image& buf,int k){
                return ScrollLayer::pixel(buf.data()+(at+4*k));
            };
            if(read(a,0)==read(b,0) || read(a,-dx/2)==read(b,dx/2)){
                assert(now[at]==19);continue;
            }
            for(int c=0;c<4;c++){
                int l=a[at-4*(fx/2)+c],r=a[at-4*(fx-fx/2)+c];
                assert(now[at+c]==avg(l,r));
            }
            checked++;
        }
        assert(checked>90*(W-12));
        ScrollLayer background;
        background.fit_pan(j,fx);
        assert(!background.active);
    }
};

static void disputes(){
    Image a(bytes),b(bytes),out(bytes);
    Job j{nullptr,a.data(),b.data(),out.data(),0,71,2,false};
    int x=5*32,y=96;
    for(int row=y;row<y+32;row++)for(int i=x-32;i<x+64;i++){
        set(a,i,row,texture(i%40,row));
        set(b,i,row,texture((i+12)%40,row));
        set(out,i,row,texture((i+6)%40,row));
    }
    // A periodic pattern matches both left 12 and right 28 exactly,
    // yet those shifts predict different midpoint colors.
    Move v{28,0,0},right{-12,0,0};
    Plan p{v,right,true,true,false};
    assert(substep::disputed(j,p,v,location<true>(x,2,v),x,y,y+32));
    p.main=right;
    Move miss{right.x+4,0,0};
    assert(substep::disputed(j,p,miss,location<true>(x,2,miss),x,y,y+32));
    assert(!substep::disputed(j,p,right,location<true>(x,2,right),x,y,y+32));
}

int main(){
    disputes();
    Replay r;
    r.sprite(-1,-1,1,0,W-180,H-120);
    r.schedule(2,0);r.schedule(3,0);r.schedule(1,0x0205);r.schedule(2,0x030206);
    r.sprite(3,2,-2,3,71,H/2-40);
    r.sprite(-5,0,0,0,4,10);
    r.sprite(6,0,-3,1,W/2-3,H/2+1,true);
    r.sprite(-6,0,3,-1,W/2-3,H/2+1,true);
    for(int sign:{-1,1})for(int speed:{5,8})r.parallax(sign,speed);
}
