// Standalone CPU invariants. Build without NDEBUG so failed checks terminate.
#ifdef NDEBUG
#error Assertions are required for this test
#endif
#include "pipeline.h"
#include "detail.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
using namespace zr;
using namespace zr::adaptive;

static void geometry() {
    int total = 0;
    for (int dy=-8;dy<=8;++dy) {
        int candidate=start(dy);
        for (int dx=-24;dx<=24;++dx) {
            bool in_range=diff(dy,0)<=6 || diff(dx,0)<=8;
            bool dense=diff(dy,0)<=4 && diff(dx,0)<=7;
            bool expected=in_range && (dense || (dx+dy)%2==0);
            int end=diff(dy,0)>6 ? 8:24;
            assert((dx==candidate && dx<=end)==expected);
            if (expected) {
                ++total;
                candidate=advance(dx,dy);
            }
        }
    }
    assert(total==421);
    for(int n=1;n<=2;n++) {
        assert(phase(2,n-1)==3+n);
        for(int a=0;a<256;a++)for(int b=0;b<256;b++)
            assert(lerp(a,b,n+3)==((3-n)*a+n*b+1)/3);
        for(int dx=-199;dx<=199;dx++){
            Sample s=location<true>(1024,n+3,Move{dx,-dx,0});
            auto third=[](int t){assert(!t || t==4 || t==5);return t?t-3:0;};
            assert(s.bx-s.ax==dx && s.by-s.ay==-dx);
            assert(3*(s.ax-1024)+third(s.fx)==-n*dx && 3*s.ay+third(s.fy)==n*dx);
            Sample k=location<false>(1024,n+3,Move{dx,-dx,0});
            assert(!k.fx && !k.fy && k.bx-k.ax==dx && k.by-k.ay==-dx);
            assert(diff(3*(k.ax-1024),-n*dx)<=1 && diff(3*k.ay,n*dx)<=1);
        }
    }
    for (int dx = -199; dx <= 199; ++dx) for (int t = 1; t <= 3; ++t) {
        Sample s = location<true>(1024, t, Move{dx,-dx,0});
        assert(s.bx-s.ax == dx && s.by-s.ay == -dx);
        assert(4*(s.ax-1024)+s.fx == -t*dx && 4*s.ay+s.fy == t*dx);
        assert(0 <= s.fx && s.fx < 4 && 0 <= s.fy && s.fy < 4);
    }
    std::array<int,5> v{-5,-4,0,1,9};
    do {
        assert(median5(v[0],v[1],v[2],v[3],v[4]) == 0);
    } while (std::next_permutation(v.begin(),v.end()));
    Field f{};
    for(auto& row:f) for(auto& m:row) m = {-2,-2,0};
    f[3][4] = {2,0,0};
    f[3][5] = {2,0,0};
    f[4][5] = {-32,0,0};
    Plan p = choose(f,5,4);
    assert(p.dual && p.layers && p.main.x == -2 && p.main.y == -2 &&
           p.second.x == 2 && p.second.y == 0);
    assert(!choose(f,nx-1,ny-1).dual);
}

static void merge_votes() {
    // Exhaust both choices of every flag. A screened tile always
    // receives the adjusted plan, including both moves and their costs.
    for(int bits=0;bits<256;bits++){
        bool screen=bits&1,stationary=bits&2;
        Plan raw{{4,-3,17},{-1,9,23},bool(bits&4),bool(bits&8),true,true};
        Plan adjusted{{stationary?0:1,0,13},{8,-2,42},bool(bits&16),
                      bool(bits&32),bool(bits&64),bool(bits&128)};
        bool keep=!screen && (stationary || (raw.layers && !adjusted.layers));
        Plan expected=keep?raw:adjusted;
        if(!screen)expected.bracket=stationary && !expected.layers;
        merge_layer(raw,adjusted,screen);
        assert(!distance(raw.main,expected.main) && raw.main.cost==expected.main.cost);
        assert(!distance(raw.second,expected.second) && raw.second.cost==expected.second.cost);
        assert(raw.dual==expected.dual && raw.layers==expected.layers);
        assert(raw.bracket==expected.bracket && raw.prefer_main==expected.prefer_main);
    }
}

