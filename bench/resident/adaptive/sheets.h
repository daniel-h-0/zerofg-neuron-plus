// Detect an opaque, translating screen pattern over a second motion.
// Use only on a strong two-frame fit. The ordinary local field handles
// unconstrained scenes, partial coverage, and weak or ambiguous matches.
#pragma once
#include "warp.h"
#include "coats.h"
#include "foreground.h"

namespace zr::adaptive {
struct Sheets {
    Move front{},back{};
    bool active=false,solid=false,palette=false;
    Coats detail{};
    struct Aperture { int left,right; uint32_t color; } window{};

    // The two fits and their checks use different phases of a strided
    // sampling pattern. Every candidate has a full 32-pixel strip.
    static constexpr int radius=20, samples=64, check=48;
    static constexpr int groups=2*radius+1, background=24;
    static constexpr int bound_cost=0x7fffffff;
    static_assert(W>352 && H>192 && radius+7<=32);
    static_assert(128+radius+1<=160 && 64+radius<=96);
    static constexpr int address(int k,bool test,bool far){
        int mx=far?160:32,my=far?96:32;
        if(!far && !test && k>=32){
            int shift=k-32;
            int y=my+((shift*19+11)%32)*(H-2*my)/32+(H-2*my)/64;
            int x=mx+((shift+1)*479+121)%(W-2*mx-32);
            return y*pitch+4*x;
        }
        int y=my+((k+1)*137+test*43)%(H-2*my);
        int x=mx+((k+1)*157+test*83)%(W-2*mx-32);
        return y*pitch+4*x;
    }
    static int error(const uint8_t* p,const uint8_t* q){
        int d=0;
        for(int i=0;i<4;i++)d+=diff(p[i],q[i]);
        return d;
    }
    static int offset(Move m){return m.y*pitch+m.x*4;}
    static bool eligible(const Job& j){
        int sum=0;
        for(const auto& row:j.s->coarse)for(auto m:row)sum+=m.cost;
        return sum>=384*nx*ny;
    }
#ifdef __hexagon__
    static int total(V v){
        for(int d=64;d>=4;d/=2)v=add(v,Q6_V_vror_VR(v,d));
        return Q6_R_vextract_VR(v,0);
    }
#endif
    // Score eight horizontal shifts at a time on an eight-strip preview.
    // Pack the number of matches above the absolute RGBA residual and
    // the penalty for unequal pixels. Keep two finalists per row.
    static constexpr int preview=8,unit4=1<<19;
    static_assert(32*preview*(1020+256)<unit4);
    static_assert(32*preview*unit4+unit4<bound_cost);
    template<int N,bool Pack>
    static inline Partial score(const Job& j,int d){
#ifdef __hexagon__
        V cost=Q6_V_vzero(),miss=Q6_V_vsplat_R(256),hit=Q6_V_vsplat_R(unit4);
#pragma clang loop unroll_count(4)
        for(int k=0;k<N;k++){
            int i=address(k,false,false);
            V a=load(j.a+i),b=load(j.b+(i+d));
            auto same=Q6_Q_vcmp_eq_VwVw(a,b);
            if constexpr(Pack)cost=add(cost,Q6_V_vmux_QVV(same,hit,add(sad(a,b),miss)));
            else cost=Q6_Vw_condacc_QVwVw(Q6_Q_not_Q(same),add(cost,sad(a,b)),miss);
        }
#else
        int cost=0;
        for(int k=0;k<N;k++){
            int i=address(k,false,false);
            for(int l=i;l<i+128;l+=4){
                int e=error(j.a+l,j.b+(l+d));
                cost+=e?e+256:Pack?unit4:0;
            }
        }
#endif
        return cost;
    }
    static void scan(const Job& j,int y,Move* out){
        out[0]=out[1]={0,y,bound_cost};
        auto keep=[&](int x,int s){
            if(!(x||y) || x>radius || s/unit4<20)return;
            int v=s%unit4;
            if(high(diff(x,0),diff(y,0))>16)v+=8*32*preview;
            if(v<out[1].cost){
                out[1]={x,y,v};
                if(v<out[0].cost){
                    auto prev=out[0];out[0]=out[1];out[1]=prev;
                }
            }
        };
#ifdef __hexagon__
        for(int x=-radius;x<=radius;x+=8){
            alignas(128) int sums[32];
            // Eight neighboring 32-pixel strips span 39 pixels. Align
            // them from the same two vector loads. The extra read can
            // cross a scanline but stays in the reserved vertical margin.
            V p[8]{};
            const int d=y*pitch+4*x;
            V miss=Q6_V_vsplat_R(256),hit=Q6_V_vsplat_R(unit4);
#pragma clang loop unroll(disable)
            for(int k=0;k<preview;k++){
                int i=address(k,false,false);
                V a=load(j.a+i);
                V left=load(j.b+(i+d)),right=load(j.b+(i+d+128));
#pragma clang loop unroll(full)
                for(int r=0;r<8;r++){
                    V b=r?Q6_V_valign_VVR(right,left,4*r):left;
                    V delta=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(a,b),hit,add(sad(a,b),miss));
                    p[r]=add(p[r],delta);
                }
            }
            reduce(p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],sums);
            for(int k=0;k<8;k++)keep(x+k,sums[4*k]);
        }
#else
        for(int x=-radius;x<=radius;x++)keep(x,score<preview,true>(j,y*pitch+4*x));
#endif
        for(int k=0;k<2;k++){
            Move& m=out[k];
            if(m.cost==bound_cost)continue;
            auto value=score<samples,false>(j,offset(m));
#ifdef __hexagon__
            m.cost=total(value);
#else
            m.cost=value;
#endif
            if(high(diff(m.x,0),diff(y,0))>16)m.cost+=8*32*samples;
        }
        if(out[1].x<out[0].x){
            auto prev=out[0];out[0]=out[1];out[1]=prev;
        }
    }
    // If a periodic surface admits two explanations, require their
    // foreground masks to agree in both source coordinate systems.
    static bool same_mask(const Job& j,Move a,Move b){
        const int dx=offset(a),dy=offset(b);
#ifdef __hexagon__
        V changes=Q6_V_vzero(),one=Q6_V_vsplat_R(1);
        for(int k=0;k<check;k++){
            int i=address(k,true,false);
            V a0=load(j.a+i),b0=load(j.b+i);
            auto p=Q6_Q_vcmp_eq_VwVw(a0,load(j.b+(i+dx)));
            auto q=Q6_Q_vcmp_eq_VwVw(a0,load(j.b+(i+dy)));
            auto u=Q6_Q_vcmp_eq_VwVw(b0,load(j.a+(i-dx)));
            auto v=Q6_Q_vcmp_eq_VwVw(b0,load(j.a+(i-dy)));
            changes=Q6_Vw_condacc_QVwVw(Q6_Q_xor_QQ(p,q),changes,one);
            changes=Q6_Vw_condacc_QVwVw(Q6_Q_xor_QQ(u,v),changes,one);
        }
        return total(changes)<=42;
#else
        int changes=0;
        for(int k=0;k<check;k++){
            int i=address(k,true,false);
            for(int l=i;l<i+128;l+=4){
                changes+=(!error(j.a+l,j.b+(l+dx)))!=(!error(j.a+l,j.b+(l+dy)));
                changes+=(!error(j.b+l,j.a+(l-dx)))!=(!error(j.b+l,j.a+(l-dy)));
            }
            if(changes>42)return false;
        }
        return true;
#endif
    }
    static bool supported(const Job& j,Move motion){
        if(motion.cost==bound_cost)return false;
        int d=offset(motion),base=0,loss=0,hits=0,better=0,spread=0;
#ifdef __hexagon__
        // Score four rows at a time. The unused high bits of each
        // 32-bit lane can count matches without affecting the sum.
        static_assert(32*1020<65536);
        static_assert(check%4==0);
        for(int k=0;k<check;k+=4){
            alignas(128) int totals[32];
            V still[4],moving[4];
#pragma clang loop unroll(full)
            for(int z=0;z<4;z++){
                int i=address(k+z,true,false);
                V a=load(j.a+i),b=load(j.b+(i+d));
                still[z]=sad(a,load(j.b+i));
                moving[z]=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_eq_VwVw(a,b),sad(a,b),Q6_V_vsplat_R(65536));
            }
            reduce(still[0],moving[0],still[1],moving[1],still[2],moving[2],still[3],moving[3],totals);
            for(int z=0;z<4;z++){
                int s=totals[8*z],m=totals[8*z+4],e=m&65535;
                base+=s;loss+=e;hits+=m>>16;
                better+=e<s;spread+=(m>>16)>=6;
            }
        }
