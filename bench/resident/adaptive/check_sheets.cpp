// Fitted surfaces have one displacement per source. Exercise their
// maximal projected reach, mixed signs, fractional taps and odd slots.
#ifdef NDEBUG
#error Run with assertions enabled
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
using Task=void(*)(void*,int,int);

static void windows(){
    Bytes a(bytes),b(bytes),scratch(Bands::storage);
    uint32_t r=12;
    for(auto v:{&a,&b})for(auto& c:*v){
        r=1664525*r+1013904223;
        c=uint8_t(r>>24);
    }
    Batch f,p;
    for(auto z:{&f,&p})for(auto& v:*z)v.resize(bytes);
    Job src{nullptr,a.data(),b.data(),f[0].data(),0,43,2,false};
    src.later[0]=f[2].data();src.later[1]=f[1].data();
    Job dst=src;
    dst.dest=p[0].data();
    dst.later[0]=p[2].data();dst.later[1]=p[1].data();
    for(int sign:{-1,1})for(int n:{1,2,3}){
        for(bool fractional:{false,true}){
            for(auto& z:f)memset(z.data(),0x67,bytes);
            for(auto& z:p)memset(z.data(),0x67,bytes);
            Work full{src,nullptr,n},part{dst,nullptr,n};
            int x=128-int(fractional),y=64-int(fractional);
            part.sheets=full.sheets={{20*sign,-20*sign,0},{-x*sign,y*sign,0},true};
            for(int i=0;i<draw_tasks;i++)full.render(i);
            for(bool scroll:{true,false}){
                std::fill(scratch.begin(),scratch.end(),0x18);
                Bands w{part,scratch.data(),dst,scroll};
                int code=w.execute([](Bands::Stage s,Task task,void* arg,int count){
                    if(s==Bands::Draw)return 18;
                    for(int k=0;k<count;k++)task(arg,k,0);
                    return 0;
                });
                assert(code==18 && dst.a==src.a && dst.b==src.b && !dst.first_row);
                assert(dst.dest==p[0].data() && dst.later[0]==p[2].data());
                for(auto& z:p)memset(z.data(),0x67,bytes);
                int calls=0;
                code=w.execute([&](Bands::Stage s,Task task,void* arg,int count){
                    assert(count>0 && (s==Bands::Copy || s==Bands::Shift || s==Bands::Draw));
                    if(s==Bands::Draw)calls+=count;
                    while(count--)task(arg,count,0);
                    return 0;
                });
                assert(!code && calls==draw_tasks && !dst.first_row);
                assert(dst.a==src.a && dst.b==src.b && dst.dest==p[0].data() && f==p);
            }
        }
    }
}


