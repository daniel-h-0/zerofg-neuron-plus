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

static void init(Work& w,int seed,uint8_t* prefix=nullptr){
    Bands::Prefix p{w,prefix};
    for(int i=0;i<eh;i++){
        if(p.allowed(false))Bands::Prefix::stage(&p,i,0);
        else w.prepare_row(i);
    }
    w.prepared();
    w.checked();
    assert(w.moving());
    if(seed==2){
        // Deliberately uncorrelated inputs, coarse positions and scores.
        // This forces a cut even with a moving coarse field.
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            int dx=((13*x+17*y)%41-20)*8,dy=((7*x+11*y)%17-8)*8;
            w.job.s->coarse[y][x]={dx,dy,1024};
        }
    }else if(seed==3){
        // At the coarse floor, good refined matches must still lead
        // to the ordinary vote and draw, including the last short row.
        for(auto& row:w.job.s->coarse)for(auto& m:row)m={8,0,6*64};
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
    if(seed!=3)w.separate_serial();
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
    if(seed==3)for(int y=0;y<H;y++)for(int x=0;x<W;x++)
        memcpy(b.data()+y*pitch+x*4,a.data()+y*pitch+bound(x-8,W-1)*4,4);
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
    init(q,seed,local.data());
    Bands bands{q,local.data(),dst,scroll};
    bands.primed=Bands::Prefix{q,local.data()}.allowed(false);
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
            assert(!bands.primed);
            assert(rc==18 && dst.a==a.data() && dst.b==b.data() && !dst.first_row && !dst.history);
            assert(dst.dest==parts[0].data() && dst.later[0]==parts[2].data());
        }
    }
    if(mode>=62 && seed==2){
        // Nothing can be published on a confirmation failure.
        int rc=bands.execute([&](Bands::Stage s,Task task,void* context,int n){
            if(s==Bands::Confirm)return 19;
            for(int i=n;i-->0;)task(context,i,0);
            return 0;
        });
        assert(!bands.primed);
        assert(rc==19 && dst.a==a.data() && dst.b==b.data() && !dst.first_row && !dst.history);
        assert(dst.dest==parts[0].data() && dst.later[0]==parts[2].data());
    }
    bool early=bands.confirm_first(false);
    assert(!bands.confirm_first(true));
    if(mode<70 || count==1)assert(!early);
    if(mode>=70 && count>1 && (seed==2 || seed==3)){
        assert(early);
        bool old=dst.schedule.partial;
        bands.source.schedule.partial=true;
        assert(!bands.confirm_first(false));
        bands.source.schedule.partial=old;
        q.camera.valid=true;
        assert(!bands.confirm_first(false));
        q.camera.valid=false;
        if(seed==3){
            --window->coarse[0][0].cost;
            assert(!bands.confirm_first(false));
            ++window->coarse[0][0].cost;
        }
        bands.source.history=local.data();
        assert(!bands.confirm_first(false));
        bands.source.history=nullptr;
        if(seed==3 && scroll && !word){
            // The tentative cut was vetoed. Fail successive stages
            // of the ordinary window route, including a draw after
            // advancing. A retry must use the original three outputs
            // and sources, with no stale prefix or partial schedule.
            const Job original=dst;
            for(auto fail:{Bands::Refine,Bands::Primary,Bands::Secondary,Bands::Shift,Bands::Draw}){
                int rc=bands.execute([&](Bands::Stage s,Task task,void* context,int n){
                    if(s==fail && (s!=Bands::Draw || dst.first_row)){
                        assert(!dst.cut);
                        return 21;
                    }
                    for(int i=n;i-->0;)task(context,i,0);
                    return 0;
                });
                assert(rc==21 && !bands.primed && !dst.cut && !dst.history && !dst.first_row);
                assert(dst.a==original.a && dst.b==original.b && dst.s==original.s);
                assert(dst.src==original.src && dst.mode==original.mode && dst.phase==original.phase);
                assert(dst.reload==original.reload && dst.schedule.d==original.schedule.d);
                assert(dst.schedule.partial==original.schedule.partial);
                for(int i=0;i<3;i++){
                    assert(dst.output(i)==original.output(i));
                    assert(dst.schedule.n[i]==original.schedule.n[i]);
                    assert(dst.schedule.part[i]==original.schedule.part[i]);
                }
            }
        }
        if(seed==2)for(auto fail:{Bands::Refine,Bands::Draw}){
            int rc=bands.execute([&](Bands::Stage s,Task task,void* context,int n){
                assert(s==Bands::Refine || s==Bands::Confirm || s==Bands::Draw);
                if(s==fail){
                    assert(!dst.first_row && !dst.history && dst.cut==(fail==Bands::Draw));
                    assert(n==(fail==Bands::Draw?draw_tasks:ny*Bands::pieces));
                    assert(dst.a==a.data() && dst.b==b.data());
                    return 20;
                }
                for(int i=n;i-->0;)task(context,i,0);
                return 0;
            });
            assert(rc==20 && !dst.cut && !dst.history && !dst.first_row);
            assert(dst.a==a.data() && dst.b==b.data());
            assert(dst.dest==parts[0].data() && dst.later[0]==parts[2].data());
        }
    }
    int copies=0;
    int nr=0,np=0,nd=0,nm=0,nc=0;
    int rc=bands.execute([&](Bands::Stage s,Task task,void* context,int n){
        assert(n>0);
        if(s==Bands::Copy || s==Bands::Shift)copies+=n;
        if(s==Bands::Refine){
            if(early)assert(!copies && !nr && n==ny*Bands::pieces);
            nr+=n;
        }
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
    assert(!rc && nr==ny*Bands::pieces);
    if(early && ref.cut)assert(!copies && !np && !nm && !nc && nd==draw_tasks);
    else{
        assert(copies && np==ny && nd==(1+int(ref.cut))*draw_tasks);
        assert(nm==int(recenter(mode))*ny*split && nc==int(staggered(mode))*(ny+1)*split);
    }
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
// The first copy belongs to the current RPC. Invalidate it on a
// failed or resumed phase. Poison the entire destination at every
// continuation and compare with independently reduced levels.
static void check_prefix(){
    Bytes left(bytes),right(bytes),local(Bands::storage+256);
    auto retained=local.data()+128;
    auto a=std::make_unique<State>(),b=std::make_unique<State>();
    auto first=std::make_unique<Eighth[]>(2),second=std::make_unique<Eighth[]>(2);
    for(int i=0;i<bytes;i++)left[i]=uint8_t(i*31+i/131);
    for(int slot=0;slot<4;slot++){
        for(int i=0;i<bytes;i++)right[i]=uint8_t((slot+3)*i+i/211+17*slot);
        memset(local.data(),0xa3,local.size());
        Job ref{a.get(),left.data(),right.data(),nullptr,slot,70,2,false};
        Job dst{b.get(),left.data(),right.data(),nullptr,slot,70,2,false};
        Work w{ref,first.get(),1},q{dst,second.get(),1};
        Bands::Prefix prefix{q,retained};
        assert(!prefix.allowed(true));
        assert(prefix.allowed(false)==(H==1080));
        for(int i=0;i<eh;i++)w.prepare_row(i);
        for(int i=eh;i-->0;){
            if(prefix.allowed(false))Bands::Prefix::stage(&prefix,i,0);
            else q.prepare_row(i);
        }
        assert(!memcmp(a->g,b->g,sizeof(a->g)));
        assert(!memcmp(first.get(),second.get(),2*sizeof(Eighth)));
        Bands bands{q,retained,dst,true};
        bands.primed=prefix.allowed(false);
        int untouched=bands.primed?(slot?Bands::plane:0):Bands::storage;
        for(int i=0;i<untouched;i++)assert(retained[i]==0xa3);
        if(bands.primed)assert(!memcmp(retained+Bands::plane,right.data(),Bands::plane));
        for(int i=2*Bands::rows/8;i-->0;)bands.fill(i);
        assert(!memcmp(retained,left.data(),Bands::plane));
        assert(!memcmp(retained+Bands::plane,right.data(),Bands::plane));
        for(int i=0;i<128;i++){
            assert(local[i]==0xa3);
            assert(retained[Bands::storage+i]==0xa3);
        }
        left.swap(right);
    }
}

#if RESIDENT_HEIGHT==1080
// Exercise the advancing window independently of camera and plan
// decisions. Preserve padding, the final scanline and both planes.
static void check_advance(){
    if(H!=1080)return;
    Bytes left(bytes),right(bytes),old(Bands::storage+256),trial(old.size());
    for(int i=0;i<bytes;i++){
        left[i]=uint8_t(i*13+i/107);
        right[i]=uint8_t(i*31+i/117+121);
    }
    for(bool wide:{false,true}){
        Job j{nullptr,left.data(),right.data(),nullptr,1,70,2,false};
        if(wide)assert(j.schedule.set(0xfe7f01ffu,3));
        Work w{j,nullptr,wide?3:1};
        Bands a{w,old.data()+128,j,true},b{w,trial.data()+128,j,true};
        assert(a.extended()==wide && b.extended()==wide);
        for(int step=160;step<=448;step+=32)for(int i=step;i<H;i+=step){
            a.first=b.first=i;
            a.retained=b.retained=Bands::rows-step;
            memset(old.data(),0xa7,old.size());
            for(int side=0;side<2;side++)for(int y=0;y<Bands::rows;y++){
                auto src=(side?j.b:j.a)+low(H-1,i-step+y)*pitch;
                memcpy(a.local+side*Bands::plane+y*pitch,src,pitch);
            }
            trial=old;b.local=trial.data()+128;
            for(int k=0;k<2*Bands::columns;k++)a.move(k);
            for(int k=0;k<2*Bands::rows/8;k++)a.fill(k);
            const int n=2*step/8;
            for(int k=0;k<n;k++){
                int task=k&1?n-1-k/2:k/2;
                Bands::advance(&b,task,0);
            }
            assert(old==trial);
        }
    }
}
#endif
int main(){
    check_prefix();
#if RESIDENT_HEIGHT==1080
    check_advance();
#endif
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
            check_window(70,n,2,scroll);
            check_window(70,n,3,scroll);
            check_window(70,n,2,scroll,n==1?0x0000010bu:n==2?0x00040105u:0xfe7f01ffu);
            check_window(70,n,3,scroll,n==1?0x0000010bu:n==2?0x00040105u:0xfe7f01ffu);
            check_window(30,n,1,scroll);
            check_window(29,n,2,scroll);
            for(int mode=33;mode<=latest_mode;mode++)check_window(mode,n,(n+mode)%3,scroll);
        }
    }
    printf("%dx%d banded refinement, votes, edge replication, arbitrary slots and rollback passed\n",W,H);
}
