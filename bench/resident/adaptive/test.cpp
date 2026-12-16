// Hash the intermediate data too, so address, search and warp failures
// can be distinguished without exporting a recording from the simulator.
#include <stdio.h>
#include <stdlib.h>
#ifdef __hexagon__
#include "qurt.h"
#endif
#include "pipeline.h"
#include "check_project.h"
using namespace zr;
using namespace zr::adaptive;
static unsigned hash(const void* data,int n){
    const uint8_t* p=(const uint8_t*)data;
    unsigned v=1;
    for(int k=0;k<n;k+=4){
        uint32_t word;
        memcpy(&word,p+k,4);
        v=(v^word)*16777619u;
    }
    return v;
}
static void* allocate(int size){
#ifdef __hexagon__
    return memalign(128,size);
#else
    return aligned_alloc(128,size);
#endif
}
// Exercise raster ties, repeated layers, the extrema of motion encoding,
// uncorrelated outliers and clipped windows on all four sides.
static bool agreement(State& s,Plans& p){
    unsigned seed=1;
    for(int trial=0;trial<32;trial++){
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            seed=seed*1664525+1013904223;
            Move v{int(seed%399)-199,int((seed>>9)%143)-71,x+nx*y};
            int g=trial<16?trial%4:4;
            if(g==4){
                // Frequent ties and winners that stop and resume across groups of four.
                int k=(seed>>8)%(trial-13);
                v={k%4,k/4,x+nx*y};
            }
            if(g==0)v={-199,71,x+nx*y};
            if(g==1 || (g==2 && (seed>>28)<12)){
                v.x=(x+y)%2 ? -199 : 199;
                v.y=(x+y)%2 ? -71 : 71;
            }
            if(g==3 && x%5!=y%5)v.x=v.y=0;
            s.fine[y][x]=v;
        }
        for(int y=0;y<ny;y++){
            int mode=trial%3==0 ? 27:trial%3==1 ? 29:31;
            p.collect(s.fine,y,mode);
            for(int x=0;x<nx;x++){
                auto r=choose(s.fine,x,y,mode),q=p.p[y][x];
                if(distance(r.main,q.main) || distance(r.second,q.second) ||
                   r.main.cost!=q.main.cost || r.second.cost!=q.second.cost ||
                   r.dual!=q.dual || r.layers!=q.layers)return false;
            }
        }
    }
    return true;
}
// Independent checks for partial tile rows, nibble order, direction,
// clipped source cells, each phase and nonconsecutive output buffers.
static bool panel_check(State& s,uint8_t* a){
    constexpr int width=Midpoints::width;
    fixed::Map<width> map;
    // Adjacent even/odd cells alternate. A straight line must clear
    // the higher bar. A checker must satisfy both axes in both frames.
    for(int pass=0;pass<8;pass++){
        const int change[]={9,10,0,11,12,11,0,0};
        const int contrast[]={64,64,63,16,16,15,64,16};
        bool both=pass>=3 && pass!=6;
        bool present=pass==0 || pass==3 || pass==6;
        const int row=pass%2?0:ny-1;
        const int i0=(pass%3)*width;
        const int rows=low(8,qh-8*row);
        for(int r=high(0,8*row-1);r<low(qh,8*row+9);r++){
            for(int k=0;k<2;k++){
                auto p=s.g[k].y[r]+edge;
                for(int x=0;x<qw;x++){
                    int sign=pass==6?(r&1):(x^(both?r:0))&1;
                    if(pass==7 && k)sign=x&1;
                    p[x]=uint8_t(20+contrast[pass]*sign+k*change[pass]);
                }
                memset(p-edge,p[0],edge);
                memset(p+qw,p[qw-1],stride-edge-qw);
            }
        }
        memset(&map,0xff,sizeof(map));
        map.make(s,i0,row);
        for(int i=0;i<width*2;i++)for(int r=0;r<8;r++)
            if(((map.value[i]>>(4*r))&15u)!=(present && r<rows?15u:0u))return false;
    }
    // Exercise each bit in isolation and with simultaneous requests.
    // Model the last group of a rebased input and three distinct slots.
    uint8_t* b=a+4*bytes;
    int i0=nx-group,y0=4,rows=H-(ny-1)*32;
    Job j{&s,a,b,a+bytes,0,46,2,false};
    j.later[0]=a+3*bytes;
    j.later[1]=a+2*bytes;
    j.first_row=H-rows-y0;
    for(int n=1;n<=3;n++){
        memset(&map,0,sizeof(map));
        for(int i=0;i<group;i++)for(int r=0;r<rows/4;r++){
            int flag=i==0?255:(1<<((i*5+r*3+n)%8));
            int k=(i0%width+i)*2;
            map.value[k]|=unsigned(flag&15)<<(4*r);
            map.value[k+1]|=unsigned(flag>>4)<<(4*r);
        }
        for(int y=y0-1;y<=y0+rows;y++)for(int x=i0*32-1;x<W;x++){
            const int gap[]={0,1,79,80,8};
            int p=y*pitch+x*4;
            for(int c=0;c<4;c++){
                a[p+c]=uint8_t(c==3?255:20);
                b[p+c]=uint8_t(a[p+c]+(c==1?gap[(x+y)%5]:0));
                for(int k=0;k<3;k++)j.output(k)[p+c]=uint8_t(c==3?255:c==0?(83+(x&1)):c==1?20:x%3?230:20);
            }
        }
        if(n==1)fixed::restore<1>(j,map,i0,y0);
        if(n==2)fixed::restore<2>(j,map,i0,y0);
        if(n==3)fixed::restore<3>(j,map,i0,y0);
        for(int y=y0-1;y<=y0+rows;y++)for(int x=i0*32-1;x<W;x++){
            int i=x/32-i0,p=y*pitch+x*4;
            bool use=i>=0 && y>=y0 && y<y0+rows &&
                     (!i || (x%32)/4==(i*5+((y-y0)/4)*3+n)%8);
            for(int k=0;k<3;k++){
                int original[4]={83+(x&1),20,x%3?230:20,255};
                int gap=b[p+1]-a[p+1];
                int mid=avg(20,20+gap);
                int val=n==2?(60+(k+1)*gap+1)/3:
                        n==1 || k==1?mid:avg(mid,20+(k?gap:0));
                int dist=original[0]-20+val-20+original[2]-20;
                int still[4]={20,val,20,255};
                bool replace=k<n && use && gap<80 && dist>=64+3*gap;
                for(int c=0;c<4;c++)if(j.output(k)[p+c]!=(replace?still:original)[c])return false;
            }
        }
    }
    return true;
}
// Isolate the column scan from the ordinary four-row edge detector.
// Exercise both clipped band heights, both ends of the bit order, and
// every possible location of a single pixel that invalidates a match.
static bool rule_check(uint8_t* a,uint8_t* b){
    Job j{nullptr,a,b,nullptr,0,40,2,false};
    for(int rows:{16,24,32}){
        int y0=3,y1=y0+rows,x=W-32;
        for(int y=y0;y<y1;y++){
            int start=y*pitch+4*x;
            memset(a+start,20,128);memset(b+start,220,128);
        }
        for(int y=y0;y<y1;y++){
            int start=y*pitch+4*x;
            memset(a+start,120,128);memset(b+start,120,128);
            if(stationary_column(j,x,y0,y1)!=(y+1<y1))return false;
            for(int c=0;c<32;c++){
                int at=start+4*c+c%4;
                b[at]++;
                if(stationary_column(j,x,y0,y1))return false;
                b[at]--;
            }
            memset(a+start,20,128);memset(b+start,220,128);
        }
        // No change below a shared row, and no contrast on one side.
        for(int y=y0;y<y1;y++){
            int start=y*pitch+4*x;
            memset(b+start,20,128);
        }
        if(stationary_column(j,x,y0,y1))return false;
        int tail=(y1-1)*pitch+4*(x+15);
        memset(b+tail,220,4);
        if(stationary_column(j,x,y0,y1))return false;
        memset(a+tail,120,4);
        if(!stationary_column(j,x,y0,y1))return false;
    }
    return true;
}
#ifdef __hexagon__
// Check every possible number of distinct motions on both sides of
// the four-candidate reduction boundary, including non-adjacent ties.
template<int N>
static bool choice_check(const Job& j){
    const Move moves[8]={{},{-199,71,1},{199,-71,2},{0,1,3},{-1,-1,4},
                         {31,-9,5},{0,-7,6},{8,0,7}};
    for(int n=1;n<=N;n++)for(int k=0;k<=N;k++){
        int x=k%3==0?-16:k%3==1?W-16:W/2;
        int y=n%3==0?-16:n%3==1?32*ny-16:H/2;
        Move seq[N];
        for(int i=0;i<N;i++){
            seq[i]=moves[((i+k)%n+(k%2))%8];
            seq[i].cost=900-i;
        }
        auto all=middle_best<N,false,true>(j,x,y,seq,{0,0,0x7fffffff});
        auto few=distinct_choice<N,true>(j,x,y,seq);
        if(all.cost!=few.cost || distance(all,few))return false;
        all=middle_best<N,false,false>(j,x,y,seq,{0,0,0x7fffffff});
        few=distinct_choice<N,false>(j,x,y,seq);
        if(all.cost!=few.cost || distance(all,few))return false;
    }
    return true;
}
// Compare pruning to the full vector search on the same input. Include
// clamped footprints, a duplicate, a forced tie, and an empty second pass.
static bool step_check(const Job& j){
    unsigned seed=123;
    auto next=[&](){return seed=1664525*seed+1013904223;};
    for(int i=0;i<64;i++){
        int x=i<4?(i&1)*(W-32):int(next()%nx)*32;
        int y=i<4?(i/2)*(ny-1)*32:int(next()%ny)*32;
        Move trial[8]={};
        for(int k=1;k<7;k++)trial[k]={int(next()%399)-199,int(next()%143)-71,0};
        trial[1]={-199,71,0};
        trial[2]={199,-71,0};
        trial[7]=trial[1];
        Move start{1,-2,0x7fffffff};
        auto full=[&](Move v){return middle_best<8,false,true>(j,x,y,trial,v);};
        int floor=full(start).cost;
        int bounds[]={0,floor/2,floor,floor+1,floor*2,0x7fffffff};
        for(int cost:bounds){
            start.cost=cost;
            auto a=full(start),b=screen_step(j,x,y,trial,start);
            if(a.cost!=b.cost || distance(a,b))return false;
        }
    }
    return true;
}
#endif

