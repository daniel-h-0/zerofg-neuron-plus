// Detect an opaque, translating screen pattern over a second motion.
// Use only on a strong two-frame fit. The ordinary local field handles
// unconstrained scenes, partial coverage, and weak or ambiguous matches.
#pragma once
#include <new>
#include "warp.h"
#include "coats.h"
#include "foreground.h"

namespace zr::adaptive {
struct Sheets {
    Move front{},back{};
    bool active=false,solid=false,palette=false,bands=false,exact_back=false;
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

        // A partial mask or one with only a single observable axis
        // may claim a reliable background motion. Neither can diagnose
        // a cut behind the mask.
        if((window.right || bands) && (cost>48*hits || 2*precise<hits))return;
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
        exact_back=!cost;
        if(bands && cost){
            // Sparse strips can miss the few visible bands after a
            // coarse step. Accept an alternative only if it is unique
            // and exact on a separate set with ordinary coverage.
            Move exact{};
            int matches=0;
            for(int y=back.y-3;y<=back.y+3;y++)for(int x=back.x-3;x<=back.x+3;x++){
                int d=4*x+y*pitch;
                if(d==fg || diff(x,0)>128 || diff(y,0)>64)continue;
                int count;
                int value=behind(j,fg,d,count);
                if(value%unit || value/unit<32 || 12*(value/unit)<count)continue;
                exact={x,y,diff(x,0)+diff(y,0)};
                matches++;
            }
            if(matches==1){
                shift=offset(exact);
                hits=visible=cost=precise=flat=0;
                inspect(0,check);
                if(!cost && hits>=128 && 6*hits>=visible){back=exact;exact_back=true;}
            }
        }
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
    // A mask varying along one axis only can be represented by
    // one row or column, plus an empty word for shifted loads.
    struct Axis {
        static_assert(W>=H);
        uint32_t word[W/32+1]{};
        bool holds(int i)const{return word[i>>5]&(1u<<(i&31));}
        uint32_t at(int i)const{
            int s=i&31;
            uint32_t a=word[i>>5]>>s;
            return s?a|(word[(i>>5)+1]<<(32-s)):a;
        }
    };
    // Fit owns the mutable bits until both pictures pass validation.
    // A fitted sheet skips the camera solve, so its persistent scratch
    // can keep the verified masks across rolling windows and split jobs.
    struct Membership { Axis image[2]; };
    const Membership* membership=nullptr;