// A moving texture, a surface that can be seen behind it and a real
// change of background. Keep foreground and background colors disjoint.
static void pattern(Bytes& data,int t,int pan,bool cut=false,bool veil=false){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        int u=x+80-3*t,v=y+80+2*t;
        int i=y*pitch+4*x;
        int dx=u%57-29,dy=v%43-22;
        bool front=dx*dx+dy*dy<19*19;
        unsigned h=unsigned(x+128-t*pan)+unsigned(y+113)*65537u;
        h=(h^(h>>16))*0x7feb352du;
        h=(h^(h>>15))*0x846ca68bu;
        for(int c=0;c<3;c++){
            int back=((h>>(8*c))&63)+(cut?57:0);
            int ink=178+(u*9+v*7+(u/3^v/2)*17+c)%73;
            data[i+c]=uint8_t(front?(veil?(ink+back)/2:ink):back);
        }
        data[i+3]=255;
    }
}
static void ambiguous(){
    Move first{-16,-13,350000},shorter{8,15,380000},integral{8,16,383000};
    assert(Sheets::prefer(shorter,first,first,4));
    assert(Sheets::prefer(integral,shorter,first,4));
    assert(!Sheets::prefer(shorter,integral,first,4));
    assert(!Sheets::prefer({12,20,350000},integral,first,4));
    assert(!Sheets::prefer({8,12,450000},integral,first,4));
    assert(!Sheets::prefer({4,8,350000},integral,integral,4));
}
static void fitting(){
    Bytes a(bytes),b(bytes),out(3*bytes),truth(bytes);
    auto s=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Job j{s.get(),a.data(),b.data(),out.data(),0,43,2,false};
    Work w{j,levels.get(),3};
    auto setup=[&](){
        for(int i=0;i<eh;i++)w.prepare_row(i);
        w.prepared();
        if(w.kind==Pair::Maybe)for(int i=0;i<eh;i++)w.compare(i);
        w.checked();
        if(w.moving())for(int i=0;i<ny;i++)w.search_row(i);
        w.searched();
    };
    for(int pan:{0,-2}){
        pattern(a,0,pan);
        pattern(b,4,pan);
        setup();
        w.separate_serial();
        assert(w.sheets.active && !j.cut && !w.needs_plans());
        assert(w.sheets.front.x==12 && w.sheets.front.y==-8);
        assert(w.sheets.back.x==4*pan && w.sheets.back.y==0);
        for(int i=draw_tasks;i-->0;)w.render(i);
        // Test unambiguous pixels only. Disocclusions without a known
        // source cannot be checked against the hidden original.
        for(int k=0;k<3;k++){
            pattern(truth,k+1,pan);
            for(int y=10;y<H-10;y+=3)for(int x=24;x<W-24;x+=3){
                int at=y*pitch+x*4;
                int l=at-4*pan*(k+1),r=at+4*pan*(3-k);
                if(truth[at]>=178 || a[l]<64 || b[r]<64)
                    assert(!memcmp(j.output(k)+at,truth.data()+at,4));
            }
        }
    }
    j.mode=42;
    setup();
    w.separate_serial();
    assert(w.moving() && !w.sheets.active);
    j.mode=43;
    // Fail each synchronous worker barrier. No subsequent work is run
    // after an error. A fresh preparation clears all prior candidates.
    for(int fail=0;fail<5;fail++){
        setup();
        int pass=0;
        int rc=w.separate([&](Task fn,void* ctx,int n){
            if(pass++==fail)return 7;
            for(int i=0;i<n;i++)fn(ctx,i,1);
            return 0;
        });
        assert(rc==7 && pass==fail+1 && !w.sheets.active && !j.cut);
    }
    pattern(b,4,-2,true);
    setup();
    w.separate_serial();
    assert(w.sheets.active && j.cut);
    for(int i=0;i<draw_tasks;i++)w.render(i);
    for(int k=0;k<3;k++)assert(!memcmp(j.output(k),k<2?j.a:j.b,bytes));
    // A foreground match may persist while the background changes. For
    // every phase a color must come from the held endpoint. A fresh
    // projection of the moving ink must reproduce that ink exactly.
    j.mode=44;
    for(int n:{1,2,3}){
        w.count=n;
        pattern(b,n+1,-2,true);
        setup();
        w.separate_serial();
        assert(w.sheets.active && j.cut);
        assert(w.sheets.front.x==3*(n+1) && w.sheets.front.y==-2*(n+1));
        for(int i=0;i<draw_tasks;i++)w.render(i);
        for(int k=0;k<n;k++){
            bool early=2*(k+1)<=n+1;
            const uint8_t* held=early?j.a:j.b;
            int shift=early?-k-1:n-k;
            pattern(truth,k+1,-2,!early);
            int foreground=0,background=0,exposed=0;
            for(int y=0;y<H;y++)for(int x=0;x<W;x++){
                int at=y*pitch+4*x;
                auto pixel=j.output(k)+at;
                auto sample=held+pitch*bound(y-2*shift,H-1)+4*bound(x+3*shift,W-1);
                assert(!memcmp(pixel,held+at,4) || !memcmp(pixel,sample,4));
                if(x<16 || x>=W-16 || y<16 || y>=H-16)continue;
                if(truth[at]>=178){
                    assert(!memcmp(pixel,truth.data()+at,4));
                    foreground++;
                }else if(held[at]>=178){
                    assert(!memcmp(pixel,sample,4));
                    exposed++;
                }else{
                    assert(!memcmp(pixel,held+at,4));
                    background++;
                }
            }
            assert(foreground && background && exposed);
        }
    }
    w.count=3;
    pattern(a,0,-2,false,true);
    pattern(b,4,-2,false,true);
    setup();
    w.separate_serial();
    assert(w.moving() && !w.sheets.active && !j.cut);
    memcpy(b.data(),a.data(),bytes);
    setup();
    assert(!w.separate([](Task,void*,int){return -1;}));
    assert(!w.moving() && !w.sheets.active && !j.cut);
}