#ifdef __hexagon__
// Compare the fused stationary path to separate phase renders. Check the
// output of every lane before the next trial overwrites it. Place the
// forward and reverse probes on different rows, including one-sided
// visibility and residuals immediately around the strict thresholds.
template<int Count>
static bool primary_check(State& s,uint8_t* a,unsigned schedule){
    auto b=a+4*bytes;
    Job j{&s,a,b,a+bytes,0,29,2,false};
    j.later[0]=a+3*bytes;
    j.later[1]=a+2*bytes;
    if(!j.schedule.set(schedule,Count))return false;
    constexpr int x=256,y=32,at=y*pitch+4*x;
    const int gaps[]={0,1,4,5,19,20,21,23,24,25,64,129};
    unsigned seed=37;
    for(int trial=0;trial<48;trial++){
        int sign=(trial&1)?-1:1;
        Plan p{{},{sign*(68+trial),sign*(12+trial%5),0},true,true,false};
        Checks q[Count]{};
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            Sample alt=alternate_tap(j,x,t,p.second);
            if(!q[k].bind(x,t,y,y+1,p,&alt))return false;
        }
        auto pixel=[](uint8_t* ptr,int v){
            ptr[0]=uint8_t(v);ptr[1]=43;ptr[2]=113;ptr[3]=255;
        };
        for(int i=0;i<32;i++){
            seed=seed*1664525+1013904223;
            int gap=gaps[(i+trial)%12],offset=y*pitch+4*i;
            for(int k=0;k<Count;k++){
                // Very early and late phases may coincide with a real
                // pixel or its probe. Write those real samples last.
                int z=gaps[((seed>>4)+k)%12];
                pixel(a+offset+q[k].other.a,96);
                pixel(b+offset+q[k].other.b,96+z);
            }
            pixel(a+at+4*i,16);
            pixel(b+at+4*i,16+gap);
            pixel(b+offset+q[0].to,16+((seed&1)?0:64));
            pixel(a+offset+q[0].from,16+gap+((seed&2)?0:64));
        }
        uint8_t expected[Count][128];
        for(int k=0;k<Count;k++){
            int t=phase(j,Count,k);
            layer_rows<false,false,true>(j,x,y,y+1,location<true>(x,t,{}),q[k],k,t,false);
            memcpy(expected[k],j.output(k)+at,128);
            memset(j.output(k)+at,0x5a,128);
        }
        fixed_primary<Count>(j,x,y,y+1,q);
        for(int k=0;k<Count;k++)if(memcmp(expected[k],j.output(k)+at,128))return false;
    }
    return true;
}
#endif
// Each of the 32 strips marks exactly one different pixel. The word at
// that lane must hold its bit, including bit 31. Values straddle the
// two inclusive/exclusive comparisons. Fill before loading the replay.
static bool support_check(uint8_t* a,uint8_t* b){
    memset(a,0,bytes);memset(b,0,bytes);
    constexpr int dx=64;
    int n=0;
    for(int k=0;k<192;k+=3){
        int x=k%16,y=k/16;
        if((x+y)&1)continue;
        int u=200+x*(W-433)/15+(x&&x<15?(13*k+7*y)%43-21:0);
        int v=72+y*(H-145)/11+(y&&y<11?(11*k+3*x)%35-17:0);
        auto p=b+v*pitch+u*4;
        for(int i=0;i<32;i++){
            p[4*i]=uint8_t(i==n?19:18);
            p[4*(dx+i)]=uint8_t(i==n?18:19);
        }
        ++n;
    }
    Job job{nullptr,a,b,nullptr,0,57,2,false};
    Translation::Search s{job};
    Translation::Search::Support sample{};
    s.verify<true>(dx,0,&sample);
    if(n!=32 || sample.x!=dx)return false;
    for(int i=0;i<32;i++)if(sample.word[i]!=(1u<<i))return false;
    return true;
}
// Verify the specialized scrolling renderer on real pixels, with
// independent first, middle and last timestamps and the bottom band.
static bool pan_check(Job j){
    using P=Project;
    if(!j.schedule.set(0xfe7f01ffu,3))return false;
    for(int i=0;i<24;i++){
        View v{};
        v.model.p[0]=i*37%399-199;
        v.model.p[1]=(i%3)?0:i*11%143-71;
        int x=32*(i%4==0?0:i%4==1?nx-1:i*7%nx);
        int y=32*(i%3==0?0:i%3==1?ny-1:i*5%ny);
        int end=low(y+32,H);
        for(int k=y;k<end;k+=16)
            P{v}.strip_pair(j,nullptr,3,x,k,low(end,k+16),16,false,false);
        auto digest=[&](){
            unsigned z=13;
            for(int slot=0;slot<3;slot++)for(int k=y;k<end;k++){
                auto p=j.output(slot)+k*pitch+x*4;
                z=z*16777619u^hash(p,128);
                memset(p,0x9a,128);
            }
            return z;
        };
        auto z=digest();
        v.translation=true;
        P{v}.pan(j,nullptr,3,x,y,end,v.model.p);
        if(digest()!=z)return false;
    }
    return true;
}
// Compare the fused four-strip loads against independent ordinary
// filters and export the same trace on the scalar and HVX builds.
static bool strip_check(Job j,FILE* out){
    using P=Project;
    if(!j.schedule.set(0xfe7f01ffu,3))return false;
    unsigned digest=37;
    for(int i=0;i<64;i++){
        int x=32*(1+i*7%(nx-2));
        int y=H/3+i;
        int first=i%8==0?-64:i%8==1?W+4:i%8==2?-7:x;
        int other=i%8==3?-40:i%8==4?W+30:i%8==5?W-14:x;
        auto a=P::Quarters::from({first,i,-i},{first,3*i+17,2*i+7});
        auto b=P::Quarters::from({other,-i,3*i},{other,-4*i-3,-2*i-1});
        int slot=i%3,t=phase(j,3,slot),end=y+5;
        auto read=[&](){
            unsigned code=17;
            for(int r=y;r<end;r++){
                auto p=j.output(slot)+r*pitch+4*x;
                code=code*16777619u^hash(p,128);
                memset(p,0xaa,128);
            }
            return code;
        };
        for(int k=0;k<4;k++)P::write(j,x,y,end,slot,t,a.tap[k],b.tap[k],8*k,8);
        auto ref=read();
        P::quarter_strip(j,nullptr,x,y,end,slot,t,a,b);
        if(read()!=ref)return false;
        digest=digest*16777619u^ref;
        if(i%8<6)continue;
        for(int k=0;k<2;k++)P::write(j,x,y,end,slot,t,a.tap[k],b.tap[k],16*k,16);
        ref=read();
#ifdef __hexagon__
        P::paired(j,x,y,end,slot,t,a.tap[0],b.tap[0],a.tap[1],b.tap[1]);
        if(read()!=ref)return false;
#endif
        digest=digest*16777619u^ref;
    }
    fprintf(out,"strips %08x\n",digest);
    return true;
}
// All four combinations of primary half taps cross all four
// alternate tap patterns at the midpoint. The other schedules
// exercise runs that switch between integer and fractional reads.
template<int Count>
static bool layer_check(Job j,FILE* out,unsigned schedule=0){
    j.mode=62;
    if(!j.schedule.set(schedule,Count))return false;
    unsigned digest=1;
    constexpr int col=8,y=67;
    for(int a=0;a<4;a++)for(int b=0;b<4;b++){
        Plan p{{10+(a&1),-6-(a>>1),0},{-22-(b&1),14+(b>>1),0},true,true,false};
        render_tile<Count,true,true>(j,col,y,y+5,p);
        for(int k=0;k<Count;k++)for(int row=y;row<y+5;row++)
            digest=digest*16777619u^hash(j.output(k)+row*pitch+col*128,128);
    }
    return fprintf(out,"layers %d %08x %08x\n",Count,schedule,digest)>0;
}

