// Windowed vs whole-frame. Deliberately reverse task order, change the
// storage order of the output planes and check the uncommitted error path.
#ifdef NDEBUG
#error Run this check with assertions enabled
#endif
#include "bands.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using namespace zr;
using namespace zr::adaptive;
using Bytes=std::vector<uint8_t>;
using Batch=std::array<Bytes,3>;

static void init(Work& w,int seed){
    for(int i=0;i<eh;i++)w.prepare_row(i);
    w.prepared();
    w.checked();
    assert(w.moving());
    if(seed==2){
        // Deliberately uncorrelated inputs, coarse positions and scores.
        // This forces the final cut veto after speculative rendering.
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            int dx=((13*x+17*y)%41-20)*8,dy=((7*x+11*y)%17-8)*8;
            w.job.s->coarse[y][x]={dx,dy,1024};
        }
    }else if(!seed){
        for(int y=0;y<ny;y++)w.search_row(y);
    }else{
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            // Force refinement all the way out to the edges of the search.
            int dx=(x+y+seed)%2?-192:192,dy=(x+seed)%2?-64:64;
            w.job.s->coarse[y][x]={dx,dy,256};
        }
    }
    w.searched();
    w.separate_serial();
    assert(!w.sheets.active);
}
static void check_window(int mode,int count,int seed,bool scroll,uint32_t word=0) {
    Bytes a(bytes),b(bytes),local(Bands::storage,0x5c);
    Batch full,parts;
    for(auto& v:full)v.resize(bytes,0x12);
    for(auto& v:parts)v.resize(bytes,0x12);
    uint32_t r=171;
    for(int i=0;i<bytes;i+=4){
        auto noise=[&](){r=1664525*r+1013904223;return uint8_t(r>>24);};
        for(int c=0;c<3;c++){a[i+c]=noise();b[i+c]=noise();}
        a[i+3]=b[i+3]=255;
    }
    if(!seed){
        // Several independent bands, including a layer over moving scenery.
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int dx=(x/120+y/100)%2?26:-12,dy=y/156%2?59:-48;
            if(x%13<4){dx=0;dy=0;}
            memcpy(b.data()+y*pitch+x*4,
                   a.data()+bound(y+dy,H-1)*pitch+bound(x+dx,W-1)*4,4);
        }
    }
    auto global=std::make_unique<State>(),window=std::make_unique<State>();
    auto g=std::make_unique<Plans>(),p=std::make_unique<Plans>();
    Job ref{global.get(),a.data(),b.data(),full[0].data(),0,mode,2,false};
    Job dst{window.get(),a.data(),b.data(),parts[0].data(),0,mode,2,false};
    assert(ref.schedule.set(word,count) && dst.schedule.set(word,count));
    ref.later[0]=full[2].data();ref.later[1]=full[1].data();
    dst.later[0]=parts[2].data();dst.later[1]=parts[1].data();
    auto levels=std::make_unique<Eighth[]>(2);
    Work w{ref,levels.get(),count,false,g.get()};
    init(w,seed);
    for(int y=0;y<ny;y++)w.refine(y);
    w.refined();
    assert(ref.cut==(seed==2));
    if(w.needs_plans())w.plan_all();
    for(int i=0;i<draw_tasks;i++)w.render(i);
    Work q{dst,levels.get(),count,false,p.get()};
    init(q,seed);
    Bands bands{q,local.data(),dst,scroll};
    using Task=void(*)(void*,int,int);
    if(mode==29){
        int rc=bands.execute([](Bands::Stage,Task,void*,int){return 17;});
        assert(rc==17 && dst.a==a.data() && dst.b==b.data() && dst.first_row==0);
    }
    if(retained_mode(mode) && !seed){
        for(auto fail:{Bands::Primary,Bands::Secondary}){
            int rc=bands.execute([&](Bands::Stage s,Task task,void* context,int n){
                if(s==fail)return 18;
                for(int i=0;i<n;i++)task(context,i,0);
                return 0;
            });
            assert(rc==18 && dst.a==a.data() && dst.b==b.data() && !dst.first_row && !dst.history);
            assert(dst.dest==parts[0].data() && dst.later[0]==parts[2].data());
        }
    }
    if(mode>=62 && seed==2){
        // Failure at confirmation invalidates the speculative output.
        int rc=bands.execute([&](Bands::Stage s,Task task,void* context,int n){
            if(s==Bands::Confirm)return 19;
            for(int i=n;i-->0;)task(context,i,0);
            return 0;
        });
        assert(rc==19 && dst.a==a.data() && dst.b==b.data() && !dst.first_row && !dst.history);
        assert(dst.dest==parts[0].data() && dst.later[0]==parts[2].data());
    }
    int nr=0,np=0,nd=0,nm=0,nc=0;
    int rc=bands.execute([&](Bands::Stage s,Task task,void* context,int n){
        assert(n>0);
        if(s==Bands::Refine)nr+=n;
        if(s==Bands::Polish)nm+=n;
        if(s==Bands::Connect)nc+=n;
        if(s==Bands::PlanRow)np+=n;
        if(s==Bands::Primary || s==Bands::Secondary){
            const auto& batch=*static_cast<VoteBatch*>(context);
            assert(retained_mode(mode) && batch.count>0 && batch.count<=n);
            if(s==Bands::Primary){
                assert(batch.first==np && batch.offset==nm);
                np+=batch.count;
                nm+=n-batch.count;
            }else{
                assert(batch.first+batch.count==np && batch.offset==nc);
                nc+=n-batch.count;
            }
        }
        if(s==Bands::Draw)nd+=n;
        for(int i=n-1;i>=0;i--)task(context,i,0);
        return 0;
    });
    assert(!rc && nr==ny*Bands::pieces && np==ny && nd==(1+int(ref.cut))*draw_tasks);
    assert(nm==int(recenter(mode))*ny*split && nc==int(staggered(mode))*(ny+1)*split);
    assert(dst.a==a.data() && dst.b==b.data() && !dst.first_row && !dst.history);
    assert(dst.dest==parts[0].data() && dst.later[0]==parts[2].data() && ref.cut==dst.cut);
    assert(!memcmp(global->fine,window->fine,sizeof(Field)));
    if(mode>=40){
        assert(!memcmp(global->stroke,window->stroke,sizeof(global->stroke)));
        if(!ref.cut){
            assert(!memcmp(g->middle.screened,p->middle.screened,sizeof(g->middle.screened)));
            assert(!memcmp(g->middle.adjusted,p->middle.adjusted,sizeof(Field)));
            assert(!memcmp(g->middle.corner,p->middle.corner,sizeof(g->middle.corner)));
            if(mode>=46)assert(!memcmp(g->middle.panels,p->middle.panels,sizeof(g->middle.panels)));
        }
    }
    assert(full==parts);
}
// The first two rows of a rebased window can see the far side of
// a second motion. Make that out-of-window sample decide the result.
static void far_layer(bool timed=false){
    constexpr int first=256,offset=first*pitch;
    Bytes a(bytes),b(bytes),local(Bands::storage);
    Batch full,parts;
    for(auto& v:full)v.resize(bytes);
    for(auto& v:parts)v.resize(bytes);
    auto p=std::make_unique<Plans>();
    auto state=std::make_unique<State>();
    Job src{state.get(),a.data(),b.data(),full[0].data(),0,timed?54:40,2,false};
    if(timed)assert(src.schedule.set(0xfe7f01ffu,3));
    src.later[0]=full[2].data();
    src.later[1]=full[1].data();
    Job dst=src;
    dst.dest=parts[0].data();
    dst.later[0]=parts[2].data();
    dst.later[1]=parts[1].data();
    Work w{src,nullptr,3,false,p.get()},q{dst,nullptr,3,false,p.get()};
    Bands bands{q,local.data(),dst,true};
    bands.first=first;
    dst.first_row=first;
    dst.a=local.data();
    dst.b=local.data()+Bands::plane;
    dst.dest+=offset;
    for(auto& out:dst.later)out+=offset;
    auto fill=[](Bytes& plane,int start,int n,int grey){
        for(int at=start*pitch;at<(start+n)*pitch;at+=4){
            plane[at]=plane[at+1]=plane[at+2]=uint8_t(grey);
            plane[at+3]=255;
        }
    };
    for(int row:{10,11,12})for(int sign:{-1,1})for(bool dual:{false,true}){
        for(auto& v:full)memset(v.data(),0x1d,bytes);
        for(auto& v:parts)memset(v.data(),0x1d,bytes);
        fill(a,0,H,10);
        fill(b,0,H,200);
        fill(sign>0?b:a,row*32-(timed?142:124),1,sign>0?10:200);
        for(int i=0;i<2*Bands::rows/8;i++)bands.fill(i);
        const int x=group-1;
        p->p[row][x]={{0,sign*71,0},{0,-sign*71,0},dual,true,false};
        const int task=row*Bands::tasks_per_row;
        w.render(task);
        bands.base=task;
        Bands::dispatch<Bands::Draw>(&bands,0,0);
        int at=row*32*pitch+x*128;
        assert(src.output(sign>0?2:0)[at]==(sign>0?200:10));
        assert(parts==full);
    }
}
// Near the top of a sliding band, a distant alternate can cause the
// entire group to read the original images. An adjacent tile still
// needs its overlay restoration on that route.
void far_overlay(){
    constexpr int first=256,row=10,slot=1;
    constexpr int at=row*32*pitch+slot*128;
    Bytes a(bytes,220),b(bytes,220),got(bytes,1),expected(bytes,1),cache(Bands::storage);
    for(int k=3;k<bytes;k+=4)a[k]=b[k]=255;
    for(int i=0;i<4;i++)for(int c=0;c<3;c++){
        a[at+4*i+c]=80;b[at+4*i+c]=120;
    }
    auto plan=std::make_unique<Plans>();
    auto state=std::make_unique<State>();
    auto& mask=plan->overlay;
    mask.part[row][0].value[slot*2]=1;
    mask.used[row][0]=1;
    plan->p[row][group-1]={{0,71,0},{0,-71,0},true,true,false};
    plan->p[row][slot].main={-32,0,0};
    for(int i=0;i<4;i++)plan->middle.corner[row+i/2][slot+i%2]={-32,0,0};
    Job src{state.get(),a.data(),b.data(),expected.data(),0,60,2,false};
    Work full{src,nullptr,1,false,plan.get()};
    constexpr int task=row*Bands::tasks_per_row;
    full.render(task);
    assert(expected[at]>150);
    full.overlay=&mask;
    full.render(task);
    assert(expected[at]==100);
    Job dst=src;dst.dest=got.data();
    Work parts{dst,nullptr,1,false,plan.get()};
    parts.overlay=&mask;
    Bands bands{parts,cache.data(),dst,true};
    bands.first=dst.first_row=first;
    dst.a=cache.data();dst.b=cache.data()+Bands::plane;
    dst.dest+=first*pitch;
    for(int i=0;i<2*Bands::rows/8;i++)bands.fill(i);
    bands.base=task;
    Bands::dispatch<Bands::Draw>(&bands,0,0);
    assert(got==expected);
}
int main(){
    far_overlay();
    far_layer();
    far_layer(true);
    for(bool scroll:{false,true}){
        check_window(54,3,0,scroll,0xfe7f01ffu);
        check_window(52,2,1,scroll,0x00040105u);
        check_window(53,1,2,scroll,0x0000010bu);
        check_window(54,1,0,scroll,0x00000203u);
        check_window(55,3,2,scroll,0x04030105u);
        check_window(55,2,1,scroll,0x00fe01ffu);
        check_window(56,3,0,scroll,0xfe7f01ffu);
        check_window(57,3,0,scroll,0xfe7f01ffu);
        check_window(57,2,1,scroll,0x00040105u);
        check_window(62,3,0,scroll,0xfe7f01ffu);
        check_window(62,2,1,scroll,0x00040105u);
        check_window(62,1,2,scroll,0x0000010bu);
        check_window(63,3,1,scroll,0xfe7f01ffu);
        check_window(63,2,2,scroll,0x00040105u);
        check_window(63,1,0,scroll,0x0000010bu);
        check_window(64,3,1,scroll,0xfe7f01ffu);
        check_window(64,2,2,scroll,0x00040105u);
        check_window(64,1,0,scroll,0x0000010bu);
        check_window(65,3,1,scroll,0xfe7f01ffu);
        check_window(65,2,2,scroll,0x00040105u);
        check_window(65,1,0,scroll,0x0000010bu);
    }
    for(bool scroll:{false,true}){
        for(int mode:{24,27,28,29,30,31,32})check_window(mode,mode%3+1,mode%2,scroll);
        for(int n=1;n<=3;n++){
            check_window(30,n,1,scroll);
            check_window(29,n,2,scroll);
            for(int mode=33;mode<=latest_mode;mode++)check_window(mode,n,(n+mode)%3,scroll);
        }
    }
    printf("%dx%d banded refinement, votes, edge replication, arbitrary slots and rollback passed\n",W,H);
}