#else
        for(int k=0;k<check;k++){
            int i=address(k,true,false),still=0,moving=0,n=0;
            for(int l=i;l<i+128;l+=4){
                still+=error(j.a+l,j.b+l);
                int e=error(j.a+l,j.b+(l+d));
                moving+=e;
                n+=!e;
            }
            base+=still;loss+=moving;hits+=n;
            better+=moving<still;
            spread+=n>=6;
        }
#endif
        constexpr int n=32*check;
        return base>60*n && 5*loss<3*base && 3*hits>=n && 3*hits<2*n &&
               4*better>=3*check && 2*spread>=check;
    }
    // A background comparison is valid only if both endpoint samples
    // are outside the observed moving mask. Pack count and loss together.
    static constexpr int unit=1<<20;
    static_assert(1020*32*background<unit && 32*background<1024);
    static int behind(const Job& j,int fg,int shift,int& visible){
#ifdef __hexagon__
        V sum=Q6_V_vzero(),seen=sum,zero=sum,one=Q6_V_vsplat_R(1);
        V hit=Q6_V_vsplat_R(unit);
#pragma clang loop unroll_count(4)
        for(int k=0;k<background;k++){
            int i=address(k,false,true);
            V a=load(j.a+i),b=load(j.b+(i+shift));
            auto l=Q6_Q_vcmp_eq_VwVw(a,load(j.b+(i+fg)));
            auto r=Q6_Q_vcmp_eq_VwVw(b,load(j.a+(i+shift-fg)));
            seen=Q6_Vw_condacc_QVwVw(Q6_Q_not_Q(l),seen,one);
            sum=add(sum,Q6_V_vmux_QVV(Q6_Q_or_QQ(l,r),zero,add(hit,sad(a,b))));
        }
        visible=total(seen);
        return total(sum);
#else
        int sum=0;
        visible=0;
        for(int k=0;k<background;k++){
            int i=address(k,false,true);
            for(int l=i;l<i+128;l+=4){
                if(!error(j.a+l,j.b+(l+fg)))continue;
                visible++;
                if(error(j.b+(l+shift),j.a+(l+shift-fg)))
                    sum+=unit+error(j.a+l,j.b+(l+shift));
            }
        }
        return sum;
#endif
    }
    void consider(const Job& j,Move& best,int x,int y) const {
        int d=y*pitch+4*x,fg=offset(front);
        if(d==fg || diff(x,0)>128 || diff(y,0)>64)return;
        int visible;
        int packed=behind(j,fg,d,visible);
        int n=packed/unit,cost=packed%unit;
        if(n && 6*n>=visible){
            int penalty=(cost*32+n/2)/n+diff(x,0)+diff(y,0);
            if(penalty<best.cost)best={x,y,penalty};
        }
    }
    // One coarse sweep for fast pans, a denser one around zero.
    static constexpr int coarse=11,local=11;
    Move line(const Job& j,int i) const {
        Move best{0,0,bound_cost};
        if(i==0)consider(j,best,0,0);
        if(i<coarse){
            for(int x=-112;x<=112;x+=8)consider(j,best,x,-40+8*i);
        }else{
            for(int x=-24;x<=24;x+=4)consider(j,best,x,-20+4*(i-coarse));
        }
        return best;
    }
    void finish(Job& j){
        if(back.cost==bound_cost)return;
        for(int step=4;step;step/=2){
            Move center=back;
            for(int y=center.y-step;y<=center.y+step;y+=step)
                for(int x=center.x-step;x<=center.x+step;x+=step)
                    if(x!=center.x || y!=center.y)consider(j,back,x,y);
        }
        int fg=offset(front),shift=offset(back);
        int hits=0,visible=0,cost=0,precise=0,flat=0;
        auto inspect=[&](int begin,int end){
            for(int k=begin;k<end;k++){
                int i=address(k,true,true);
                for(int l=i;l<i+128;l+=4){
                    if(!error(j.a+l,j.b+(l+fg)))continue;
                    visible++;
                    if(!error(j.b+(l+shift),j.a+(l+shift-fg)))continue;
                    int e=error(j.a+l,j.b+(l+shift));
                    cost+=e;
                    flat+=e && !error(j.a+l,j.a+l+4) && !error(j.b+(l+shift),j.b+(l+shift+4));
                    hits++;
                    precise+=e<=24;
                }
            }
        };
        inspect(0,check);
        if(hits<128 || 6*hits<visible || 2*flat>hits)return;

        // A partial mask has less spatial support. It may only claim a
        // reliable background motion, never diagnose a cut behind it.
        if(window.right && (cost>48*hits || 2*precise<hits))return;
        // Low overlap can make a background cut depend on a few strips.
        // Recheck on two more disjoint sets of strip indices only when
        // neither a reliable background nor a good motion fit is present.
        if(j.mode>=44 && cost>96*hits && 20*precise<hits){
            inspect(check,3*check);
            if(hits<3*128 || 6*hits<visible || 2*flat>hits)return;
        }
        // A shared moving object can survive a transition in the scene
        // behind it. Require independent evidence for that scene too.
        if(cost>108*hits && 20*precise<hits)j.cut=true;
        else if(cost>96*hits || 10*precise<3*hits)return;
        active=true;
    }
    // The foreground test below requires this much change on the very
    // same strips. Reject most gameplay without running a motion scan.
    static int base_error(const Job& j){
#ifdef __hexagon__
        V sum=Q6_V_vzero();
        for(int k=0;k<check;k++){
            int i=address(k,true,false);
            sum=add(sum,sad(load(j.a+i),load(j.b+i)));
        }
        return total(sum);
#else
        int sum=0;
        for(int k=0;k<check;k++){
            int i=address(k,true,false);
            for(int x=0;x<128;x+=4)sum+=error(j.a+i+x,j.b+i+x);
        }
        return sum;
#endif
    }
    // Among candidates shorter than the original match, prefer a path
    // that can be traversed in integer steps. Once the mask is verified,
    // a slightly longer integer path can beat a fractional one.
    static bool prefer(Move v,Move selected,Move original,int factor){
        auto uniform=[&](Move a){return !(a.x%factor || a.y%factor);};
        auto norm=[](Move a){return a.x*a.x+a.y*a.y;};
        if(uniform(original) || v.cost>original.cost+65536 || norm(v)>=norm(original))return false;
        if(uniform(v)!=uniform(selected))return uniform(v);
        return norm(v)<norm(selected);
    }
    struct Fit {
        Sheets& result;
        Job& job;
        int factor;
        Move partial[2*groups];
        Coats::ColorCount prominent{};
        // A frequent flat color can move through a fixed aperture. A
        // whole-frame match ranks the backdrop first when the visible
        // part is small. Establish the aperture from the two inputs.
        struct Bounds {
            int left=W,right=0,starts=0,ends=0;
            void scan(const uint8_t* image,uint32_t color){
                for(int i=0;i<16;i++){
                    auto row=image+(2*i+1)*H/32*pitch;
                    for(int x=0;x<W;x+=32){
                        auto bits=Coats::mask(row+4*x,color);
                        if(!bits)continue;
                        int a=x+__builtin_ctz(bits);
                        if(a<left){left=a;starts=0;}
                        starts+=a==left;
                        break;
                    }
                    for(int x=W-32;x>=0;x-=32){
                        auto bits=Coats::mask(row+4*x,color);
                        if(!bits)continue;
                        int b=x+32-__builtin_clz(bits);
                        if(b>right){right=b;ends=0;}
                        ends+=b==right;
                        break;
                    }
                }
            }
            bool stable()const{return starts>=3 && ends>=3;}
            bool inner(int at)const{
                int x=(at%pitch)/4;
                return x>=left+radius && x+32<=right-radius;
            }
        };
        Move windowed() const {
            if(job.mode<70 || result.palette || prominent.n<64)return {};
            Coats::ColorCount b[3]{};
            Coats::popular(job.b,b);
            if(b[0].n<64 || b[1].n>=32 || b[0].value!=prominent.value)return {};
            const uint32_t color=prominent.value;
            // Reject static bars and sparse lettering before scanning
            // full rows for the bounds of the pattern.
            uint32_t marks[Coats::checks]{};
            int loc[Coats::checks]{},probes=0;
            for(int k=0;k<Coats::checks;k++){
                int at=Coats::index(k);
                auto a=Coats::mask(job.a+at,color);
                int hits=__builtin_popcount(a);
                if(hits<4 || hits>28)continue;
                auto gap=Coats::mask(job.b+at,color)^a;
                if(!gap)continue;
                loc[probes]=at;marks[probes++]=a;
            }
            if(probes<12)return {};
            Bounds a0,b0;
            a0.scan(job.a,color);b0.scan(job.b,color);
            if(!a0.stable() || !b0.stable() || a0.left!=b0.left || a0.right!=b0.right)return {};
            int n=0,change=0;
            for(int k=0;k<probes && n<Coats::training;k++)if(a0.inner(loc[k])){
                change+=__builtin_popcount(marks[k]^Coats::mask(job.b+loc[k],color));
                loc[n]=loc[k];marks[n++]=marks[k];
            }
            if(n<12 || change<6*n)return {};
            Move picks[8]{};
            int found=0;
            // Never rank aliases by how often a sparse test happened to
            // cross a stationary boundary. Compare all translations only
            // on complete strips inside the common window.
            static_assert(radius<=Coats::radius && groups<64);
            for(int y=-radius;y<=radius;y++){
                uint64_t live=(uint64_t(1)<<groups)-1;
                for(int k=0;k<n && live;k++){
                    Coats::Span strip(job.b+loc[k]+y*pitch,color);
                    for(auto q=live;q;q&=q-1){
                        int x=__builtin_ctzll(q);
                        if(marks[k]!=strip.shift(x+Coats::radius-radius))live&=~(uint64_t(1)<<x);
                    }
                }
                for(;live;live&=live-1){
                    int x=__builtin_ctzll(live)-radius;
                    if(!x && !y)continue;
                    if(found==8)return {};
                    picks[found++]={x,y,0};
                }
            }
            Move best{};
            for(int k=0;k<found;k++){
                auto m=picks[k];
                int d=offset(m),on=0,off=0,mixed=0,delta=0;
                bool valid=true;
                for(int t=0;t<Coats::checks;t++){
                    int at=Coats::index(t,true);
                    if(!a0.inner(at))continue;
                    auto x=Coats::mask(job.a+at,color),y=Coats::mask(job.b+at,color);
                    if(x!=Coats::mask(job.b+at+d,color) || y!=Coats::mask(job.a+at-d,color)){
                        valid=false;
                        break;
                    }
                    int l=__builtin_popcount(x),r=__builtin_popcount(y);
                    on+=l;off+=r;
                    mixed+=(l>=4 && l<=28)+(r>=4 && r<=28);
                    delta+=__builtin_popcount(x^y);
                }
                if(!valid || on<192 || off<192 || mixed<24 || delta<128)continue;
                if(best.x || best.y)return {};
                best=m;
            }
            if(best.x || best.y)result.window={a0.left,a0.right,color};
            return best;
        }
        static void gate(void* p,int,int){
            auto& f=*static_cast<Fit*>(p);
            f.partial[0].cost=base_error(f.job);
            if(f.job.mode>=48 || (f.job.mode==47 && f.partial[0].cost>60*32*check))
                f.result.palette=f.result.detail.detect(f.job,&f.prominent);
        }
        static void main_rows(void* p,int i,int){
            auto& f=*static_cast<Fit*>(p);
            scan(f.job,i-radius,f.partial+2*i);
        }
        static void verify(void* p,int,int){
            auto& f=*static_cast<Fit*>(p);
            auto m=f.best(2*groups);
            if(!supported(f.job,m)){
                f.result.front=f.windowed();
                return;
            }
            Move out=m;
            for(auto alt:f.partial){
                if(!prefer(alt,out,m,f.factor))continue;
                if(same_mask(f.job,m,alt) && supported(f.job,alt))out=alt;
            }
            f.result.front=out;
        }
        static void second_rows(void* p,int i,int){
            auto& f=*static_cast<Fit*>(p);
            f.partial[i]=f.result.line(f.job,i);
        }
        static void final_test(void* p,int,int){
            auto& f=*static_cast<Fit*>(p);
            f.result.back=f.best(coarse+local);
            f.result.finish(f.job);
        }
        Move best(int n) const {
            auto pick=partial[0];
            for(int i=1;i<n;i++)if(partial[i].cost<pick.cost)pick=partial[i];
            return pick;
        }
    };
    template<class Run>
    int find(Job& j,int count,Run run){
        *this={};
        if(!eligible(j)){
            if(j.mode>=48)palette=detail.detect(j);
            return 0;
        }
        // Rank aliases identically for all display schedules. Preserve
        // the x4 preference of the independent real-pair estimate.
        Fit fit{*this,j,j.mode>=61?4:j.schedule.span(count),{}};
        int rc=run(Fit::gate,&fit,1);
        if(rc || fit.partial[0].cost<=60*32*check)return rc;
        if(palette){
            rc=detail.fit(j,run,solid);
            if(rc)return rc;
            if(solid){
                active=true;
                front=detail.t[0].motion;
                back=detail.back;
                return 0;
            }
        }
        rc=run(Fit::main_rows,&fit,groups);
        if(rc || (rc=run(Fit::verify,&fit,1)))return rc;
        if(!front.x && !front.y)return 0;
        if((rc=run(Fit::second_rows,&fit,coarse+local)))return rc;
        return run(Fit::final_test,&fit,1);
    }