// Vary the slot count and use a nonuniform schedule. Compare a pair
// of outvoted horizontal layers against the explicitly local plan.
// Only the selected tile is writable by this invocation.
template<int Count>
static bool crossing_check(Job j,Plans& plans,FILE* out){
    constexpr int x=6,y=5,task=y*(nx/group)+x/group;
    constexpr unsigned skip=((1u<<group)-1)^(1u<<(x%group));
    j.mode=59;
    if(Count==3 && !j.schedule.set(0xfe7f01ffu,3))return false;
    Move v{-1,37,0};
    j.s->fine[y][x]=v;
    auto& m=plans.middle;
    m.adjusted[y][x]=v;
    m.screened[y][x]=false;
    for(int q=0;q<4;q++)m.corner[y+q/2][x+q%2]=q<2?v:Move{3,32,0};
    m.panels[y][x/Midpoints::width]={};
    auto& p=plans.p[y][x];
    p={{-27,0,0},{-13,0,0},true,true,true};
    auto paint=[&](){
        stagger<Count>(j,plans,task,skip,0,-27);
        unsigned h=17;
        for(int k=0;k<Count;k++)for(int row=0;row<32;row++)
            h=h*16777619u^hash(j.output(k)+(y*32+row)*pitch+x*128,128);
        return h;
    };
    if(!supported_center(j,plans,x,y,-27))return false;
    auto actual=paint();
    p={v,{},false,false,false};
    fprintf(out,"cross %d %08x\n",Count,actual);
    return paint()==actual;
}
// Exercise both 64-lane halves of the HVX comparison, including
// lanes reading the row padding. Compare all row winners on real
// input and on an asymmetric pattern with differing padding.
template<bool spread>
static bool peaks(Eighth* levels,FILE* out){
    Compass c{levels[0],levels[1]};
    for(int k=Compass::groups;k-->0;)Compass::measure<spread>(&c,k,0);
    unsigned digest=1;
    for(int y=0;y<Compass::rows;y++)for(int r=0;r<Compass::spin;r++){
        auto s=c.slot[y][r];
        if(s.y!=y-Compass::dy || s.r!=r-Compass::range ||
           diff(s.x,0)>Compass::dx || s.value<0 || s.value>(spread?17749:36*Compass::points))return false;
        digest=digest*16777619u^unsigned(s.x+Compass::dx);
        digest=digest*16777619u^unsigned(s.value);
    }
    return fprintf(out,spread?"detail %08x\n":"compass %08x\n",digest)>0;
}

