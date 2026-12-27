// Exact colors can repeat at the stationary taps and at the moving ones.
// Check the translated answer directly against a third rendering.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "bands.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;
namespace {
using Pixels32=std::vector<uint32_t>;
static constexpr int size=W*H;
static uint8_t* plane(Pixels32& p){return reinterpret_cast<uint8_t*>(p.data());}

static uint32_t texel(int x,int y){
    unsigned v=unsigned(x+256)/5*0x37620441u+unsigned(y+128)/7*0x45303191u;
    v^=v>>16;v*=0x85ebca6bu;
    return v&0x20000000u?0xfffbeeaeu:0xff0b1c31u;
}
static void make(Pixels32& p,int u,int v){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)p[y*W+x]=texel(x-u,y-v);
}
static int reverse_tasks(void(*fn)(void*,int,int),void* ctx,int n){
    for(int i=n;i-->0;)fn(ctx,i,0);
    return 0;
}
static void panel(Pixels32& p){
    for(int y=13;y<21;y++)for(int i=1;i<117;i++)p[y*W+i]=0xff2f9071;
}
static void translate(int dx,int dy,int factor,bool hud,bool reuse,int mode=53,uint32_t phases=0){
    Pixels32 a(size),b(size),expected(3*size,17),seen(3*size,17);
    make(a,0,0);
    make(b,dx,dy);
    if(hud){panel(a);panel(b);}
    auto st=std::make_unique<State>();
    Job j{st.get(),plane(a),plane(b),plane(expected),0,mode,2,false};
    assert(j.schedule.set(phases,factor-1));
    j.later[0]=j.dest+2*bytes;j.later[1]=j.dest+bytes;
    Work w{j,nullptr,factor-1};
    // Force the seed here to include displacements outside the ordinary
    // checkerboard. The complete pipeline is tested separately.
    for(auto& row:st->coarse)for(auto& m:row)
        m={8*rnd(dx,8),8*rnd(dy,8),0};
    if(diff(dx,0)>192 || diff(dy,0)>64){
        for(auto& row:st->coarse)for(auto& m:row){
            if(diff(dx,0)>192)m.x=dx<0?-192:192;
            if(diff(dy,0)>64)m.y=dy<0?-64:64;
        }
    }
    assert(!w.separate(reverse_tasks));
    assert(w.scroll.active && w.scroll.dx==dx && w.scroll.dy==dy);
    assert(!w.needs_plans() && !j.cut && !w.camera.valid);
    for(const auto& row:st->fine)for(auto m:row)assert(m.x==dx && m.y==dy);
    for(int k=0;k<draw_tasks;k++)w.render(k);
    for(int n=1;n<factor;n++){
        auto rounded=[&](int d){
            int step=phases?int((phases>>(8*n))&255u):n;
            int span=phases?int(phases&255u):factor;
            int magnitude=(diff(d,0)*step+span/2)/span;
            return d<0?-magnitude:magnitude;
        };
        int u=rounded(dx),v=rounded(dy);
        auto* p=reinterpret_cast<uint32_t*>(j.output(n-1));
        int ties=0;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int loc=y*W+x;
            if(hud && y>=13 && y<21 && x>=1 && x<117){
                assert(p[loc]==a[loc]);
                continue;
            }
            if(hud && y<21+diff(dy,0))continue;
            if((unsigned(x-u)>=W || unsigned(y-v)>=H) &&
               (unsigned(x-u+dx)>=W || unsigned(y-v+dy)>=H))continue;
            uint32_t target=texel(x-u,y-v);
            ties+=a[loc]==b[loc] && a[loc]!=target;
            assert(p[loc]==target);
        }
        if(!phases)assert(ties>size/20);
    }
    std::vector<uint8_t> local(Bands::storage,0x5b);
    j.dest=plane(seen);j.later[0]=j.dest+2*bytes;j.later[1]=j.dest+bytes;
    Bands bands{w,local.data(),j,reuse};
    assert(!bands.execute([](Bands::Stage stage,auto fn,void* ctx,int n){
        assert(stage==Bands::Copy || stage==Bands::Shift || stage==Bands::Draw);
        return reverse_tasks(fn,ctx,n);
    }));
    assert(expected==seen && !j.first_row && j.dest==plane(seen));
}
static void neighboring_shift(){
    Pixels32 a(size),b(size);
    auto st=std::make_unique<State>();
    Job j{st.get(),plane(a),plane(b),nullptr,0,61,2,false};
    for(int sign:{-1,1})for(int mismatches:{0,1}){
        int dx=sign*46,near=sign*45;
        make(a,0,0);make(b,dx,0);
        Scroll::Search scan{j,4};
        // The shorter neighbor ties or comes within the allowance on
        // the ten narrow strips. Only dx matches on the rest of the map.
        for(int k=0;k<10;k++){
            int p=scan.probe(k)/4;
            for(int i=-1;i<=32;i++)a[p+i]=b[p+dx+i]=0xff116655;
            if(k<mismatches)b[p+dx+(sign>0?-1:32)]=0xffe1eeff;
        }
        assert(scan.score(4*dx)==0);
        assert(scan.score(4*near)>0 || !mismatches);
        assert(scan.score(4*near)<2200 && !scan.verify(near,0));
        scan.hits[0].n=1;
        scan.hits[0].group[0]={low(dx,near),0,3u};
        assert(scan.rigid() && scan.best.x==dx && !scan.best.y);
    }
}
static void decisions(){
    Pixels32 a(size),b(size),out(3*size);
    make(a,0,0);make(b,-24,0);
    auto s=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Job j{s.get(),plane(a),plane(b),plane(out),0,53,2,false};
    Work w{j,levels.get(),2};
    w.run();
    assert(w.scroll.active && w.scroll.dx==-24 && !w.scroll.dy);
    assert(!w.separate([](auto,void*,int){return 19;})); // already fitted
    w.prepared();
    assert(!w.scroll.active);
    assert(w.separate([](auto,void*,int){return 19;})==19);
    assert(!w.scroll.active);
    Scroll test;
    // The exact displacement is no longer divisible by three.
    make(b,-23,0);
    assert(!test.find(j,2,reverse_tasks) && !test.active);
    // Opposing velocities across a vertical split.
    make(b,-24,0);
    for(int y=0;y<H;y++)for(int x=0;x<W/3;x++)b[y*W+x]=texel(x-24,y);
    assert(!test.find(j,2,reverse_tasks) && !test.active);
    make(b,-23,0);
    // Without any coarse hints, recover odd shifts even on a map
    // using just two colors. Both worker dispatches must finish.
    j.mode=61;
    for(auto& row:s->coarse)for(auto& m:row)m={};
    assert(!test.find(j,2,reverse_tasks) && test.active && test.dx==-23 && !test.dy);
    assert(test.find(j,2,[](auto,void*,int){return 15;})==15 && !test.active);
    int calls=0;
    assert(test.find(j,2,[&](auto fn,void* p,int n){
        if(++calls==2)return 16;
        return reverse_tasks(fn,p,n);
    })==16 && !test.active);
    // Opposing velocities across a vertical split.
    make(b,-24,0);
    for(int y=0;y<H;y++)for(int x=0;x<W/3;x++)b[y*W+x]=texel(x-24,y);
    assert(!test.find(j,2,reverse_tasks) && !test.active);
    b=a;j.b=plane(b);
    w.run();
    assert(!w.scroll.active && w.kind==Pair::Same);
    j.mode=53;
    w.run();
    assert(!w.scroll.active && w.kind==Pair::Same);
}
}
// Identical interior at both endpoints. Only contradictory boundary
// witnesses distinguish the fixed control from the translating patch.
static void repeat_panel(int cell,int factor,bool fixed,bool vertical,int sign,bool extra=false){
    const int step=sign*cell;
    const int dx=vertical?0:step,dy=vertical?step:0;
    auto draw=[&](Pixels32& image,int phase){
        int sx=phase*dx,sy=phase*dy;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            unsigned u=unsigned(x-sx),v=unsigned(y-sy);
            unsigned z=(u*0x5050d5u+v*0xa7c15u+0x165667b1u);
            z=(z^(z>>13))*0x85ebca6bu;
            image[y*W+x]=0xff000000u|(z&0xffffffu);
        }
        if(fixed)sx=sy=0;
        for(int y=94;y<222;y++)for(int x=940;x<1148;x++)
            image[(y+sy)*W+x+sx]=((x/cell+y/cell)&1)?0xff0aee2cu:0xffa10bffu;
        // A second, 16-pixel thin control. The one seed row in it
        // has a partial 4x4 footprint, with a complete one just above.
        if(extra)for(int v=289;v<305;v++)for(int u=310;u<523;u++){
            int x=vertical?v:u,y=vertical?u:v;
            image[(y+sy)*W+x+sx]=((x/cell+y/cell)&1)?0xff987654u:0xff789abcu;
        }
    };
    Pixels32 a(size),b(size),out((factor-1)*size),truth(size);
    draw(a,0);draw(b,factor);
    auto s=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto pl=std::make_unique<Plans>();
    Job j{s.get(),plane(a),plane(b),plane(out),0,70,2,false};
    Work w{j,levels.get(),factor-1,false,pl.get()};
    w.run();
    assert(w.scroll.active && w.scroll.dx==dx*factor && w.scroll.dy==dy*factor);
    for(int slot=1;slot<factor;slot++){
        draw(truth,slot);
        auto* p=reinterpret_cast<uint32_t*>(j.output(slot-1));
        // Both the panel and the moving texture outside it.
        for(int y=0;y<H;y++)for(int x=0;x<W;x++)assert(p[y*W+x]==truth[y*W+x]);
    }
    Pixels32 result(out.size());
    j.dest=plane(result);
    std::vector<uint8_t> local(Bands::storage,0x5b);
    Bands bands{w,local.data(),j,true};
    assert(!bands.execute([](Bands::Stage,auto fn,void* ctx,int n){return reverse_tasks(fn,ctx,n);}));
    assert(out==result);
    if(extra){
        assert(w.scroll.npanels==2 && factor==4);
        // The first rectangle spans multiple dispatch bands. A forward
        // pass and a reverse pass must produce the same merged list.
        Scroll other;
        assert(!other.find(j,factor-1,[](auto task,void* data,int count){
            for(int i=0;i<count;i++)task(data,i,0);
            return 0;
        }));
        assert(other.npanels==w.scroll.npanels);
        for(int i=0;i<other.npanels;i++){
            auto a=other.panels[i],b=w.scroll.panels[i];
            assert(a.left==b.left && a.right==b.right && a.top==b.top && a.bottom==b.bottom);
        }
        // The tile dispatcher must include donors near each control
        // even for a nonuniform phase set and reversed task order.
        assert(j.schedule.set(0x05030206,3));
        for(int k=0;k<draw_tasks;k++)w.render(k);
        j.dest=plane(out);
        for(int k=draw_tasks;k-->0;){
            int y=32*(k/(nx/group)),x=32*group*(k%(nx/group));
            w.scroll.draw_range<true>(j,nullptr,factor-1,x,y,low(y+32,H));
        }
        assert(out==result);
        // A changed pixel inside an otherwise identical full vector
        // must still use both sources when both shifted donors are hidden.
        constexpr int glyph=160*W+1024;
        b[glyph]^=0x00ffffffu;
        for(int k=0;k<draw_tasks;k++)w.render(k);
        for(int slot=0;slot<factor-1;slot++){
            auto t=phase(j,factor-1,slot);
            for(int c=0;c<4;c++){
                int at=glyph*4+c;
                assert(j.output(slot)[at]==lerp(j.a[at],j.b[at],t));
            }
        }
    }
}
int main(){
    for(int cell:{3,4,5})for(int factor:{2,4})for(bool fixed:{false,true}){
        repeat_panel(cell,factor,fixed,false,-1);
        repeat_panel(cell,factor,fixed,true,1);
    }
    repeat_panel(4,4,true,false,1,true);
    repeat_panel(4,4,true,true,-1,true);
    translate(-8,0,2,false,true,70);
    translate(24,-16,4,false,true,70);
    decisions();
    neighboring_shift();
    translate(-22,0,2,true,true);
    translate(0,-39,3,false,false);
    translate(36,12,4,false,true);
    translate(-200,72,4,false,false);
    translate(200,-72,4,false,true);
    for(int factor:{2,3,4}){
        translate(8,0,factor,false,false,61);
        translate(-23,7,factor,true,true,61);
    }
    translate(200,-72,4,false,true,61,0xfe7f01ffu);
    translate(-200,72,3,false,false,61,0x00060207u);
    translate(37,-19,2,true,true,61,0x0000030bu);
    std::printf("%dx%d integer translation and overlay checks passed\n",W,H);
}