static void layers() {
    Plan smooth{{4,0,0},{},false,false,false};
    Plan original{{7,1,0},{-4,3,0},true,true,false};
    Plan p=original;
    merge_layer(p,smooth,false);
    assert(p.layers && p.dual && p.second.x==-4 && !p.bracket);
    smooth.layers=true;
    p=original;
    merge_layer(p,smooth,false);
    assert(p.main.x==4 && !p.bracket);
    original.layers=false;
    smooth.main={};
    p=original;
    merge_layer(p,smooth,false);
    assert(p.main.x==7 && !p.layers && p.bracket);
    assert(bracket(0,255,255)==251 && bracket(255,0,0)==4);
    assert(bracket(250,30,240)==244 && bracket(150,240,30)==150);
    for(int a=0;a<256;a++)for(int b=0;b<256;b++){
        for(int i:{0,a,b,127,255}){
            assert(bracket(i,a,b)==bracket(i,b,a));
            assert(bracket(i,a,b)==std::clamp(i,std::min(a,b)-4,std::max(a,b)+4));
        }
    }
}

static void visibility() {
    auto buf = std::make_unique<uint8_t[]>(2*bytes);
    auto a=buf.get(), b=a+bytes;
    Job j{nullptr,a,b,nullptr,0,18,2,false};
    // The first real's sample is really a foreground pixel. Tracking
    // it at +2 explains it exactly. Only the other real sees background.
    a[12*4] = b[14*4] = 96;
    b[10*4] = 208;
    auto detect=[&](int d,int first,int second,int best){
        return resolve_layer(j,{12,0,10,0,0,0},0,0,{2,0,0},d,first,second,best);
    };
    assert(detect(32,112,72,72)==b+10*4);
    assert(!detect(0,112,72,72));
    assert(!detect(32,20,72,72));
    assert(!detect(32,112,0,72));
    assert(!detect(32,112,72,4));
    a[8*4]=208;
    assert(!detect(32,112,72,72));
    b[14*4]=64;
    assert(detect(32,112,72,72)==a+12*4);
}

static void sequences() {
    auto s = std::make_unique<State>();
    auto levels = std::make_unique<Eighth[]>(2);
    std::vector<uint8_t> a(2*bytes), dst(3*bytes+32,0xbd);
    unsigned seed = 3;
    for(int i=0;i<bytes;++i) {
        seed = seed*1664525u+1013904223u;
        a[i] = a[i+bytes] = i%4==3?255:seed>>24;
    }
    Job j{s.get(),a.data(),a.data()+bytes,dst.data(),0,12,2,false};
    Work w{j,levels.get(),3};
    for(int slot=0;slot<21;slot++) {
        j.src = slot;
        w.run();
        assert(!j.cut);
        for(int k=0;k<w.count;++k)
            assert(!memcmp(dst.data()+k*bytes,a.data(),bytes));
        std::swap(j.a,j.b);
        std::fill(dst.begin(),dst.begin()+3*bytes,0xbd);
    }
    std::fill(a.begin()+bytes,a.end(),0);
    for(int i=bytes+3;i<2*bytes;i+=4) a[i]=255;
    j.src=0;
    w.count=1;
    w.run();
    assert(j.cut && !memcmp(dst.data(),j.b,bytes));
    for(auto i=dst.begin()+bytes;i!=dst.end();++i) assert(*i==0xbd);
}