static bool compass_check(Eighth* levels,FILE* out){
    if(!peaks<false>(levels,out) || !peaks<true>(levels,out))return false;
    // Each worker handles one angular sector and its reverse. Check
    // the selected score again without the table. Runtime contraction
    // may move a nearest-neighbor sample by one address.
    Turn turn(levels,0);
    Compass::Horizon ring{turn};
    for(int i=4;i-->0;){
        Compass::Horizon::grade(&ring,i,0);
        auto q=ring.sample[i];
        int cost=Bank::score<4,20>(turn.a,turn.b,q.z.axes());
        if(diff(cost,q.cost)>32 || q.z.momentum()>.18f)return false;
    }
    return true;
}

static uint32_t ramp_hash(Job& j,int mode,int n,bool arbitrary){
    View v{};
    Project p{v,nullptr};
    uint32_t h=2166136261u;
    for(int m=0;m<16;m++){
        int x=96;
        int l=mode==1?-88:mode==3?-7:54;
        int r=mode==2?W+64:mode==3?W-23:65;
        int row=20,hi=row+n;
        Project::Offset a{l,(m*25+8)%49-24,5*m%27-14},c{l,3*m+16,7*m-55};
        Project::Offset b{r,(m*37+3)%49-24,11*m%59-28},d{r,16-5*m,40-9*m};
        Project::Slope u{5*m-37,7*m-48},q{41-6*m,53-7*m};
        int phase=arbitrary?Schedule::code(1+(m*17)%254,255):m%5+1;
        p.slant(j,nullptr,x,row,hi,0,phase,a,b,c,d,u,q);
        for(int y=row;y<hi;y++)for(int k=0;k<128;k++)
            h=h*16777619u^j.output(0)[y*pitch+4*x+k];
    }
    return h;
}
// Exercise both views, one visible view in either direction, then
// border fallback. Include standard and arbitrary phase schedules.
static bool ramp_check(State& s,uint8_t* mem,FILE* out){
    constexpr int size=64*pitch;
    memset(mem,0,size*3);
    for(int k=0;k<64;k++)for(int q=0;q<10;q++){
        int x=q*32;
        if(q>5)x=W-(q-5)*32;
        for(int j=0;j<128;j++){
            int i=k*pitch+4*x+j;
            int v=(i*1237u)^(k*3341+17*j);
            mem[i]=uint8_t(v);
            mem[size+i]=uint8_t(j<36 || (j>=64 && j<68)?v:3*v+(k*7));
        }
    }
    Job j{&s,mem,mem+size,mem+2*size,0,64,2,false};
    for(int i=0;i<4;i++)for(int n=4;n<=16;n*=2){
        auto a=ramp_hash(j,i,n,false),b=ramp_hash(j,i,n,true);
        if(fprintf(out,"ramp %d %d %08x %08x\n",i,n,unsigned(a),unsigned(b))<0)return false;
    }
    return true;
}