#ifdef __hexagon__
    // One row of the background footprint. Mean is the horizontally
    // filtered color. Keep the nearest sample and its occlusion flag
    // independently for each source, including opposite half-pixel ties.
    struct Tap {
        V nearest,mean;
        HVX_VectorPred hidden,edge;
    };
    template<bool X,bool Fast>
    static inline Tap taps(const uint8_t* a,const uint8_t* b,int x,int z,int part,bool far){
        auto read=[](const uint8_t* p,int pos){
            if constexpr(Fast)return load(p+pos*4);
            return strip(p,pos,0);
        };
        V l=read(a,x);
        auto m=Q6_Q_vcmp_eq_VwVw(l,read(b,z));
        if constexpr(X){
            V r=read(a,x+1);
            auto n=Q6_Q_vcmp_eq_VwVw(r,read(b,z+1));
            return {far?r:l,lerp(l,r,part),far?n:m,Q6_Q_or_QQ(m,n)};
        }
        return {l,l,m,m};
    }
    template<bool X,bool Y,bool Fast>
    void span(const Job& j,int x,int start,int stop,int k,int t,Sample m,Sample f,Sample u) const {
        auto row=[](const uint8_t* p,int y){
            if constexpr(Fast)return p+y*pitch;
            return p+bound(y,H-1)*pitch;
        };
        auto left=[&](int y){
            return taps<X,Fast>(row(j.a,y+f.ay),row(j.b,y+f.ay+front.y),
                                f.ax,f.ax+front.x,f.fx,u.ax!=f.ax);
        };
        auto right=[&](int y){
            return taps<X,Fast>(row(j.b,y+f.by),row(j.a,y+f.by-front.y),
                                f.bx,f.bx-front.x,f.fx,u.bx!=f.bx);
        };
        Tap l{},r{};
        if constexpr(Y){l=left(start);r=right(start);}
        auto out=j.output(k);
        for(int y=start;y<stop;y++){
            Tap a=left(y+Y),b=right(y+Y);
            V p=a.nearest,q=b.nearest,w=a.mean,z=b.mean;
            HVX_VectorPred cl=a.hidden,cr=b.hidden,edge=Q6_Q_or_QQ(a.edge,b.edge);
            if constexpr(Y){
                edge=Q6_Q_or_QQ(edge,Q6_Q_or_QQ(l.edge,r.edge));
                w=lerp(l.mean,w,f.fy);
                z=lerp(r.mean,z,f.fy);
                if(u.ay==f.ay){p=l.nearest;cl=l.hidden;}
                if(u.by==f.by){q=r.nearest;cr=r.hidden;}
                l=a;r=b;
            }
            V mix=lerp(p,q,t);
            if constexpr(X||Y)mix=Q6_V_vmux_QVV(edge,mix,grid_time(w,z,t,true));
            V c,d;
            if constexpr(Fast){
                c=load(j.a+((y+m.ay)*pitch+m.ax*4));
                d=load(j.b+((y+m.by)*pitch+m.bx*4));
            }else{
                c=strip(j.a,m.ax,y+m.ay);
                d=strip(j.b,m.bx,y+m.by);
            }
            V base=Q6_V_vmux_QVV(cl,Q6_V_vmux_QVV(cr,lerp(c,d,t),q),Q6_V_vmux_QVV(cr,p,mix));
            int at=y*pitch+4*x;
            V predicted=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(c,d),c,base);
            // A screen-fixed pixel should move with neither fitted
            // surface. An unmoving background can itself be covered.
            if(back.x || back.y){
                V a0=load(j.a+at),b0=load(j.b+at),a1,b1;
                if constexpr(Fast){
                    a1=load(j.b+(at+offset(front)));
                    b1=load(j.a+(at-offset(front)));
                }else{
                    a1=strip(j.b,x+front.x,y+front.y);
                    b1=strip(j.a,x-front.x,y-front.y);
                }
                auto moved=Q6_Q_or_QQ(Q6_Q_vcmp_eq_VwVw(a0,a1),Q6_Q_vcmp_eq_VwVw(b0,b1));
                auto fixed=Q6_Q_and_QQ(Q6_Q_vcmp_eq_VwVw(a0,b0),Q6_Q_not_Q(moved));
                predicted=Q6_V_vmux_QVV(fixed,a0,predicted);
            }
            *reinterpret_cast<V*>(out+at)=predicted;
        }
    }
    template<bool Fast>
    void dispatch(const Job& j,int x,int start,int stop,int k,int t,Sample m,Sample f,Sample u) const {
        if(f.fy){
            if(f.fx)span<true,true,Fast>(j,x,start,stop,k,t,m,f,u);
            else span<false,true,Fast>(j,x,start,stop,k,t,m,f,u);
        }else if(f.fx)span<true,false,Fast>(j,x,start,stop,k,t,m,f,u);
        else span<false,false,Fast>(j,x,start,stop,k,t,m,f,u);
    }
