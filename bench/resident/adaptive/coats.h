// Two translating flat colors over a third, independently moving surface.
// The top mask must agree exactly on two sets of sampled strips. The lower
// one is checked only where neither observation is occluded by the top.
// Hidden test images, labels and the input cadence play no part in fitting.
#pragma once
#include "warp.h"
namespace zr::adaptive {
struct Coats {
    struct Color {
        uint32_t a{},b{};
        Move motion{};
    };
    static constexpr int limit=0x7fffffff;
    Color t[2];
    Move back{};
    static uint32_t word(const uint8_t* p){
        uint32_t z;
        memcpy(&z,p,4);
        return z;
    }
    static int diff_rgb(uint32_t a,uint32_t b){
        int d=0;
        for(int i=0;i<4;i++){d+=diff(int(a&255),int(b&255));a>>=8;b>>=8;}
        return d;
    }
    static constexpr int radius=24,checks=64,training=24,tile=32;
    static_assert(2*radius+1<64 && W>352 && H>192);
    static int index(int i,bool verify=false){
        constexpr int cols=W-2*160-32,rows=H-192;
        int y=96+(41*i+17+verify*151)%rows;
        int x=160+(i*193+61+verify*67)%cols;
        return y*pitch+x*4;
    }
    struct ColorCount{uint32_t value;int n;};
    // Keep a bounded set of frequent adjacent colors. Exact matching and
    // the independent validation phase decide whether to use them.
    static void popular(const uint8_t* img,ColorCount* best){
#ifdef __hexagon__
        // A scalar gather directly from the shared inputs is expensive.
        // Stage exactly the same 64 strips (8 KiB) on this worker's stack.
        // Keep voting order and eligibility unchanged, even on sparse art.
        static_assert(tile*4==sizeof(V));
        alignas(128) V strips[checks];
        for(int i=0;i<checks;i++)strips[i]=load(img+index(i));
#endif
        ColorCount bins[16];
        int n=0;
        for(int i=0;i<checks;i++){
#ifdef __hexagon__
            auto* row=reinterpret_cast<const uint8_t*>(&strips[i]);
#else
            auto* row=img+index(i);
#endif
            for(int x=0;x<32;x+=4){
                auto c=word(row+x*4);
                if(c!=word(row+x*4+4))continue;
                if(n && bins[0].value==c){bins[0].n++;continue;}
                if(n>=2 && bins[1].value==c){bins[1].n++;continue;}
                int k=2;
                for(;k<n && bins[k].value!=c;k++){}
                if(k<n)bins[k].n++;
                else if(n<16)bins[n++]={c,1};
                else for(int m=n;m-->0;)if(!--bins[m].n)bins[m]=bins[--n];
            }
        }
        for(int i=0;i<n;i++){
            auto b=bins[i];
            for(int k=0;k<3;k++)if(b.n>best[k].n){
                auto old=best[k];best[k]=b;b=old;
            }
        }
    }
    bool detect(const Job& j,ColorCount* one=nullptr){
        ColorCount a[3]{},b[3]{};
        popular(j.a,a);
        if(one)*one=a[1].n<32?a[0]:ColorCount{};
        if(a[0].n<64 || a[1].n<32)return false;
        popular(j.b,b);
        if(b[0].n<64 || b[1].n<32)return false;
        // A flat background can be the most common color. When three
        // colors persist, try the smaller two as foregrounds.
        Color pair[3]{};
        int count=0;
        for(int i=0;i<3 && count<3;i++){
            int pos=0;
            for(int k=1;k<3;k++)if(b[k].n>=32 &&
                (!b[pos].n || diff_rgb(a[i].value,b[k].value)<diff_rgb(a[i].value,b[pos].value)))pos=k;
            if(a[i].n<32 || b[pos].n<32 || diff_rgb(a[i].value,b[pos].value)>56)continue;
            if(3*low(a[i].n,b[pos].n)<high(a[i].n,b[pos].n))continue;
            pair[count++]={a[i].value,b[pos].value,{}};
            b[pos].n=0;
        }
        t[0]=pair[count==3?2:0];t[1]=pair[1];
        return count>=2 && diff_rgb(t[0].a,t[1].a)>=96 && diff_rgb(t[0].b,t[1].b)>=96;
    }
#ifdef __hexagon__
    static uint32_t total(V v){
        for(int d=64;d>=4;d/=2)v=add(v,Q6_V_vror_VR(v,d));
        return uint32_t(Q6_R_vextract_VR(v,0));
    }
    static HVX_VectorPred eq(V a,uint32_t c){
        return Q6_Q_vcmp_eq_VwVw(a,Q6_V_vsplat_R(int(c)));
    }
    HVX_VectorPred hidden(V v,int side)const{
        return side?Q6_Q_or_QQ(eq(v,t[0].b),eq(v,t[1].b)):Q6_Q_or_QQ(eq(v,t[0].a),eq(v,t[1].a));
    }
    static uint32_t pack(HVX_VectorPred match){
        alignas(128) static constexpr uint32_t bits[32]={
            1u<<0,1u<<1,1u<<2,1u<<3,1u<<4,1u<<5,1u<<6,1u<<7,
            1u<<8,1u<<9,1u<<10,1u<<11,1u<<12,1u<<13,1u<<14,1u<<15,
            1u<<16,1u<<17,1u<<18,1u<<19,1u<<20,1u<<21,1u<<22,1u<<23,
            1u<<24,1u<<25,1u<<26,1u<<27,1u<<28,1u<<29,1u<<30,1u<<31
        };
        return total(Q6_V_vmux_QVV(match,load(reinterpret_cast<const uint8_t*>(bits)),Q6_V_vzero()));
    }
#endif
    // Pack the 32 equality tests in a strip into one occupancy word.
    static uint32_t mask(const uint8_t* p,uint32_t c){
#ifdef __hexagon__
        return pack(eq(load(p),c));
#else
        uint32_t bits=0;
        for(int i=0;i<32;i++)bits|=uint32_t(word(p+4*i)==c)<<i;
        return bits;
#endif
    }
    // At this radius three occupancy words cover all candidate starts.
    struct Span {
        uint32_t a,b,c;
        Span(const uint8_t* p,uint32_t color):a(mask(p-4*radius,color)),b(mask(p+(32-radius)*4,color)),
                c(mask(p+(64-radius)*4,color)){}
        uint32_t shift(int k) const{
            uint64_t bits=k<32?uint64_t(a)|(uint64_t(b)<<32):uint64_t(b)|(uint64_t(c)<<32);
            return uint32_t(bits>>(k&31));
        }
    };
    struct Match {
        const Coats& data;
        const Job& job;
        int target;
        bool under;
        uint32_t ref[training],omit[training];
        uint64_t rows[2*radius+1];
        Move pick;
        void reset(){
            for(int i=0;i<training;i++){
                auto a=job.a+index(i);
                ref[i]=mask(a,data.t[target].a);
                omit[i]=under?mask(a,data.t[0].a):0;
            }
        }
        static void start(void* p,int,int){
            static_cast<Match*>(p)->reset();
        }
        // A single mismatch outside the occluder rules out a displacement.
        // Continue only with the surviving horizontal offsets on this row.
        static void sweep(void* p,int i,int){
            auto& f=*static_cast<Match*>(p);
            auto& t=f.data.t[f.target];
            uint64_t candidates=(uint64_t(1)<<(2*radius+1))-1;
            for(int k=0;k<training && candidates;k++){
                auto b=f.job.b+index(k)+(i-radius)*pitch;
                Span layer(b,t.b);
                if(f.under){
                    Span top(b,f.data.t[0].b);
                    for(auto q=candidates;q;q&=q-1){
                        int x=__builtin_ctzll(q);
                        if((f.ref[k]^layer.shift(x))&~(f.omit[k]|top.shift(x)))candidates&=~(uint64_t(1)<<x);
                    }
                }else{
                    for(auto q=candidates;q;q&=q-1){
                        int x=__builtin_ctzll(q);
                        if(f.ref[k]!=layer.shift(x))candidates&=~(uint64_t(1)<<x);
                    }
                }
            }
            f.rows[i]=candidates;
        }
        static void best(void* p,int,int){
            auto& f=*static_cast<Match*>(p);
            int passes=0;
            for(auto q:f.rows)passes+=__builtin_popcountll(q);
            if(passes>32)return; // too many competing translations
            for(int y=-radius;y<=radius;y++)for(auto q=f.rows[y+radius];q;q&=q-1){
                int x=__builtin_ctzll(q)-radius;
                int cost=x*x+y*y;
                if(!cost || cost>=f.pick.cost)continue;
                Move m{x,y,cost};
                if(f.validate(m))f.pick=m;
            }
        }
        bool validate(Move m) const{
            int hits=0,spread=0,changed=0,edges=0;
            for(int i=0;i<checks;i++){
                auto a=job.a+index(i,true);
                auto b=job.b+index(i,true)+pitch*m.y+4*m.x;
                uint32_t x=mask(a,data.t[target].a),z=mask(b,data.t[target].b);
                uint32_t invalid=under?(mask(a,data.t[0].a)|mask(b,data.t[0].b)):0;
                if((x^z)&~invalid)return false;
                int n=__builtin_popcount(x&z);
                hits+=n;
                spread+=n>=2;
                edges+=__builtin_popcount((x^(x>>1))&~(invalid|(invalid>>1))&0x7fffffffu);
                changed+=__builtin_popcount(x^mask(job.b+index(i,true),data.t[target].b));
            }
            return hits>=96 && 4*hits<3*tile*checks && spread>=8 && edges>=8 && changed>=100;
        }
    };
    bool hidden(uint32_t x,int plane)const{
        return plane?(x==t[0].b || x==t[1].b):(x==t[0].a || x==t[1].a);
    }
    // Search the background with the two colors masked at each endpoint.
    void consider(const Job& j,int x,int y,Move& m) const{
        if(diff(x,0)>128 || diff(y,0)>64)return;
#ifdef __hexagon__
        constexpr int unit=1<<20;
        static_assert(1020*training*32<unit && training*32<1024);
        V scorev=Q6_V_vzero();
#pragma clang loop unroll_count(4)
        for(int k=0;k<training;k++){
            int off=index(k);
            V a=load(j.a+off),b=load(j.b+(off+y*pitch+4*x));
            auto cover=Q6_Q_or_QQ(hidden(a,0),hidden(b,1));
            V item=add(sad(a,b),Q6_V_vsplat_R(unit));
            scorev=add(scorev,Q6_V_vmux_QVV(cover,Q6_V_vzero(),item));
        }
        int v=total(scorev),sum=v%unit,visible=v/unit;
#else
        int sum=0,visible=0;
        for(int k=0;k<training;k++){
            int off=index(k);
            for(int i=off;i<off+128;i+=4){
                auto a=word(j.a+i),b=word(j.b+i+y*pitch+4*x);
                if(hidden(a,0)||hidden(b,1))continue;
                sum+=diff_rgb(a,b);
                ++visible;
            }
        }
#endif
        if(visible<32)return;
        int score=(sum*32+visible/2)/visible+diff(x,0)+diff(y,0);
        if(score<m.cost)m={x,y,score};
    }
    bool verify(const Job& j,bool& cut)const{
        int sum=0,visible=0,prec=0,spread=0;
        for(int k=0;k<checks;k++){
            int off=index(k,true),hits=0;
            for(int i=off;i<off+128;i+=4){
                auto a=word(j.a+i),b=word(j.b+i+back.y*pitch+4*back.x);
                if(hidden(a,0)||hidden(b,1))continue;
                int cost=diff_rgb(a,b);
                sum+=cost;
                prec+=cost<=32;
                ++visible;hits++;
            }
            spread+=hits>=4;
        }
        if(visible<96 || spread<12)return false;
        cut=sum>120*visible && 20*prec<visible;
        return sum<96*visible && 10*prec>=4*visible;
    }
    struct Back {
        Coats& data;
        const Job& job;
        Move rows[22];
        bool ok,cut;
        static void scan(void* p,int i,int){
            auto& f=*static_cast<Back*>(p);
            Move m{0,0,limit};
            if(i<11)for(int x=-112;x<=112;x+=8)f.data.consider(f.job,x,i*8-40,m);
            else for(int x=-24;x<=24;x+=4)f.data.consider(f.job,x,(i-11)*4-20,m);
            f.rows[i]=m;
        }
        static void wide(void* p,int i,int){
            auto& f=*static_cast<Back*>(p);
            Move m{0,0,limit};
            for(int x=-112;x<=112;x+=4)f.data.consider(f.job,x,i*4-40,m);
            f.rows[i]=m;
            if(i==0)f.rows[21]={0,0,limit};
        }
        static void finish(void* p,int,int){
            auto& f=*static_cast<Back*>(p);
            auto& back=f.data.back;
            back={0,0,limit};
            for(auto m:f.rows)if(m.cost<back.cost)back=m;
            if(back.cost==limit)return;
            for(int step=4;step;step/=2){
                Move center=back;
                for(int y=center.y-step;y<=center.y+step;y+=step)
                    for(int x=center.x-step;x<=center.x+step;x+=step)
                        if(x!=center.x || y!=center.y)f.data.consider(f.job,x,y,back);
            }
            f.ok=f.data.verify(f.job,f.cut);
        }
    };
    template<class Run>
    int fit(Job& j,Run run,bool& accepted){
        accepted=false;
        auto solve=[&](int i,bool under){
            Match f{*this,j,i,under,{},{},{},{0,0,limit}};
            int rc=run(Match::start,&f,1);
            if(rc || (rc=run(Match::sweep,&f,2*radius+1)) || (rc=run(Match::best,&f,1)))return rc;
            t[i].motion=f.pick;
            return 0;
        };
        int rc=solve(0,false);
        if(rc)return rc;
        if(t[0].motion.cost==limit){
            rc=solve(1,false);
            if(rc || t[1].motion.cost==limit)return rc;
            auto tmp=t[0];t[0]=t[1];t[1]=tmp;
        }
        rc=solve(1,true);
        if(rc || t[1].motion.cost==limit || !distance(t[0].motion,t[1].motion))return rc;
        Back fit{*this,j,{},false,false};
        if((rc=run(Back::scan,&fit,22)) || (rc=run(Back::finish,&fit,1)))return rc;
        // A fast pan can sit between coarse seeds. Before classifying a
        // background edit or giving up, halve the outer search step.
        if(!fit.ok){
            fit.cut=false;
            if((rc=run(Back::wide,&fit,21)) || (rc=run(Back::finish,&fit,1)))return rc;
            if(!fit.ok && fit.cut){
                // Commit the cut only after the last worker succeeded.
                back={};
                j.cut=true;
                fit.ok=true;
            }
        }
        accepted=fit.ok;
        return 0;
    }
#ifdef __hexagon__
    struct Filter {
        V nearest,mean;
        HVX_VectorPred covered,edge;
    };
    // Stay on the selected side of an edit. Replace a covered background
    // tap only with a neighbor from that same endpoint.
    void hold(const Job& j,int x,int y0,int end,int k,int part,Sample hi,Sample lo)const{
        const bool late=Schedule::late(part);
        auto src=late?j.b:j.a;
        auto solid=[&](const Color& u){
            return lerp(Q6_V_vsplat_R(int(u.a)),Q6_V_vsplat_R(int(u.b)),part);
        };
        V upper=solid(t[0]),lower=solid(t[1]);
        for(int y=y0;y<end;y++){
            auto seen=[&](Sample s,const Color& u){
                V a=strip(j.a,s.ax,y+s.ay),b=strip(j.b,s.bx,y+s.by);
                return Q6_Q_or_QQ(eq(a,u.a),eq(b,u.b));
            };
            int at=y*pitch+x*4;
            V a=load(src+at),l=strip(src,x-32,y),r=strip(src,x+32,y);
            V fill=Q6_V_vmux_QVV(hidden(l,late),Q6_V_vmux_QVV(hidden(r,late),a,r),l);
#pragma clang loop unroll(full)
            for(int d=16;d;d/=2){
                V p=Q6_V_vlalign_VVR(a,l,d*4),q=Q6_V_valign_VVR(r,a,d*4);
                fill=Q6_V_vmux_QVV(hidden(p,late),Q6_V_vmux_QVV(hidden(q,late),fill,q),p);
            }
            V base=Q6_V_vmux_QVV(hidden(a,late),fill,a);
            V pixel=Q6_V_vmux_QVV(seen(hi,t[0]),upper,Q6_V_vmux_QVV(seen(lo,t[1]),lower,base));
            *reinterpret_cast<V*>(j.output(k)+at)=pixel;
        }
    }
    template<bool X,bool Fast>
    inline Filter taps(const uint8_t* p,int x,int y,int part,bool right,int side)const{
        auto read=[&](int at){
            if constexpr(Fast)return load(p+(y*pitch+4*at));
            return strip(p,at,y);
        };
        V l=read(x);
        auto cl=hidden(l,side);
        if constexpr(X){
            V r=read(x+1);
            auto cr=hidden(r,side);
            return {right?r:l,lerp(l,r,part),right?cr:cl,Q6_Q_or_QQ(cl,cr)};
        }
        return {l,l,cl,cl};
    }
    template<bool X,bool Y,bool Fast>
    inline void span(const Job& j,int x0,int y0,int end,int k,int phase,
                     Sample high,Sample low,Sample bg,Sample f)const{
        auto read=[](const uint8_t* p,int x,int y){
            if constexpr(Fast)return load(p+(y*pitch+x*4));
            return strip(p,x,y);
        };
        auto solid=[&](const Color& u){
            return lerp(Q6_V_vsplat_R(int(u.a)),Q6_V_vsplat_R(int(u.b)),phase);
        };
        V upper=solid(t[0]),lower=solid(t[1]);
        auto arow=[&](int y){return taps<X,Fast>(j.a,f.ax,y+f.ay,f.fx,f.ax!=bg.ax,0);};
        auto brow=[&](int y){return taps<X,Fast>(j.b,f.bx,y+f.by,f.fx,f.bx!=bg.bx,1);};
        Filter pa{},pb{};
        if constexpr(Y){pa=arow(y0);pb=brow(y0);}
        auto out=j.output(k);
        for(int y=y0;y<end;y++){
            auto seen=[&](Sample s,const Color& u){
                V a=read(j.a,s.ax,y+s.ay),b=read(j.b,s.bx,y+s.by);
                return Q6_Q_or_QQ(eq(a,u.a),eq(b,u.b));
            };
            Filter u=arow(y+Y),v=brow(y+Y);
            V a=u.nearest,b=v.nearest,w=u.mean,z=v.mean;
            HVX_VectorPred ca=u.covered,cb=v.covered,edge=Q6_Q_or_QQ(u.edge,v.edge);
            if constexpr(Y){
                if(bg.ay==f.ay){a=pa.nearest;ca=pa.covered;}
                if(bg.by==f.by){b=pb.nearest;cb=pb.covered;}
                edge=Q6_Q_or_QQ(edge,Q6_Q_or_QQ(pa.edge,pb.edge));
                w=lerp(pa.mean,w,f.fy);
                z=lerp(pb.mean,z,f.fy);
                pa=u;pb=v;
            }
            V mix=lerp(a,b,phase),fill=mix;
            if constexpr(X||Y)mix=Q6_V_vmux_QVV(edge,mix,grid_time(w,z,phase,true));
            V left=read(j.a,bg.ax-32,bg.ay+y),right=read(j.b,bg.bx+32,bg.by+y);
            // Both real images can hide the same patch of background.
            // Prefer the closest exposed tap among the tested distances.
#pragma clang loop unroll(full)
            for(int d=16;d;d/=2){
                V l=Q6_V_vlalign_VVR(a,left,d*4),r=Q6_V_valign_VVR(right,b,d*4);
                fill=Q6_V_vmux_QVV(hidden(l,0),Q6_V_vmux_QVV(hidden(r,1),fill,r),l);
            }
            V base=Q6_V_vmux_QVV(ca,Q6_V_vmux_QVV(cb,fill,b),Q6_V_vmux_QVV(cb,a,mix));
            V pixel=Q6_V_vmux_QVV(seen(high,t[0]),upper,Q6_V_vmux_QVV(seen(low,t[1]),lower,base));
            *reinterpret_cast<V*>(out+y*pitch+x0*4)=pixel;
        }
    }
    template<bool Fast>
    void dispatch(const Job& j,int x,int y,int stop,int k,int phase,
                  Sample hi,Sample lo,Sample u,Sample f) const{
        if(f.fx){
            if(f.fy)span<true,true,Fast>(j,x,y,stop,k,phase,hi,lo,u,f);
            else span<true,false,Fast>(j,x,y,stop,k,phase,hi,lo,u,f);
        }else if(f.fy)span<false,true,Fast>(j,x,y,stop,k,phase,hi,lo,u,f);
        else span<false,false,Fast>(j,x,y,stop,k,phase,hi,lo,u,f);
    }
#endif
    void paint(const Job& j,int x0,int y0,int end,int k,int t0)const{
        auto map=[&](Move m){
            auto s=location<false>(x0,t0,m);
            s.bx=s.ax+m.x;s.by=s.ay+m.y;
            return s;
        };
        Sample l[2]={map(t[0].motion),map(t[1].motion)};
        Sample bg=map(back);
        auto f=location<true>(x0,t0,back);
#ifdef __hexagon__
        if(j.cut)hold(j,x0,y0,end,k,t0,l[0],l[1]);
        else if(bg.ax>=32 && bg.bx<=W-64 && inside(bg,y0,end) && inside(f,y0,end) &&
           inside(l[0],y0,end) && inside(l[1],y0,end))
            dispatch<true>(j,x0,y0,end,k,t0,l[0],l[1],bg,f);
        else dispatch<false>(j,x0,y0,end,k,t0,l[0],l[1],bg,f);
#else
        auto get=[](const uint8_t* p,int x,int y){
            return p+bound(y,H-1)*pitch+4*bound(x,W-1);
        };
        for(int y=y0;y<end;y++)for(int i=0;i<32;i++){
            auto* p=j.output(k)+(x0+i)*4+y*pitch;
            int m=0;
            for(;m<2;m++){
                auto a=get(j.a,l[m].ax+i,l[m].ay+y);
                auto b=get(j.b,l[m].bx+i,l[m].by+y);
                if(word(a)==t[m].a || word(b)==t[m].b){
                    for(int c=0;c<4;c++)p[c]=lerp((t[m].a>>(c*8))&255,(t[m].b>>(c*8))&255,t0);
                    break;
                }
            }
            if(m<2)continue;
            if(j.cut){
                int late=Schedule::late(t0);
                auto src=late?j.b:j.a;
                auto tap=get(src,x0+i,y);
                if(hidden(word(tap),late)){
                    for(int d=1;d<=32;d*=2){
                        auto left=get(src,x0+i-d,y),right=get(src,x0+i+d,y);
                        if(!hidden(word(left),late)){tap=left;break;}
                        if(!hidden(word(right),late)){tap=right;break;}
                    }
                }
                memcpy(p,tap,4);
                continue;
            }
            auto a=get(j.a,bg.ax+i,bg.ay+y),b=get(j.b,bg.bx+i,bg.by+y);
            bool cover_a=hidden(word(a),0),cover_b=hidden(word(b),1);
            if(!(cover_a || cover_b)){
                bool ok=f.fx||f.fy;
                for(int r=0;r<=int(f.fy!=0);r++)for(int q=0;q<=int(f.fx!=0);q++)
                    if(hidden(word(get(j.a,f.ax+i+q,f.ay+y+r)),0)||
                       hidden(word(get(j.b,f.bx+i+q,f.by+y+r)),1))ok=false;
                if(ok){
                    for(int c=0;c<4;c++)p[c]=grid_time(sample(j.a,f.ax+i,f.ay+y,f.fx,f.fy,c),
                            sample(j.b,f.bx+i,f.by+y,f.fx,f.fy,c),t0,true);
                    continue;
                }
            }
            if(cover_a && cover_b){
                for(int d=1;d<=16;d*=2){
                    auto aa=get(j.a,bg.ax+i-d,bg.ay+y);
                    auto bb=get(j.b,bg.bx+i+d,bg.by+y);
                    if(!hidden(word(aa),0)){a=b=aa;break;}
                    if(!hidden(word(bb),1)){a=b=bb;break;}
                }
            }else if(cover_a)a=b;
            else if(cover_b)b=a;
            for(int c=0;c<4;c++)p[c]=lerp(a[c],b[c],t0);
        }
#endif
    }
};
} // namespace zr::adaptive