// Cross all picture edges and a true interior row. Reuse an offset
// strip across neighboring tiles, then draw each tile from scratch.
// Both paths must agree, including changes of repair policy mid-row.
static bool seam_check(Job j,FILE* out){
    unsigned digest=17;
    for(int n=0;n<8;n++){
        j.mode=n<4?65:66;
        unsigned word=n==5?0x2f81:n==6?0x0107:n==7?0xfeff:0;
        if(!j.schedule.set(word,1))return false;
        int t=word?j.schedule.part[0]:n+1;
        for(int k=0;k<5;k++){
            int x0=k==4?96:k&1?W-128:0;
            int y0=k==4?96:k&2?(ny-1)*32:0,y1=low(y0+32,H);
            EdgeCache shared;
            for(int col=0;col<4;col++){
                int x=x0+col*32;
                int h=(n&1)?7:-17,v=(n&1)?-11:13;
                Plan p{{h,v,0},{-5,6,0},n==1 || n==6,false,n==3};
                if(n==0)p.main.y=0;
                if(n==4)p.main.x=0;
                Move side[4]={{8,-5,0},{8,-5,0},{-9,6,0},{-9,6,0}};
                bool repair=bool(n&2)!=(col==3);
                int mask=col<2?15:(n+4*k+col)&15;
                auto paint=[&](EdgeCache& cache,int slot){
                    Job copy=j;
                    copy.dest=j.dest+slot*bytes;
                    if(repair)seam<true,true>(copy,x,y0,y1,p,side,mask,0,t,cache,n>=4);
                    else seam<true>(copy,x,y0,y1,p,side,mask,0,t,cache,n>=4);
                };
                EdgeCache cold;
                paint(shared,0);paint(cold,1);
                for(int i=y0;i<y1;i++){
                    auto a=j.dest+i*pitch+x*4;
                    if(memcmp(a,a+bytes,128))return false;
                    digest=digest*16777619u^hash(a,128);
                }
            }
        }
    }
    return fprintf(out,"seams %08x\n",digest)>0;
}