static void separate_outputs(){
    auto s=std::make_unique<State>();
    std::vector<uint8_t> a(bytes,20),b(bytes,180),out(3*(bytes+1),0xbd);
    // The third image is physically first. Each phase has a guard byte.
    Job j{s.get(),a.data(),b.data(),out.data()+bytes+1,0,18,2,false};
    j.later[0]=out.data()+2*(bytes+1);
    j.later[1]=out.data();
    Work w{j,nullptr,3};
    for(int task=0;task<draw_tasks;task++)w.render(task);
    for(int k=0;k<3;k++){
        const uint8_t* image=j.output(k);
        for(int i=0;i<bytes;i++)assert(image[i]==60+k*40);
        assert(image[bytes]==0xbd);
    }
    std::fill(out.begin(),out.end(),0xbd);
    w.count=2;
    for(int task=0;task<draw_tasks;task++)w.render(task);
    for(int i=0;i<bytes;i++){
        assert(j.output(0)[i]==73 && j.output(1)[i]==127);
        assert(j.output(2)[i]==0xbd);
    }
    for(int k=0;k<3;k++)assert(j.output(k)[bytes]==0xbd);
}

static void cached(){
    auto s=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    std::vector<uint8_t> src(3*bytes),keep(2*bytes+128,0xbd),dst(bytes);
    unsigned seed=10;
    for(auto& c:src){seed=1664525u*seed+1013904223u;c=seed>>24;}
    for(int slot=0;slot<6;slot++){
        const auto* a=src.data()+(slot%3)*bytes;
        const auto* b=src.data()+((slot+1)%3)*bytes;
        Job j{s.get(),a,b,dst.data(),slot,18,2,false};
        j.history=keep.data();
        if(slot==1 || slot==4){
            std::fill(keep.begin(),keep.begin()+2*bytes,0);
            memset(levels.get(),0,2*sizeof(Eighth));
            j.reload=true;
        }
        Work w{j,levels.get(),1,true};
        for(int i=0;i<eh;i++)w.prepare_row(i);
        w.prepared();
        assert(j.a!=a && j.b!=b && !memcmp(j.a,a,bytes) && !memcmp(j.b,b,bytes));
        Eighth reference;
        for(int i=0;i<eh;i++)reference.reduce(s->g[slot&1],i);
        assert(!memcmp(&reference,&levels[slot&1],sizeof(reference)));
        for(int i=0;i<128;i++)assert(keep[2*bytes+i]==0xbd);
    }
}

static void boundaries(){
    std::vector<uint8_t> frame(bytes),ref(bytes);
    std::vector<int16_t> prev(bytes);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)
        frame[y*pitch+x*4]=ref[y*pitch+x*4]=x<32?0:129;
    diagnostic::Detail a,b,c;
    a.measure(frame.data(),ref.data(),prev.data());
    assert(!a.edge && !a.near && !a.squared && !a.temporal_n);
    assert(a.edge_n==3*(H*((W-1)/32)+W*((H-1)/32)));
    assert(a.offset_n==3*(H*((W+15)/32)+W*((H+15)/32)));
    assert(!a.offset_edge && !a.offset_near);
    assert(!a.dense && !a.worst_block);
    for(int y=0;y<H;y++)for(int x=32;x<W;x++)frame[y*pitch+x*4]+=64;
    b.measure(frame.data(),ref.data(),prev.data(),true);
    assert(b.edge==64*H && !b.near && b.peak==64 && b.severe==(W-32)*H);
    assert(b.dense==(W/32-1)*(H/32) && b.worst_block==1024);
    assert(b.temporal==64*(W-32)*H && b.temporal_n==3*H*W);
    c.measure(frame.data(),ref.data(),prev.data(),true);
    assert(!c.temporal && c.squared==uint64_t(64*64)*(W-32)*H);
    assert(!c.offset_edge && !c.offset_near);
    for(int y=0;y<H;y++)for(int x=16;x<W;x++)frame[y*pitch+x*4+1]+=17;
    diagnostic::Detail d;
    d.measure(frame.data(),ref.data());
    assert(d.offset_edge==17*H && !d.offset_near && d.edge==64*H);
    diagnostic::Detail e;
    frame=ref;
    for(int y=0;y<8;y++)for(int x=0;x<64;x++)frame[y*pitch+x*4+1]=32;
    frame[1]=31;
    e.measure(frame.data(),ref.data());
    assert(e.dense==1 && e.worst_block==256);
}