#endif
    // A lattice crossing a fixed aperture has no second observation
    // near that edge. There the visible observation can continue the
    // solid color. A background donor hidden by that color stays hidden
    // even when it projects outside the aperture at the other endpoint.
    void reveal(const Job& j,int x,int y0,int end,int k,Sample m,Sample u)const{
        auto inside=[&](int p){
            if(p>=window.right || p+32<=window.left)return 0u;
            return (~0u<<high(0,window.left-p))&(~0u>>high(0,p+32-window.right));
        };
        if(!front.x)return;
        int reach=diff(front.x,0)+diff(back.x,0);
        auto close=[&](int edge){return x+32>edge-reach && x<edge+reach;};
        if(!close(window.left) && !close(window.right))return;
        uint32_t target=inside(x);
        uint32_t here=target&~(inside(m.ax)&inside(m.bx));
        uint32_t guard=here|(inside(u.ax)^inside(u.ax+front.x))|(inside(u.bx)^inside(u.bx-front.x));
        if(!guard)return;
#ifdef __hexagon__
        auto valid=Foreground::mask_pred(target);
        auto marked=Foreground::mask_pred(guard);
        auto exposed=Foreground::mask_pred(here);
        V ink=Q6_V_vsplat_R(int(window.color));
#endif
        for(int y=y0;y<end;y++){
            int at=y*pitch+x*4;
#ifdef __hexagon__
            V a=strip(j.a,m.ax,y+m.ay),b=strip(j.b,m.bx,y+m.by);
            V l=strip(j.a,u.ax,y+u.ay),r=strip(j.b,u.bx,y+u.by);
            auto eq=[&](V x){return Q6_Q_vcmp_eq_VwVw(x,ink);};
            auto show=Q6_Q_or_QQ(Q6_Q_and_QQ(eq(a),eq(b)),
                Q6_Q_and_QQ(exposed,Q6_Q_or_QQ(eq(a),eq(b))));
            auto moving=Q6_Q_and_QQ(valid,show);
            V current=load(j.a+at);
            auto fixed=Q6_Q_vcmp_eq_VwVw(current,load(j.b+at));
            auto replace=Q6_Q_and_QQ(marked,Q6_Q_or_QQ(Q6_Q_not_Q(fixed),eq(current)));
            auto blocked=Q6_Q_xor_QQ(eq(l),eq(r));
            V color=Q6_V_vmux_QVV(eq(l),r,l);
            V prior=load(j.output(k)+at);
            auto mask=Q6_Q_and_QQ(replace,Q6_Q_or_QQ(moving,blocked));
            *reinterpret_cast<V*>(j.output(k)+at)=Q6_V_vmux_QVV(mask,Q6_V_vmux_QVV(moving,ink,color),prior);
#else
            for(auto q=guard;q;q&=q-1){
                int i=__builtin_ctz(q),pos=at+i*4;
                auto read=[&](const uint8_t* p,int u,int v){
                    return Coats::word(p+pitch*bound(y+v,H-1)+4*bound(u+i,W-1));
                };
                auto p=Coats::word(j.a+pos);
                if(p!=window.color && p==Coats::word(j.b+pos))continue;
                auto a=read(j.a,m.ax,m.ay),b=read(j.b,m.bx,m.by);
                auto l=read(j.a,u.ax,u.ay),r=read(j.b,u.bx,u.by);
                uint32_t color=window.color;
                bool show=(a==color && b==color) || ((here>>i&1) && (a==color || b==color));
                if(!(target>>i&1) || !show){
                    if((l==color)==(r==color))continue;
                    color=l==color?r:l;
                }
                memcpy(j.output(k)+pos,&color,4);
            }
#endif
        }
    }
    // A point matching along the first displacement belongs to the
    // foreground. Otherwise consult the second motion and use only
    // visible endpoints. Filter fractional taps only on clear footprints.
    void paint(const Job& j,int x,int y0,int stop,int k,int t) const {
        auto m=location<false>(x,t,front);
        m.bx=m.ax+front.x;
        m.by=m.ay+front.y;
        auto u=location<false>(x,t,back),f=location<true>(x,t,back);
#ifdef __hexagon__
        Sample projected{f.ax+front.x,f.ay+front.y,f.bx-front.x,f.by-front.y,f.fx,f.fy};
        Sample stationary{x+front.x,front.y,x-front.x,-front.y,0,0};
        if(inside(m,y0,stop) && inside(f,y0,stop) && inside(projected,y0,stop) &&
           inside(stationary,y0,stop))
            dispatch<true>(j,x,y0,stop,k,t,m,f,u);
        else dispatch<false>(j,x,y0,stop,k,t,m,f,u);
#else
        for(int y=y0;y<stop;y++){
            auto dst=j.output(k)+y*pitch+x*4;
            for(int i=0;i<32;i++){
                auto fetch=[&](const uint8_t* p,int s,int w){
                    return p+pitch*bound(w,H-1)+4*bound(s+i,W-1);
                };
                auto a=fetch(j.a,m.ax,y+m.ay),b=fetch(j.b,m.bx,y+m.by);
                auto pa=fetch(j.a,x,y),pb=fetch(j.b,x,y);
                if((back.x || back.y) && !error(pa,pb) && error(pa,fetch(j.b,x+front.x,y+front.y)) &&
                   error(pb,fetch(j.a,x-front.x,y-front.y))){
                    memcpy(dst+4*i,pa,4);
                    continue;
                }
                auto l=fetch(j.a,u.ax,y+u.ay),r=fetch(j.b,u.bx,y+u.by);
                bool left=!error(l,fetch(j.b,u.ax+front.x,y+u.ay+front.y));
                bool right=!error(r,fetch(j.a,u.bx-front.x,y+u.by-front.y));
                bool smooth=f.fx||f.fy;
                for(int v=0;v<=int(f.fy!=0);v++)for(int h=0;h<=int(f.fx!=0);h++){
                    int z=f.ax+h,s=y+f.ay+v,o=f.bx+h,w=y+f.by+v;
                    if(!error(fetch(j.a,z,s),fetch(j.b,z+front.x,s+front.y)) ||
                       !error(fetch(j.b,o,w),fetch(j.a,o-front.x,w-front.y)))smooth=false;
                }
                for(int c=0;c<4;c++){
                    int val=lerp(a[c],b[c],t);
                    if(error(a,b)){
                        if(!left && !right){
                            if(smooth)val=grid_time(sample(j.a,f.ax+i,y+f.ay,f.fx,f.fy,c),
                                                   sample(j.b,f.bx+i,y+f.by,f.fx,f.fy,c),t,true);
                            else val=lerp(l[c],r[c],t);
                        }else if(!left)val=l[c];
                        else if(!right)val=r[c];
                    }
                    dst[4*i+c]=uint8_t(val);
                }
            }
        }
#endif
        if(window.right)reveal(j,x,y0,stop,k,m,u);
    }
    // The foreground can continue across a cut. Take every color from
    // one endpoint, including newly revealed pixels. Behind the moving
    // mask use the fixed sample unless it was covered in that endpoint.
    // The projected sample supplies the exposed strip in that case.
    void hold(const Job& j,int x,int y0,int stop,int k,int count) const {
        const bool early=!Schedule::late(phase(j,count,k));
        auto m=location<false>(x,phase(j,count,k),front);
        const auto* src=early?j.a:j.b;
        const auto* other=early?j.b:j.a;
        const int u=early?m.ax:m.ax+front.x,v=early?m.ay:m.ay+front.y;
        const int dx=early?front.x:-front.x,dy=early?front.y:-front.y;
        for(int y=y0;y<stop;y++){
            int at=y*pitch+4*x;
#ifdef __hexagon__
            V a=strip(src,u,y+v),b=strip(other,u+dx,y+v+dy);
            V still=load(src+at),ref=strip(other,x+dx,y+dy);
            auto use=Q6_Q_or_QQ(Q6_Q_vcmp_eq_VwVw(a,b),Q6_Q_vcmp_eq_VwVw(still,ref));
            *reinterpret_cast<V*>(j.output(k)+at)=Q6_V_vmux_QVV(use,a,still);
#else
            for(int i=0;i<32;i++){
                auto get=[&](const uint8_t* p,int s,int t){
                    return p+pitch*bound(t,H-1)+4*bound(s+i,W-1);
                };
                auto a=get(src,u,y+v),b=get(other,u+dx,y+v+dy);
                auto still=src+at+4*i,ref=get(other,x+dx,y+dy);
                memcpy(j.output(k)+at+4*i,!error(a,b)||!error(still,ref)?a:still,4);
            }
#endif
        }
    }
    void draw_rows(Job& j,int count,int task) const {
        if(j.cut && j.mode<44){
            if(count==1)draw<1,true>(j,task);
            else if(count==2)draw<2,true>(j,task);
            else draw<3,true>(j,task);
            return;
        }
        int row=task/(nx/group),x0=task%(nx/group)*32*group;
        int start=row*32-j.first_row,stop=low(H-j.first_row,start+32);
        for(int k=0;k<count;k++)for(int x=x0;x<x0+32*group;x+=32){
            if(solid)detail.paint(j,x,start,stop,k,phase(j,count,k));
            else if(j.cut)hold(j,x,start,stop,k,count);
            else paint(j,x,start,stop,k,phase(j,count,k));
        }
    }
};
} // namespace zr::adaptive