// Two moving, flat-colored layers over a third, textured plane. Deliberately
// change the brightness of both colors. Check only observable ground truth.
static void composite(Bytes& image,int t,int pan,bool translucent=false){
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        int ax=(x+61+2*t-13)%61-30,ay=(y+67-4*t-7)%67-33;
        int bx=x+71-3*t,by=y+t;
        bool upper=ax*ax+ay*ay<=225;
        bool lower=(bx+by/59*15)%71<33 && by%59<49;
        unsigned seed=unsigned(x+128-pan*t)+unsigned(y+141)*8191u;
        seed=(seed^(seed>>16))*0x7feb352du;
        seed=(seed^(seed>>15))*0x846ca68bu;
        auto p=image.data()+y*pitch+4*x;
        for(int c=0;c<3;c++){
            int v=80+((seed>>(c*8))&63);
            int color=upper?246-6*c-2*t:20+7*c+2*t;
            p[c]=uint8_t(upper||lower?(translucent?(color+v)/2:color):v);
        }
        p[3]=255;
    }
}
static void layered(){
    Bytes a(bytes),b(bytes),out(3*bytes),truth(bytes),band(3*bytes),scratch(Bands::storage);
    auto s=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    Job j{s.get(),a.data(),b.data(),out.data(),0,47,2,false};
    Work w{j,levels.get(),3};
    auto setup=[&](){
        for(int i=0;i<eh;i++)w.prepare_row(i);
        w.prepared();
        w.checked();
        assert(w.moving());
        for(int i=0;i<ny;i++)w.search_row(i);
        w.searched();
    };
    for(int pan:{0,-4})for(int count:{1,2,3}){
        int n=count+1;
        w.count=count;
        composite(a,0,pan);composite(b,n,pan);
        setup();
        w.separate_serial();
        assert(w.sheets.active && w.sheets.solid && !j.cut && !w.needs_plans());
        const auto& planes=w.sheets.detail;
        assert(!distance(planes.t[0].motion,{-2*n,4*n,0}));
        assert(!distance(planes.t[1].motion,{3*n,-n,0}));
        assert(!distance(planes.back,{pan*n,0,0}));
        for(int i=draw_tasks;i-->0;)w.render(i);
        for(int k=0;k<count;k++){
            int phase=k+1,remain=n-phase;
            composite(truth,phase,pan);
            int checked[3]={};
            for(int y=24;y<H-24;y+=3)for(int x=32;x<W-32;x+=3){
                int p=y*pitch+x*4;
                int left=p-4*phase*pan,right=p+4*remain*pan;
                int layer=truth[p]>200?0:truth[p]<80?1:2;
                if(layer==1 && a[p-phase*(12-pitch)]>200 && b[p+remain*(12-pitch)]>200)continue;
                auto open=[](int v){return v>=80 && v<144;};
                if(layer==2 && !open(a[left]) && !open(b[right]))continue;
                assert(!memcmp(j.output(k)+p,truth.data()+p,4));
                checked[layer]++;
            }
            for(int n:checked)assert(n>100);
        }
        Job dst=j;
        dst.dest=band.data();
        if(count>1)dst.later[0]=band.data()+2*bytes;
        if(count>2)dst.later[1]=band.data()+bytes;
        Work part{dst,nullptr,count};
        part.sheets=w.sheets;
        Bands q{part,scratch.data(),dst,true};
        int result=q.execute([](Bands::Stage,Task task,void* p,int n){
            while(n--)task(p,n,0);
            return 0;
        });
        assert(!result);
        for(int k=0;k<count;k++)assert(!memcmp(j.output(k),dst.output(k),bytes));
    }
    setup();
    int passes=0;
    assert(!w.separate([&](Task task,void* p,int n){
        ++passes;
        while(n--)task(p,n,0);
        return 0;
    }));
    assert(passes>=9 && w.sheets.solid);
    for(int fail=0;fail<passes;fail++){
        setup();
        int k=0;
        int rc=w.separate([&](Task task,void* p,int n){
            if(k++==fail)return 18;
            while(n--)task(p,n,0);
            return 0;
        });
        assert(rc==18 && k==fail+1 && !w.sheets.active && !j.cut);
    }
    // An edit from black is behind both moving layers. Stop each
    // scheduler stage in turn, including the second background sweep.
    composite(a,0,0);
    composite(b,4,0);
    for(int p=0;p<bytes;p+=4)if(a[p]>=80 && a[p]<144)
        a[p]=a[p+1]=a[p+2]=0;
    setup();
    int weak=0;
    assert(!w.separate([&](Task task,void* p,int n){
        ++weak;
        while(n--)task(p,n,0);
        return 0;
    }));
    assert(w.sheets.solid && w.sheets.active && j.cut && weak>=11);
    for(int i=0;i<draw_tasks;i++)w.render(i);
    for(int k=0;k<3;k++){
        composite(truth,k+1,0);
        auto src=k<2?a.data():b.data();
        int count=0;
        for(int y=32;y<H-32;y+=4)for(int x=32;x<W-32;x+=4){
            int at=y*pitch+x*4;
            if(truth[at]<80 || truth[at]>=144)continue;
            if(k<2?src[at]!=0:(src[at]<80 || src[at]>=144))continue;
            assert(!memcmp(j.output(k)+at,src+at,4));
            count++;
        }
        assert(count>100);
    }
    for(int fail=0;fail<weak;fail++){
        setup();
        int seq=0;
        int rc=w.separate([&](Task task,void* p,int n){
            if(seq++==fail)return 12;
            while(n--)task(p,n,0);
            return 0;
        });
        assert(rc==12 && !w.sheets.active && !j.cut);
    }
    composite(a,0,-4);
    composite(b,4,-4,true);
    setup();w.separate_serial();
    assert(!w.sheets.solid);
    std::fill(a.begin(),a.end(),255);
    std::fill(b.begin(),b.end(),255);
    Coats c{};
    assert(!c.detect(j));
}