// Opposite, equally exact displacements can reconstruct very different
// colors in a periodic texture. Exercise both halves of both strip rows.
static void tied_predictions(){
    std::vector<uint8_t> a(bytes,40),b(bytes,170),out(bytes);
    Job j{nullptr,a.data(),b.data(),out.data(),0,44,2,false};
    Plan p{{2,0,0},{},false,false,false};
    Move side[4]={{-2,0,0},{-2,0,0},{-2,0,0},{-2,0,0}};
    for(int x:{0,31})for(int y:{8,23}){
        int at=y*pitch+4*(64+x),bit=1<<(2*(y/16)+x/16);
        auto check=[&](int mode,int mask,int expected,bool local=false){
            EdgeCache cache;
            j.mode=mode;
            seam<true>(j,64,0,32,p,side,mask,0,2,cache,local);
            for(int c=0;c<4;c++)assert(out[at+c]==expected);
        };
        std::fill_n(a.data()+at-4,4,220);
        std::fill_n(b.data()+at+4,4,220);
        std::fill_n(a.data()+at+4,4,35);
        std::fill_n(b.data()+at-4,4,35);
        int v=steady_weight(x,y);
        check(44,bit,220);
        check(45,bit^15,220);
        check(45,bit,((64-v)*220+v*35+32)/64);
        int t=seam_weight(x,y);
        check(66,bit,((64-v)*220+v*35+32)/64);
        check(66,bit,((64-t)*220+t*35+32)/64,true);
        check(66,bit^15,220,true);
        p.bracket=true;
        check(66,bit,((64-v)*220+v*35+32)/64,true);
        p.bracket=false;
        b[at-4]++;
        check(45,bit,220);
        check(66,bit,220,true);
        b[at-4]--;
        // Only the offset prediction is exact. All four channels
        // of the center now miss their partner by five.
        std::fill_n(b.data()+at+4,4,210);
        check(66,bit,((60-t)*215+(t+4)*35+32)/64,true);
        std::fill_n(b.data()+at,4,40);
        check(45,bit,40);
        check(66,bit,40,true);
    }
}

static void corners(){
    for(int y=0;y<32;y++)for(int x=0;x<32;x++){
        int v=corner_weight(x,y);
        assert(v>=0 && v<=4 && v==corner_weight(y,x));
        assert(v==corner_weight(31-x,y) && v==corner_weight(x,31-y));
        if(x<15)assert(v>=corner_weight(x+1,y));
        if(y<15)assert(v>=corner_weight(x,y+1));
        int w=steady_weight(x,y);
        assert(w>=8 && w<=56 && w==steady_weight(y,x));
        assert(w==steady_weight(31-x,y) && w==steady_weight(x,31-y));
        int u=seam_weight(x,y);
        assert(u==seam_weight(y,x) && u==seam_weight(31-x,31-y));
        assert(u+seam_weight((x+16)%32,(y+16)%32)==64);
        assert(u>=12 && u<=52);
        for(int cost:{0,1,8,9,15,16,38,39,41,1020})for(int q:{0,1,8,9,15,16,38,39,41,1020}){
            int a=paired_weight(x,y,cost,q);
            assert(a>=8 && a<=56);
            assert(a+paired_weight((x+16)%32,(y+16)%32,q,cost)==64);
            if(cost==q || (cost>=16 && q>=16))assert(a==u);
        }
        assert(paired_weight(x,y,38,15)==u && paired_weight(x,y,39,15)==u+4);
        assert(paired_weight(x,y,15,39)==u-4 && paired_weight(x,y,16,1020)==u);
        // Move only toward an equal contribution and do not overshoot.
        assert(w>=low(16*v,32) && w<=high(16*v,32));
        if(x>=2 && x<=13 && y>=2 && y<=13)assert(w==32);
    }
    assert(corner_weight(15,15)==0 && corner_weight(0,0)==4);
    assert(seam_weight(0,8)==52 && seam_weight(1,8)==36 && seam_weight(2,8)==32);
    assert(seam_weight(0,15)==32 && seam_weight(15,15)==12 && seam_weight(14,14)==28);
    assert(steady_weight(15,15)==8 && steady_weight(0,0)==56);
    for(int a=0;a<=255;a++)for(int b=0;b<=255;b++){
        // The CPU policy and nested byte averages must round identically.
        int half=(a+b)/2;
        assert(protect_center(a,b,0,0)==b);
        assert(protect_center(a,b,32,32)==a);
        assert(protect_center(a,b,32,33)==(half+a+1)/2);
        assert(protect_center(a,b,32,65)==(a+b+1)/2);
        assert(protect_center(a,b,32,97)==(half+b+1)/2);
    }
}