    // A small, opaque object can show the background through many gaps.
    // Use a repeated flat color only to identify the moving silhouette.
    // No claim on the background, translucent pixels or hidden donors.
    struct Stencil {
        uint32_t ink=0,mate=0;
        Move motion{};
        int left=0,top=0,right=0,bottom=0;
        bool active=false;
        static constexpr int reach=16;
        struct Bounds {
            int l=W,r=0,t=H,b=0;
            static bool present(const uint8_t* image,int y,uint32_t c){
                for(int x=0;x<W;x+=32)if(Coats::mask(image+y*pitch+4*x,c))return true;
                return false;
            }
            int active=0;
            void scan(const uint8_t* image,uint32_t c,int first,int last){
                for(int y=first;y<last;y+=8){
#ifdef __hexagon__
                    if(y+8<last)prefetch(image+(y+8)*pitch,pitch,1);
#endif
                    bool found=false;
                    for(int x=0;x<W;x+=32){
                        uint32_t m=Coats::mask(image+y*pitch+4*x,c);
                        if(!m)continue;
                        l=low(l,x+__builtin_ctz(m));r=high(r,x+32-__builtin_clz(m));
                        found=true;
                    }
                    if(found){
                        active++;t=low(t,y);b=y+1;
                    }
                }
            }
            void join(const Bounds& s){
                l=low(l,s.l);r=high(r,s.r);t=low(t,s.t);b=high(b,s.b);
                active+=s.active;
            }
            bool enough()const{
                return active>=8 && r-l>=64 && l>=32 && r<=W-32 && t>reach && b<=H-reach;
            }
        };
        static bool varied(const Job& j,uint32_t c){
            int l=0,r=0,touched=0,cross=0,edges=0,changed=0;
            for(int k=0;k<Coats::checks;k++){
                int o=Coats::index(k);
                uint32_t a=Coats::mask(j.a+o,c),b=Coats::mask(j.b+o,c);
                l+=__builtin_popcount(a);r+=__builtin_popcount(b);
                touched+=a!=0;cross+=a && b;
                edges+=__builtin_popcount((a^(a>>1))&0x7fffffffu);
                changed+=__builtin_popcount(a^b);
            }
            return l>=32 && r>=32 && cross>=8 && 2*cross>=touched &&
                   edges>=12 && 4*edges<3*l && 3*changed>=l+r;
        }
        static uint32_t companion(const Job& j,uint32_t c,Move v){
            int dx=4*v.x+pitch*v.y;
            Coats::ColorCount best[4]{};
            int n=0;
            for(int k=0;k<Coats::checks;k++){
                int start=Coats::index(k);
                uint32_t a=Coats::mask(j.a+start,c)&Coats::mask(j.b+start+dx,c);
                uint32_t edge=((a<<1)|(a>>1))&~a&0x7ffffffeu;
                for(;edge;edge&=edge-1){
                    int x=__builtin_ctz(edge),i=start+4*x;
                    uint32_t color=Coats::word(j.a+i);
                    if((color>>24)!=255 || color==c || color!=Coats::word(j.b+i+dx))continue;
                    int other=(a&(1u<<(x-1)))?4:-4;
                    if(color!=Coats::word(j.a+i+other)||color!=Coats::word(j.b+i+dx+other))continue;
                    n++;
                    int z=0;
                    while(z<4 && best[z].n && best[z].value!=color)z++;
                    if(z<4){best[z].value=color;best[z].n++;}
                    else for(auto& bin:best)bin.n--;
                }
            }
            for(auto e:best)if(e.n>=8 && 2*e.n>n && Coats::diff_rgb(e.value,c)>=48)return e.value;
            return c;
        }
        // At 1080 the full image lives outside the rolling scratch.
        // Scan the same rows in parallel. Keep a worker's partial
        // bounds and bit counts private until the pool barrier.
        struct Batch {
            static constexpr int parts=4;
            const Job& j;
            uint32_t c;
            Bounds piece[2*parts]{},box[2]{};
            int edges[4]{};
            Move shift{};
            uint32_t other=0;
            struct Count{int total=0,bad=0,move=0;} count[parts]{};
            static void scan(void* cookie,int i,int){
                auto& s=*static_cast<Batch*>(cookie);
                auto* image=i>=parts?s.j.b:s.j.a;
                int group=i%parts;
                int first=8*((H/8)*group/parts),last=8*((H/8)*(group+1)/parts);
                // Joining can only grow a box. A hit on either outer
                // column of this grid already violates the 32px
                // margins in enough(). A rejected piece is private
                // until the same barrier and cannot reach refinement.
                if(s.j.mode==70 && !s.j.schedule.partial){
                    for(int y=first;y<last;y+=8){
                        auto row=image+y*pitch;
                        if(Coats::mask(row,s.c)) {s.piece[i].l=0;return;}
                        if(Coats::mask(row+4*(W-32),s.c)) {s.piece[i].r=W;return;}
                    }
                }
                s.piece[i].scan(image,s.c,first,last);
            }
            static void edge(void* cookie,int i,int){
                auto& s=*static_cast<Batch*>(cookie);
                auto* image=i>=2?s.j.b:s.j.a;
                auto& bounds=s.box[i/2];
                int first=i&1?bounds.b:bounds.t-7;
#ifdef __hexagon__
                prefetch(image+first*pitch,pitch,7);
#endif
                int v=i&1?bounds.b:bounds.t;
                for(int k=0;k<7;k++){
                    int y=first+(i&1?6-k:k);
                    if(Bounds::present(image,y,s.c)){v=y+(i&1);break;}
                }
                s.edges[i]=v;
            }
            static void verify(void* cookie,int i,int){
                auto& s=*static_cast<Batch*>(cookie);
                if(i==parts){
                    s.other=companion(s.j,s.c,s.shift);
                    return;
                }
                auto& a=s.box[0];
                const int delta=pitch*s.shift.y+4*s.shift.x;
                int n=(a.b-a.t+7)/8,first=a.t+8*(n*i/parts),last=a.t+8*(n*(i+1)/parts);
                Count out;
                for(int y=first;y<last;y+=8){
#ifdef __hexagon__
                    if(y+8<last){
                        int base=(y+8)*pitch+4*(a.l&~31),len=4*(((a.r+31)&~31)-(a.l&~31));
                        prefetch(s.j.a+base,len,1);prefetch(s.j.b+base,len,1);
                        prefetch(s.j.b+base+delta,len,1);
                    }
#endif
                    for(int x=a.l&~31;x<a.r;x+=32){
                        int o=pitch*y+4*x;
                        uint32_t l=Coats::mask(s.j.a+o,s.c),r=Coats::mask(s.j.b+o+delta,s.c);
                        out.total+=__builtin_popcount(l|r);out.bad+=__builtin_popcount(l^r);
                        out.move+=__builtin_popcount(l^Coats::mask(s.j.b+o,s.c));
                    }
                }
                s.count[i]=out;
            }
        };
        static bool possible(const Job& j,Coats::ColorCount p){
            return j.mode>=70 && p.n>=3 && p.n<64 && (p.value>>24)==255 && varied(j,p.value);
        }
        template<class Run>
        int locate(const Job& j,uint32_t c,Run run){
            Batch s{j,c};
            int rc=run(Batch::scan,&s,2*Batch::parts);
            if(rc)return rc;
            for(int i=0;i<2*Batch::parts;i++)s.box[i/Batch::parts].join(s.piece[i]);
            auto& a=s.box[0];auto& b=s.box[1];
            if(!a.enough() || !b.enough())return 0;
            if((rc=run(Batch::edge,&s,4)))return rc;
            a.t=s.edges[0];a.b=s.edges[1];b.t=s.edges[2];b.b=s.edges[3];
            if(low(a.t,b.t)<32 || high(a.b,b.b)>H-32)return 0;
            int dx=b.l-a.l,dy=b.t-a.t;
            if((!dx && !dy) || high(diff(dx,0),diff(dy,0))>reach ||
               diff(b.r-a.r,dx)>2 || diff(b.b-a.b,dy)>2)return 0;
            s.shift={dx,dy,0};
            if((rc=run(Batch::verify,&s,Batch::parts+1)))return rc;
            int total=0,bad=0,move=0;
            for(auto p:s.count){total+=p.total;bad+=p.bad;move+=p.move;}
            if(total<W*H/4000 || 6*bad>total || 2*move<total)return 0;
            motion=s.shift;
            ink=c;mate=s.other;
            left=low(a.l,b.l);right=high(a.r,b.r);
            top=low(a.t,b.t);bottom=high(a.b,b.b);
            active=true;
            return 0;
        }
        void detect(const Job& j,Coats::ColorCount p){
            if(possible(j,p))locate(j,p.value,[](auto fn,void* context,int n){
                for(int i=n;i-->0;)fn(context,i,0);
                return 0;
            });
        }
        // A second body can use exactly the same colors. If either
        // color gains or loses support in the swept neighborhood, keep
        // the normal renderer for this tile. The 16px halo fits both
        // rolling inputs, even at the largest accepted displacement.
        bool supported(const Job& j,int x,int start,int stop)const{
            const int delta=pitch*motion.y+4*motion.x;
#ifdef __hexagon__
            auto bad=Q6_Q_vcmp_eq_VwVw(Q6_V_vzero(),Q6_V_vsplat_R(1));
#endif
            for(int y=start-reach;y<stop+reach;y+=4)for(int k=-reach;k<=reach;k+=32){
                int o=(y-j.first_row)*pitch+4*(x+k);
#ifdef __hexagon__
                V a=load(j.a+o),b=load(j.b+o+delta);
                auto lost=[&](uint32_t c){return Q6_Q_xor_QQ(Coats::eq(a,c),Coats::eq(b,c));};
                bad=Q6_Q_or_QQ(bad,Q6_Q_or_QQ(lost(ink),lost(mate)));
#else
                for(int i=o;i<o+128;i+=4){
                    auto a=Coats::word(j.a+i),b=Coats::word(j.b+i+delta);
                    if(a!=b && (a==ink || a==mate || b==ink || b==mate))return false;
                }
#endif
            }
#ifdef __hexagon__
            return !Coats::pack(bad);
#else
            return true;
#endif
        }
        void paint(const Job& j,int count,int k) const{
            int row=k/(nx/group),x0=(k%(nx/group))*group*32;
            int y0=high(row*32,top),y1=low(row*32+32,bottom);
            if(y0>=y1 || x0>=right || x0+group*32<=left)return;
            unsigned allowed=0;
            for(int i=0;i<group;i++){
                int x=x0+32*i;
                if(x<right && x+32>left && supported(j,x,y0,y1))allowed|=1u<<i;
            }
            if(!allowed)return;
            for(int n=0;n<count;n++){
                auto p=location<true>(0,phase(j,count,n),motion);
                int l=4*p.ax+pitch*p.ay,r=4*p.bx+pitch*p.by;
                auto* out=j.output(n);
#ifdef __hexagon__
                auto palette=[&](V v){return Q6_Q_or_QQ(Coats::eq(v,ink),Coats::eq(v,mate));};
                for(int x=high(left&~31,x0);x<low(right,x0+group*32);x+=32){
                    if(!(allowed&(1u<<((x-x0)/32))))continue;
                    int lo=high(0,left-x),hi=high(0,x+32-right);
                    auto partial=Foreground::mask_pred((~0u<<lo)&(~0u>>hi));
                    for(int y=y0;y<y1;y++){
                        int o=pitch*(y-j.first_row)+4*x;
                        V c=load(j.a+o+l);
                        V a=load(j.a+o),b=load(j.b+o);
                        auto good=Q6_Q_and_QQn(palette(c),Q6_Q_vcmp_eq_VwVw(a,b));
                        good=Q6_Q_and_QQ(good,Q6_Q_or_QQ(palette(a),palette(b)));
                        good=Q6_Q_and_QQ(good,Q6_Q_vcmp_eq_VwVw(c,load(j.b+o+r)));
                        auto same=[&](int d){
                            auto lq=Q6_Q_vcmp_eq_VwVw(c,load(j.a+o+l+d));
                            auto rq=Q6_Q_vcmp_eq_VwVw(c,load(j.b+o+r+d));
                            return Q6_Q_and_QQ(lq,rq);
                        };
                        if(p.fx)good=Q6_Q_and_QQ(good,same(4));
                        if(p.fy)good=Q6_Q_and_QQ(good,same(pitch));
                        if(p.fx && p.fy)good=Q6_Q_and_QQ(good,same(pitch+4));
                        auto* dst=reinterpret_cast<V*>(out+o);
                        *dst=Q6_V_vmux_QVV(Q6_Q_and_QQ(good,partial),c,*dst);
                    }
                }
#else
                for(int y=y0;y<y1;y++)for(int x=high(left,x0);x<low(right,x0+group*32);x++){
                    if(!(allowed&(1u<<((x-x0)/32))))continue;
                    int o=pitch*(y-j.first_row)+4*x;
                    uint32_t c=Coats::word(j.a+o+l);
                    auto palette=[&](uint32_t q){return q==ink || q==mate;};
                    uint32_t a=Coats::word(j.a+o),b=Coats::word(j.b+o);
                    if(!palette(c) || a==b || (!palette(a) && !palette(b)))continue;
                    auto same=[&](int d){return c==Coats::word(j.a+o+l+d) && c==Coats::word(j.b+o+r+d);};
                    if(!same(0) || (p.fx && !same(4)) || (p.fy && !same(pitch)) ||
                       (p.fx && p.fy && !same(pitch+4)))continue;
                    memcpy(out+o,&c,4);
                }
#endif
            }
        }
    } stencil{};

