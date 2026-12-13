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

int main(){
    ambiguous();
    fitting();
    windows();
    printf("%dx%d motion separation, occlusion, cuts, windows and rollback passed\n",W,H);
}