static void transitions(){
    auto s=std::make_unique<State>();
    auto l=std::make_unique<Eighth[]>(2);
    for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        s->coarse[y][x]={0,0,64*12};
        s->fine[y][x]={8*x,8*y,384*30};
    }
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
        int a=40+((x+3*y)%64);
        l[0].y[y][128+x]=a;
        l[1].y[y][128+x]=a+48;
    }
    assert(!changed_scene(*s,l[0],l[1]));
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++)
        l[1].y[y][128+x]=144-l[0].y[y][128+x];
    assert(changed_scene(*s,l[0],l[1]));
    assert(changed_scene(*s,l[1],l[0]));
    assert(changed_scene(*s,l[1],l[0],true));
    // The local search has no support. A translated triangular ramp
    // retains strong centered correlation in the eight-pixel probe.
    auto ramp=[](int k){k&=63;return 40+4*low(k,64-k);};
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
        l[0].y[y][128+x]=ramp(x+3*y);
        l[1].y[y][128+x]=ramp(x+3*y+56);
    }
    assert(changed_scene(*s,l[0],l[1]));
    assert(!changed_scene(*s,l[0],l[1],true));
    assert(!changed_scene(*s,l[1],l[0],true));
    assert(correspondence(l[0],l[1],4,0)==10);
    assert(!camera_move(l[0],l[0]));
    // Fixed bars can make two unrelated images highly correlated.
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
        int u=ramp(x+3*y);
        bool bar=y<eh/4 || y>=eh-eh/4;
        l[0].y[y][128+x]=bar?0:u;
        l[1].y[y][128+x]=bar?0:208-u;
    }
    assert(changed_scene(*s,l[0],l[1],true));
    for(auto& row:s->fine)for(auto& m:row)m={33,14,384*30};
    assert(!changed_scene(*s,l[0],l[1]));
    std::vector<uint8_t> a(bytes,31),b(bytes,57),out(bytes*3);
    Job j{s.get(),a.data(),b.data(),out.data(),0,23,2,true};
    for(int count=1;count<=3;count++){
        std::fill(out.begin(),out.end(),0xbd);
        Work w{j,l.get(),count};
        for(int k=0;k<draw_tasks;++k)w.render(k);
        for(int k=0;k<3;k++)for(int i=0;i<bytes;i++)
            assert(j.output(k)[i]==(k>=count?0xbd:2*(k+1)<=count+1?31:57));
    }
}