// An integer number of periods and a shift of the opposite sign can both
// align the interior stripes. Use the moving boundary to disambiguate.
static void coverage(){
    Envelope::Coverage edge{};
    uint32_t pair[2]={0xff34c814u,0xff3448d4u};
    edge.prepare(pair);
    for(int k=0;k<=16;k++){
        // An antialiased step with coverage 0..1 over one pixel.
        assert(edge.apply(20,212,k,0)==20+12*k);
        assert(edge.apply(212,20,k,0)==212-12*k);
        assert(edge.apply(200,72,k,1)==200-8*k);
        assert(edge.apply(52,52,k,2)==52);
        assert(edge.apply(255,255,k,3)==255);
        assert(edge.apply(20,116,k,0)==high(20,116-12*(16-k)));
        assert(edge.apply(116,212,k,0)==low(212,116+12*k));
        assert(edge.apply(116,20,k,0)==high(20,116-12*k));
        assert(edge.apply(212,116,k,0)==low(212,116+12*(16-k)));
        assert(edge.apply(5,212,k,0)==Envelope::blend(5,212,k));
        assert(edge.apply(75,92,k,0)==Envelope::blend(75,92,k));
    }
    edge.prepare(pair);
    assert(edge.apply(116,212,4,0)==164);
}

static void repeating(){
    Bytes a(bytes),b(bytes),out(3*bytes),parts(3*bytes),truth(bytes),local(Bands::storage);
    auto field=std::make_unique<State>();
    auto levels=std::make_unique<Eighth[]>(2);
    auto plans=std::make_unique<Plans>();
    Job j{field.get(),a.data(),b.data(),out.data(),0,48,2,false};
    Work w{j,levels.get(),3,false,plans.get()};
    auto fill=[](Bytes& dst,int d,bool full){
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int u=x-d;
            unsigned z=unsigned(y*W+x+5)*19289;
            bool fg=full || (u>=W/8 && u<W-W/8 && y>64 && y<H-64);
            for(int c=0;c<3;c++)
                dst[y*pitch+x*4+c]=fg?(((u+160)&8)?216:38):uint8_t(70+((z>>(c*7))&63));
            dst[y*pitch+x*4+3]=255;
        }
    };
    auto run=[](Task f,void* p,int n){while(n--)f(p,n,0);return 0;};
    Coats palette;
    for(int mode:{48,49})for(int dir:{-1,1})for(int n:{1,2,3}){
        j.mode=mode;
        fill(a,0,false);
        fill(b,dir*4*(1+n),false);
        assert(palette.detect(j));
        assert(!w.line.find(j,palette,run) && w.line.valid);
        for(int row=4;row<ny-4;row++){
            assert(w.line.shift[row][Envelope::ncol/2]==64*dir*(n+1));
        }
        w.count=n;
        // Compare full-frame and banded work with the same independent
        // strip fit. Read input rows in reverse order within each stage.
        for(int i=0;i<eh;i++)w.prepare_row(i);
        j.cut=false;
        for(int y=0;y<ny;y++)w.search_row(y);
        for(int y=0;y<ny;y++)w.refine(y);
        w.refined();
        assert(!j.cut);
        w.plan_all();
        for(int i=0;i<draw_tasks;i++)w.render(i);
        for(int k=0;k<n;k++){
            fill(truth,dir*4*(k+1),false);
            for(int y=128;y<H-128;y++)
                assert(!memcmp(j.output(k)+y*pitch+W,truth.data()+y*pitch+W,W*2));
        }
        // Verify that skipping fully covered tiles preserves the
        // result of an ordinary draw plus the independently masked pass.
        auto reference=out;
        w.line.valid=false;
        for(int i=draw_tasks;i-->0;)w.render(i);
        w.line.valid=true;
        for(int i=0;i<draw_tasks;i++)w.line.paint<false>(j,n,i);
        assert(!memcmp(reference.data(),out.data(),n*bytes));
        unsigned full=0,partial=0;
        for(int i=0;i<draw_tasks;i++){
            unsigned mask=w.line.paint<true>(j,n,i);
            full+=mask!=0;
            partial+=mask!=(1u<<group)-1;
        }
        assert(full && partial);
        out.swap(reference);
        j.dest=out.data();
        auto copy=std::make_unique<State>(*field);
        auto second=std::make_unique<Plans>();
        Job dst=j;
        dst.s=copy.get();
        dst.dest=parts.data();
        if(n>=2)dst.later[0]=parts.data()+bytes*2;
        if(n>=3)dst.later[1]=parts.data()+bytes;
        Work band{dst,levels.get(),n,false,second.get()};
        band.line=w.line;
        Bands task{band,local.data(),dst,true};
        int rc=task.execute([&](Bands::Stage,Task f,void* p,int n){return run(f,p,n);});
        assert(!rc);
        for(int k=0;k<n;k++)assert(!memcmp(j.output(k),dst.output(k),bytes));
    }
    // Reject a grating without an outline, including a one-period move.
    fill(a,0,true);
    for(int dx:{8,16}){
        fill(b,dx,true);
        assert(palette.detect(j));
        assert(!w.line.find(j,palette,run) && !w.line.valid);
    }
    // A completely flat strip does not have transitions at word edges.
    std::fill(a.begin(),a.end(),100);
    uint32_t pair[2]={0x64646464u,0x48484848u};
    assert(!Envelope::scan(a.data(),pair).valid());

    fill(a,0,false);fill(b,12,false);
    assert(palette.detect(j));
    for(int fail:{0,1}){
        int step=0;
        w.line.valid=true;
        auto cb=[&](Task f,void* p,int n){
            return step++==fail?11:run(f,p,n);
        };
        assert(w.line.find(j,palette,cb)==11 && step==fail+1 && !w.line.valid);
    }
    w.line.valid=true;
    w.prepared();
    assert(!w.line.valid);
}

int main(){
    coverage();
    repeating();
    layered();
    ambiguous();
    fitting();
    windows();
    printf("%dx%d motion separation, occlusion, cuts, windows and rollback passed\n",W,H);
}