extern "C" int main(int argc,char** argv) {
    if(argc!=3)return 1;
#ifdef __hexagon__
    if(qurt_hvx_lock(QURT_HVX_MODE_128B)!=QURT_EOK)return 2;
    alignas(128) uint8_t l[128],r[128],result[128];
    for(int mode=44;mode<=45;mode++){
        alignas(128) int base[32],rival[32],active[32],gate[32];
        for(int i=0;i<32;i++){
            base[i]=(i&1)?(1<<(i/4)):0;
            rival[i]=(i&2)?(1020-i):0;
            active[i]=(i&4)?0:-1;
        }
        V v=corner_gate(mode,*reinterpret_cast<V*>(base),*reinterpret_cast<V*>(rival));
        *reinterpret_cast<V*>(gate)=Q6_V_vand_VV(*reinterpret_cast<V*>(active),v);
        for(int i=0;i<32;i++){
            bool use=active[i] && (base[i] || (mode>=45 && !rival[i]));
            if((gate[i]>0)!=use)return 9;
        }
    }
    // Exercise both half-strip orientations, including residuals
    // exactly at the strict tests, with four identical weight bytes.
    for(int y=0;y<32;y++){
        alignas(128) int center[32],side[32],packed[32];
        int costs[]={0,1,8,9,15,16,38,39,41,1020};
        for(int x=0;x<32;x++){
            center[x]=costs[x%10];side[x]=costs[y%10];
        }
        for(int local=0;local<=1;local++){
            V a=*reinterpret_cast<V*>(center),b=*reinterpret_cast<V*>(side);
            *reinterpret_cast<V*>(packed)=grid_weight(66,y,local,a,b);
            for(int x=0;x<32;x++){
                auto w=local?paired_weight(x,y,center[x],side[x]):steady_weight(x,y);
                if(packed[x]!=w*0x01010101)return 23;
            }
        }
    }
    for(int i=0;i<65536;i+=128){
        for(int x=0;x<128;x++){l[x]=(i+x)>>8;r[x]=(i+x)&255;}
        // Every channel combination, every weight, both
        // values of the exact-match gate. Signed data would fail
        // this test at either byte endpoint.
        V a=load(l),b=load(r);
        for(int weight=0;weight<=64;weight++){
            V weights=Q6_V_vsplat_R(weight*0x01010101);
            for(int cost=0;cost<=1;cost++){
                *reinterpret_cast<V*>(result)=mix_corner(a,b,weights,Q6_V_vsplat_R(cost));
                for(int x=0;x<128;x++){
                    int expected=cost?((64-weight)*l[x]+weight*r[x]+32)/64:l[x];
                    if(result[x]!=expected)return 6;
                }
            }
        }
        for(int part=4;part<=5;part++){
            *reinterpret_cast<V*>(result)=lerp(load(l),load(r),part);
            for(int x=0;x<128;x++)if(result[x]!=(l[x]*(6-part)+r[x]*(part-3)+1)/3){
                printf("third %d mismatch %d %d got %d\n",part,l[x],r[x],result[x]);
                return 4;
            }
        }
    }
#endif
    auto s=static_cast<State*>(allocate(sizeof(State)));
    auto e=static_cast<Eighth*>(allocate(2*sizeof(Eighth)));
    auto a=static_cast<uint8_t*>(allocate(5*bytes));
    if(!a || !s || !e || !rule_check(a,a+4*bytes))return 7;
    if(!panel_check(*s,a)){printf("panel mismatch\n");return 11;}
#ifdef __hexagon__
    if(!primary_check<2>(*s,a,0) || !primary_check<3>(*s,a,0) ||
       !primary_check<2>(*s,a,0x00fe01ffu) || !primary_check<3>(*s,a,0xfe7f01ffu)){
        printf("stationary layer mismatch\n");return 12;
    }
#endif
    if(!support_check(a,a+4*bytes)){printf("repeat mask mismatch\n");return 13;}
    auto mask=new fixed::Overlay;
    bool ok=fixture::check_pins(*s,a) && fixture::check_overlay(*s,*mask);
    ok=ok && fixture::check_fringe(*s,*mask) && fixture::check_margin(*s,a);
    ok=ok && fixture::check_rescue(*s,a,*mask);
    delete mask;
    if(!ok){printf("projection match or overlay mismatch\n");return 14;}
    FILE* f=fopen(argv[1],"rb");
    FILE* out=fopen(argv[2],"wb");
    if(!e || !f || !out)return 3;
    Job job{s,a,a+4*bytes,a+bytes,0,10,2,false};
    // An arbitrary recording can be flat at the test tile. Exercise
    // both inputs on distinct textures before loading the real pair.
    unsigned seed=0x195d8b69;
    for(int i=0;i<=4;i+=4)for(int y=32;y<104;y++)for(int x=192;x<352;x++){
        uint8_t* p=a+i*bytes+y*pitch+4*x;
        seed=seed*1664525u+1013904223u;
        for(int c=0;c<3;c++)p[c]=uint8_t(seed>>(8+8*c));
        p[3]=255;
    }
    if(!layer_check<1>(job,out) || !layer_check<2>(job,out) ||
       !layer_check<3>(job,out) || !layer_check<3>(job,out,0xfe7f01ffu))return 17;
    if(!ramp_check(*s,a,out))return 19;
    if(fread(a,1,5*bytes,f)!=5*bytes)return 3;
    if(!seam_check(job,out)){printf("strip cache mismatch\n");return 21;}
    memset(s,0,sizeof(State));
#ifdef __hexagon__
    if(!choice_check<5>(job) || !choice_check<6>(job) || !choice_check<8>(job)){
        printf("distinct choice mismatch\n");return 10;
    }
    if(!step_check(job)){printf("masked step mismatch\n");return 8;}
#endif
    if(!pan_check(job)){printf("translation taps mismatch\n");return 14;}
    if(!strip_check(job,out)){printf("projection strips mismatch\n");return 15;}
    Work w{job,e,3};
    Plans* plans=new Plans;
    if(!crossing_check<1>(job,*plans,out) || !crossing_check<2>(job,*plans,out) ||
       !crossing_check<3>(job,*plans,out)){printf("crossing mismatch\n");return 16;}
    if(!agreement(*s,*plans)){printf("motion vote mismatch\n");return 5;}
    if(!fixture::check_stencil(*s,*plans)){printf("edge cache mismatch\n");return 20;}
    w.plans=plans;
    unsigned random=596021u;
    for(int k=0;k<2;k++){
        memset(e+k,k?255:0,sizeof(Eighth));
        for(int y=0;y<eh;y++)for(int x=0;x<ew;x++){
            random=random*1664525u+1013904223u;
            e[k].y[y][128+x]=uint8_t(random>>24);
        }
    }
    if(!compass_check(e,out))return 18;
    for(int j=0;j<eh;j++)w.prepare_row(j);
    if(!compass_check(e,out))return 18;
    for(int j=0;j<ny;j++)w.search_row(j);
    fprintf(out,"%08x %08x %08x\n",hash(s->g,sizeof(s->g)),hash(e,sizeof(Eighth)*2),
            hash(s->coarse,sizeof(Field)));
    Turn rotation(e,0);
    Turn::Long far{rotation};
    for(int k=5;k>=0;k--)Turn::Long::match(&far,k,0);
    fprintf(out,"span %08x %d\n",hash(far.cost,sizeof(far.cost)),far.pick());
    for(int mode=10;mode<=latest_mode;mode++){
        job.mode=mode;
        w.prepared();
        if(w.kind==Pair::Maybe)for(int j=0;j<eh;j++)w.compare(j);
        w.checked();
        if(mode==19 || mode>=27){
            if(w.moving())for(int j=0;j<ny;j++)w.search_row(j);
            fprintf(out,"wide %08x\n",hash(s->coarse,sizeof(Field)));
        }
        w.count=mode==10||mode==13?1:3;
        if(mode==15 || mode==19 || mode==22 || mode==25)w.count=2;
        if(mode==26 || mode==29)w.count=1;
        if(mode==30)w.count=2;
        if(mode==33)w.count=1;
        if(mode==34)w.count=2;
        w.searched();
        if(mode>=54){
            Turn window(e,0);
            for(int k=0;k<View::jobs;k++)Turn::match(&window,k,0);
            fprintf(out,"center %08x %d\n",hash(window.row,sizeof(window.row)),window.still);
        }
        w.separate_serial();
        if(w.moving())for(int j=0;j<ny;j++)w.refine(j);
        w.refined();
        if(w.needs_plans()){
#ifdef __hexagon__
            // Compare the worker's two barriers in reverse task order
            // against the host's serial motion, vote and corner passes.
            if(retained_mode(mode)){
                VoteBatch votes{w,0,ny,0};
                for(int i=ny+ny*split;i-->0;)VoteBatch::task<true>(&votes,i,0);
                for(int i=ny+(ny+1)*split;i-->0;)VoteBatch::task<false>(&votes,i,0);
            }else
#endif
            w.plan_all();
        }
        if(mode>=55)fprintf(out,"translation %d\n",int(w.camera.translation));
        if(mode>=57)fprintf(out,"periods %08x\n",hash(w.camera.periods.map,sizeof(w.camera.periods.map)));
        if(mode>=53)
            fprintf(out,"scroll %d %d %d\n",int(w.scroll.active),w.scroll.dx,w.scroll.dy);
        if(mode>=50){
            auto& v=w.camera;
            fprintf(out,"view %d %d %d %d",int(v.valid),int(v.guide),int(w.projected),int(v.continuity));
            if(v.valid){
                fprintf(out," %d",int(v.model.shape));
                for(float c:v.model.p)fprintf(out," %d",int(c*128));
            }
            fprintf(out,"\n");
        }
        if(mode>=48){
            fprintf(out,"boundary %d",int(w.line.valid));
            if(w.line.valid)fprintf(out," %08x",hash(w.line.shift,sizeof(w.line.shift)));
            fprintf(out,"\n");
        }
        if(mode>=47){
            fprintf(out,"overlays %d",int(w.sheets.solid));
            if(w.sheets.solid)for(auto c:w.sheets.detail.t)
                fprintf(out," %08x %08x %d %d",unsigned(c.a),unsigned(c.b),c.motion.x,c.motion.y);
            fprintf(out,"\n");
        }
        if(mode>=43)
            fprintf(out,"planes %d %d %d %d %d %d\n",int(w.sheets.active),w.sheets.front.x,
                    w.sheets.front.y,w.sheets.back.x,w.sheets.back.y,int(job.cut));
        fprintf(out,"%d %08x",mode,hash(s->fine,sizeof(Field)));
        if(w.needs_plans() && recenter(mode))
            fprintf(out," %08x",hash(plans->middle.adjusted,sizeof(Field)));
        if(w.needs_plans() && staggered(mode))
            fprintf(out," %08x",hash(plans->middle.corner,sizeof(plans->middle.corner)));
        if(w.needs_plans() && mode>=46){
            unsigned flags=17;
            for(auto& row:plans->middle.panels)for(auto& m:row)
                flags=flags*16777619u^hash(m.value,Midpoints::width*8);
            fprintf(out," %08x",flags);
        }
        for(int j=0;j<draw_tasks;j++)w.render(j);
        for(int k=0;k<w.count;k++)fprintf(out," %08x",hash(job.dest+k*bytes,bytes));
        fprintf(out,"\n");
    }
    fclose(out);
    fclose(f);
#ifdef __hexagon__
    qurt_hvx_unlock();
#endif
    delete plans;
    free(s);free(a);free(e);
    return 0;
}