    struct Fit {
        Sheets& result;
        Job& job;
        int factor;
        Move partial[2*groups];
        Coats::ColorCount prominent{};
        bool possible=false;
        Axis axis[2]{};
        static constexpr int pieces=12;
        bool constant_mask[2*pieces]{};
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
        // For a single flat color spanning the entire screen in one
        // direction, motion along that axis cannot change a pixel.
        // Before ignoring it prove that every row or column really is
        // constant in both masks, including all four image boundaries.
        static void verify_band(void* p,int i,int){
            auto& f=*static_cast<Fit*>(p);
            const auto& expected=f.axis[i&1];
            const auto image=i&1?f.job.b:f.job.a;
            const int start=H*(i/2)/pieces,end=H*(i/2+1)/pieces;
            const uint32_t color=f.prominent.value;
            const bool rows=f.result.front.y!=0;
#ifdef __hexagon__
            V ink=Q6_V_vsplat_R(int(color)),yes=Q6_V_vsplat_R(-1),changed=Q6_V_vzero();
            for(int y=start;y<end;y++){
                const auto row=image+y*pitch;
                if(y+2<end)prefetch(row+2*pitch,pitch,1);
                auto line=Foreground::mask_pred(rows && expected.holds(y)?~0u:0u);
                for(int x=0;x<W;x+=32){
                    auto actual=Q6_Q_vcmp_eq_VwVw(load(row+4*x),ink);
                    auto want=rows?line:Foreground::mask_pred(expected.word[x>>5]);
                    changed=Q6_V_vmux_QVV(Q6_Q_xor_QQ(actual,want),yes,changed);
                }
            }
            for(int k=64;k>=4;k/=2)changed=Q6_V_vor_VV(changed,Q6_V_vror_VR(changed,k));
            f.constant_mask[i]=!Q6_R_vextract_VR(changed,0);
#else
            for(int y=start;y<end;y++)for(int x=0;x<W;x++){
                bool actual=Coats::word(image+y*pitch+4*x)==color;
                if(actual!=expected.holds(rows?y:x))return;
            }
            f.constant_mask[i]=true;
#endif
        }
        Move band_motion(){
            if(job.mode<70 || result.palette || prominent.n<96)return {};
            uint32_t color=prominent.value;
            bool rows=true,columns=true;
            int varied=0;
            for(int k=0;k<16;k++){
                int i=Coats::index(k);
                uint32_t a=Coats::mask(job.a+i,color),b=Coats::mask(job.b+i,color);
                varied+=a!=b;
                if((a && ~a) || (b && ~b))rows=false;
                if(columns && (a!=Coats::mask(job.a+i%pitch,color) ||
                               b!=Coats::mask(job.b+i%pitch,color)))columns=false;
                if(!rows && !columns)return {};
            }
            if(rows==columns || varied<2)return {};
            const int n=rows?H:W,step=rows?pitch:4;
            auto pixel=[&](const uint8_t* image,int i){
                return Coats::word(image+i*step)==color;
            };
            int on=0,different=0,edges=0;
            bool prev=false;
            for(int i=0;i<n;i++){
                bool a=pixel(job.a,i);
                bool b=pixel(job.b,i);
                axis[0].word[i>>5]|=uint32_t(a)<<(i&31);
                axis[1].word[i>>5]|=uint32_t(b)<<(i&31);
                on+=a;
                different+=a!=b;
                edges+=a!=prev;
                prev=a;
            }
            if(5*on<n || 3*on>2*n || 8*different<n || edges<6)return {};
            int best=0;
            for(int d=-radius;d<=radius;d++)if(d){
                int i=high(0,-d),end=low(n,n-d);
                while(i<end){
                    uint32_t mask=~0u>>high(0,i+32-end);
                    if(mask&(axis[0].at(i)^axis[1].at(i+d)))break;
                    i+=32;
                }
                if(i>=end){
                    if(best)return {};
                    best=d;
                }
            }
            if(!best)return {};
            result.bands=true;
            result.window.color=color;
            return rows?Move{0,best,0}:Move{best,0,0};
        }
        static void gate(void* p,int,int){
            auto& f=*static_cast<Fit*>(p);
            f.partial[0].cost=base_error(f.job);
            if(f.job.mode>=48 || (f.job.mode==47 && f.partial[0].cost>60*32*check))
                f.result.palette=f.result.detail.detect(f.job,&f.prominent);
            f.possible=!f.result.palette && Stencil::possible(f.job,f.prominent);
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
                if(!f.result.front.x && !f.result.front.y)f.result.front=f.band_motion();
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
            if(j.mode>=48){
                Coats::ColorCount c{};
                palette=detail.detect(j,&c);
                if(!palette && Stencil::possible(j,c))return stencil.locate(j,c.value,run);
            }
            return 0;
        }
        // Rank aliases identically for all display schedules. Preserve
        // the x4 preference of the independent real-pair estimate.
        Fit fit{*this,j,j.mode>=61?4:j.schedule.span(count),{}};
        int rc=run(Fit::gate,&fit,1);
        if(!rc && fit.possible)rc=stencil.locate(j,fit.prominent.value,run);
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
        rc=run(Fit::final_test,&fit,1);
        if(rc || !active || !bands)return rc;
        // Do not reread the pictures for a rejected backdrop. Before
        // accepting the combined fit, check every pixel of both masks.
        active=false;
        if((rc=run(Fit::verify_band,&fit,2*Fit::pieces)))return rc;
        for(bool valid:fit.constant_mask)if(!valid)return 0;
        if(exact_back)
            membership=new(j.s->camera_storage<Membership>()) Membership{{fit.axis[0],fit.axis[1]}};
        active=true;
        return 0;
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
    inline Tap taps(const uint8_t* a,const uint8_t* b,int x,int z,int part,bool far)const{
        auto read=[](const uint8_t* p,int pos){
            if constexpr(Fast)return load(p+pos*4);
            return strip(p,pos,0);
        };
        // The exact mask remains authoritative even when its matching
        // foreground tap would be outside the other source picture.
        auto hidden=[&](V v,int p){
            V match=bands?Q6_V_vsplat_R(int(window.color)):read(b,p);
            return Q6_Q_vcmp_eq_VwVw(v,match);
        };
        V l=read(a,x);
        auto m=hidden(l,z);
        if constexpr(X){
            V r=read(a,x+1);
            auto n=hidden(r,z+1);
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
            if constexpr(!Fast)if(bands){
                // At a clipped edge only one source may show the stripe.
                // Its exact membership is enough when the perpendicular
                // motion is unique across both pictures.
                uint32_t inside=(~0u<<high(0,-m.ax))&(~0u>>high(0,m.ax+32-W));
                if(unsigned(y+j.first_row+m.ay)>=H)inside=0;
                auto visible=Q6_V_vmux_QVV(Foreground::mask_pred(inside),c,d);
                auto marked=Q6_Q_vcmp_eq_VwVw(visible,Q6_V_vsplat_R(int(window.color)));
                predicted=Q6_V_vmux_QVV(marked,visible,predicted);
            }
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
    // A moving stripe can hide the same background point in *both*
    // sources but leave it uncovered now. Only on exact integer motion
    // try the nearest observed rows or columns on opposite sides. Never
    // rely on width, color or periodicity of a particular pattern.
    void bridge(const Job& j,int x,int start,int stop,int k,Sample m,Sample u)const{
        if(u.fx || u.fy)return;
        const bool rows=front.y!=0;
        constexpr int reach=4;
        const int side=rows?0:reach,top=rows?reach:0;
        auto fits=[&](int ax,int ay){
            return ax>=side && ax+32+side<=W && start+ay>=top && stop+ay+top+j.first_row<=H;
        };
        if(!fits(m.ax,m.ay) || !fits(m.bx,m.by) || !fits(u.ax,u.ay) || !fits(u.bx,u.by))return;
        // Test a whole vector of columns or a whole block of rows
        // with the already verified mask. Avoid scalar reads from the
        // source planes, especially across a pitched local window.
        const int step=rows?pitch:4,count=rows?stop-start:32;
        auto origin=[&](int ax,int ay){return rows?j.first_row+start+ay:ax;};
        int ua=origin(u.ax,u.ay),ub=origin(u.bx,u.by);
        const auto& left=membership->image[0];
        const auto& right=membership->image[1];
        uint32_t both=left.at(ua)&right.at(ub);
        if(!both)return;
        uint32_t face=left.at(origin(m.ax,m.ay))|right.at(origin(m.bx,m.by));
        uint32_t candidates=both&~face&(~0u>>(32-count));
        for(;candidates;candidates&=candidates-1){
            int i=__builtin_ctz(candidates);
            int base=start*pitch+i*step;
            auto neighbor=[&](int sign)->const uint8_t*{
                for(int d=1;d<=reach;d++){
                    int offset=d*sign;
                    bool a=left.holds(ua+i+offset),b=right.holds(ub+i+offset);
                    if(a!=b){
                        int shift=base+offset*step;
                        return a?j.b+(shift+4*u.bx+pitch*u.by):j.a+(shift+4*u.ax+pitch*u.ay);
                    }
                    if(!a)break;
                }
                return nullptr;
            };
            auto one=neighbor(-1),two=neighbor(1);
            if(!one || !two)continue;
            int at=base+4*x;
#ifdef __hexagon__
            if(rows){
                V p=load(j.a+at),q=load(j.b+at);
                auto fixed=Q6_Q_and_QQn(Q6_Q_vcmp_eq_VwVw(p,q),
                                         Q6_Q_vcmp_eq_VwVw(p,Q6_V_vsplat_R(int(window.color))));
                auto dst=reinterpret_cast<V*>(j.output(k)+at);
                *dst=Q6_V_vmux_QVV(fixed,*dst,mean(load(one),load(two)));
                continue;
            }
#endif
            int stride=rows?4:pitch;
            for(int z=0;z<(rows?32:stop-start);z++){
                int pos=at+z*stride;
                auto old=Coats::word(j.a+pos);
                if(old!=window.color && old==Coats::word(j.b+pos))continue;
                for(int c=0;c<4;c++)j.output(k)[pos+c]=uint8_t(avg(one[z*stride+c],two[z*stride+c]));
            }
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
        // A rolling window pads to a full plane with the final scanline.
        // Those pixels are safe taps, but they are not observations of a
        // stripe below the picture. Route that group through the clip test.
        int last=stop+(bands?j.first_row:0);
        if(inside(m,y0,last) && inside(f,y0,stop) && inside(projected,y0,stop) &&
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
                if(bands){
                    bool first=unsigned(m.ax+i)<W && unsigned(y+j.first_row+m.ay)<H;
                    auto visible=first?a:b;
                    if(Coats::word(visible)==window.color){
                        memcpy(dst+4*i,visible,4);
                        continue;
                    }
                }
                auto l=fetch(j.a,u.ax,y+u.ay),r=fetch(j.b,u.bx,y+u.by);
                auto hidden=[&](const uint8_t* p,const uint8_t* q){
                    return bands?Coats::word(p)==window.color:!error(p,q);
                };
                bool left=hidden(l,fetch(j.b,u.ax+front.x,y+u.ay+front.y));
                bool right=hidden(r,fetch(j.a,u.bx-front.x,y+u.by-front.y));
                bool smooth=f.fx||f.fy;
                for(int v=0;v<=int(f.fy!=0);v++)for(int h=0;h<=int(f.fx!=0);h++){
                    int z=f.ax+h,s=y+f.ay+v,o=f.bx+h,w=y+f.by+v;
                    if(hidden(fetch(j.a,z,s),fetch(j.b,z+front.x,s+front.y)) ||
                       hidden(fetch(j.b,o,w),fetch(j.a,o-front.x,w-front.y)))smooth=false;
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
        if(membership){
            auto layer=location<true>(x,t,front);
            if(!layer.fx && !layer.fy)bridge(j,x,y0,stop,k,m,f);
        }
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