static void neighbors(){
    Plans map{};
    Move side[4]{};
    map.p[0][1].main={6,4,123};
    map.p[1][0].main={2,1,456};
    map.p[1][0].layers=true;
    assert(map.neighbors(0,0,side)==2 && side[1].x==6);
    map.p[1][0].layers=false;
    assert(map.neighbors(0,0,side)==10 && side[3].y==1);
    map.p[0][0].dual=true;
    assert(!map.neighbors(0,0,side));
    assert(feather(12,44,0,0,true)==12);
    assert(feather(12,44,10,33,false)==12);
    assert(feather(12,44,10,32,false)==20);
    assert(feather(12,44,10,10,true)==28);
    assert(feather(12,44,33,10,true)==36);
    assert(feather(12,44,33,10,false)==28);
}

static void exposures(){
    auto l=std::make_unique<Eighth[]>(2);
    std::vector<uint8_t> a(bytes,96),b(bytes,96);
    auto state=std::make_unique<State>();
    Job j{state.get(),a.data(),b.data(),nullptr,0,27,2,false};
    Work w{j,l.get(),1};
    auto confirm=[&](){
        w.prepared();
        assert(w.kind==Pair::Maybe);
        for(int row=0;row<eh;row++)w.compare(row);
        w.checked();
        return w.kind;
    };
    assert(confirm()==Pair::Same);
    ++b.back();
    assert(confirm()==Pair::Motion);
    for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
        int u=40+((x/3+3*y)%64);
        l[0].y[y][128+x]=u;l[1].y[y][128+x]=u*2;
    }
    assert(inspect_pair(l[0],l[1])==Pair::Fade);
    for(int y=1;y<eh;y+=4)for(int x=1;x<ew;x+=4)l[1].y[y][128+x]=126;
    assert(inspect_pair(l[0],l[1])==Pair::Motion);
}

static void filtered(){
    Field raw{};
    for(auto& row:raw)for(auto& v:row)v.cost=641;
    Plan pair{{1,0,200},{-2,2,22},true,true,false};
    auto at=[&](int x,int y){Plan p=pair;limit_close_motion(raw,x,y,p,{3,-1,100});return p;};
    Plan p=at(0,0);
    assert(!p.layers && !p.dual && p.main.x==3 && p.main.y==-1);
    raw[2][2].cost=640;
    assert(at(0,0).layers && at(4,4).dual && !at(5,4).dual);
    raw[ny-1][nx-1].cost=0;
    assert(at(nx-1,ny-1).dual);
    pair.second.y=3;
    assert(at(0,5).dual);
    pair.main.x=0;
    pair.dual=false;
    p=at(0,5);
    assert(!p.dual && !p.layers && p.main.x==-2 && p.main.y==3);
    pair.layers=false;
    assert(at(0,5).main.x==0);
    for(int a=0;a<256;a++)for(int b=0;b<256;b++)for(int t=1;t<=5;t++){
        assert(grid_time(a,b,t,false)==lerp(a,b,t));
        int expected=t>=4?lerp(a,b,t):(a*(4-t)+b*t)/4;
        assert(grid_time(a,b,t,true)==expected);
    }
}

static void masked_motion(){
    std::vector<uint8_t> a(bytes,18),b(bytes,80);
    Job j{nullptr,a.data(),b.data(),nullptr,0,39,2,false};
    auto pixel=[](std::vector<uint8_t>& v,int x,int y,uint8_t value){
        memset(v.data()+pitch*y+x*4,value,3);
        v[pitch*y+x*4+3]=255;
    };
    for(int i=3;i<bytes;i+=4)a[i]=b[i]=255;
    // An isolated line at an aligned tile edge must not wrap around
    // to compare with the first pixel of that strip.
    pixel(a,31,3,230);pixel(b,31,3,230);
    pixel(a,31,4,230);pixel(b,31,4,230);
    assert(!stationary_edge(j,0,0,32));
    pixel(a,10,3,230);pixel(b,10,3,230);
    assert(stationary_edge(j,0,0,32));
    assert(!stationary_edge(j,32,0,32));
    // The origin of the last visible stripe is still a valid real pixel.
    int bottom=H-H%32;
    pixel(a,W-3,H-2,216);pixel(b,W-3,H-2,216);
    assert(stationary_edge(j,W-32,bottom,H));
    assert(!change_at(j,W-4,H-3,2,2));
    assert(change_at(j,W-4,H-3,0,2)>20);
    Pixels raw,selected;
    for(int t=1;t<=5;t++){
        Sample s{7,0,16,0,0,0};
        trajectory<false>(j,s,3,t,raw);
        trajectory<true>(j,s,3,t,selected);
        assert(selected.rgba[3][0]==80 && selected.cost[3]==raw.cost[3]/4);
        assert(selected.rgba[4][0]==raw.rgba[4][0] && selected.cost[4]==raw.cost[4]);
        std::swap(s.ax,s.bx);
        trajectory<true>(j,s,3,t,selected);
        assert(selected.rgba[3][0]==18);
        // A single contaminated bilinear tap is sufficient. A second
        // occluded endpoint removes the evidence for replacing either.
        s={6,0,16,0,t,t};
        trajectory<true>(j,s,3,t,selected);
        assert(selected.rgba[3][0]==80);
        s.bx=7;
        trajectory<false>(j,s,3,t,raw);
        trajectory<true>(j,s,3,t,selected);
        assert(selected.rgba[3][0]==raw.rgba[3][0] && selected.cost[3]==raw.cost[3]);
    }
    // Equal inputs and exact trajectory agreement require no repair.
    j.b=a.data();
    assert(!stationary_edge(j,0,0,32));
    trajectory<true>(j,{7,0,7,0,0,0},3,2,selected);
    assert(selected.rgba[3][0]==230 && !selected.cost[3]);
}

static void screen_matching(){
    std::vector<uint8_t> a(bytes,18),b(bytes,80);
    auto state=std::make_unique<State>();
    Job j{state.get(),a.data(),b.data(),nullptr,0,40,2,false};
    for(int i=3;i<bytes;i+=4)a[i]=b[i]=255;
    auto fix=[&](int x,int y){
        memset(a.data()+pitch*y+x*4,230,3);
        memset(b.data()+pitch*y+x*4,230,3);
    };
    // A one-pixel horizontal rule between the four standard lines.
    // The column probe alone cannot promote an isolated coincidence.
    fix(15,8);
    assert(!stationary_cross(j,0,0,32));
    for(int x=0;x<32;x++)fix(x,8);
    assert(!stationary_edge(j,0,0,32));
    assert(stationary_cross(j,0,0,32));
    assert(!stationary_cross(j,32,0,32));
    for(int y:{4,12,20,28})fix(0,y);
    for(int direction:{-1,1}){
        Move m{direction,0,0};
        int plain=middle_taps(j,0,0,m),weighted=middle_taps<true>(j,0,0,m);
        // Only one of the 32 samples in each row has a fixed endpoint.
        int delta=direction==1?230-80:230-18;
        assert(plain-weighted==4*(3*delta-12));
    }
    assert(middle_taps(j,0,0,{})==middle_taps<true>(j,0,0,{}));
    for(int y=0;y<3;y++)for(int x=0;x<3;x++){
        state->fine[y][x]={0,0,7000};
        state->stroke[y][x]=x<2 && y<2;
    }
    assert(!obstructed(j,1,1));
    state->stroke[2][1]=1;
    assert(obstructed(j,1,1));
    assert(!obstructed(j,0,0));
    assert(stroke_near(*state,2,2) && !stroke_near(*state,3,3));
    state->fine[1][2].cost=640;
    assert(!obstructed(j,1,1));
    state->fine[1][2].cost=641;
    assert(obstructed(j,1,1));
}

int main(){
    screen_matching();
    masked_motion();
    filtered();
    tied_predictions();
    corners();
    exposures();
    neighbors();
    transitions();
    boundaries();
    geometry();
    layers();
    merge_votes();
    visibility();
    sequences();
    separate_outputs();
    cached();
    puts("Geometry, consensus, rolling history, restart and cut checks passed");
}
