// A screen-wide, integer translation hypothesis for crisp scrolling.
// Repeated colors can match both in place and after a shift. Resolve
// that tie using the motion of the two unshifted endpoints.
#pragma once
#include "sheets.h"
#include "project.h"
#include "scroll_layer.h"

namespace zr::adaptive {
struct Scroll {
    ScrollLayer layer{};
    int dx=0,dy=0;
    bool active=false,hold_edge[2]{};

    // Refine up to two coarse clusters. In mode 61 first try every
    // integer displacement, even if the coarse field is ambiguous.
    struct Search {
        const Job& j;
        int factor;
        Move seed[2]{};
        static constexpr int limit=192+8,vertical=64+8;
        static_assert(W>2*limit+32 && H>2*vertical);
        bool candidates(){
            constexpr int cols=49,rows=17;
            unsigned short hits[rows][cols]{};
            int count=0,peak=0;
            for(int y=0;y<ny;y+=2)for(int i=y/2%2;i<nx;i+=2){
                auto v=j.s->coarse[y][i];
                if(!v.x && !v.y)continue;
                int x=v.x/8+24,r=v.y/8+8;
                if(unsigned(x)>=cols || unsigned(r)>=rows)continue;
                peak=high(peak,++hits[r][x]);count++;
            }
            if(count<20 || peak<8 || peak*14<count)return false;
            for(int y=0;y<rows;y++)for(int x=0;x<cols;x++)if(hits[y][x]){
                int z=4*hits[y][x];
                if(x)z+=2*hits[y][x-1];
                if(x+1<cols)z+=2*hits[y][x+1];
                if(y)z+=2*hits[y-1][x];
                if(y+1<rows)z+=2*hits[y+1][x];
                if(z<=seed[1].cost)continue;
                Move m{8*(x-24),8*(y-8),z};
                if(z>seed[0].cost){seed[1]=seed[0];seed[0]=m;}
                else seed[1]=m;
            }
            if(3*seed[1].cost<count)seed[1]={};
            return seed[0].cost>=count*2/5;
        }
        static constexpr int probe(int k){
            return (88+(157*k+29)%(H-176))*pitch+(216+(347*k+89)%(W-464))*4;
        }
        int score(int d)const{
#ifdef __hexagon__
            V sum=Q6_V_vzero(),cap=Q6_V_vsplat_R(96);
            for(int k=0;k<10;k++){
                int p=probe(k);
                V e=sad(load(j.a+p),load(j.b+(p+d)));
                sum=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_gt_VwVw(e,Q6_V_vzero()),
                       add(sum,Q6_Vw_vmin_VwVw(e,cap)),cap);
            }
            return Sheets::total(sum);
#else
            int sum=0;
            for(int k=0;k<10;k++)for(int s=0;s<128;s+=4){
                int p=probe(k)+s;
                int e=Sheets::error(j.a+p,j.b+(p+d));
                if(e)sum+=low(e,96)+96;
            }
            return sum;
#endif
        }
        // Disjoint sampling pattern, including the edges of the common
        // field. Compare against staying still at alternating endpoints.
        bool edge[2]{},sparse=false;
        ScrollLayer* layer=nullptr;
        bool verify(int dx,int dy){
            constexpr int samples=192,n=32*samples;
            int e=dx*4+dy*pitch;
#ifdef __hexagon__
            V sum{},still{},wins{},hard{},exact{},fixed{},marks[2]{};
            V one=Q6_V_vsplat_R(1),cap=Q6_V_vsplat_R(96);
#else
            int sum=0,still=0,wins=0,hard=0,exact=0,fixed=0,marks[2]{};
#endif
            for(int k=0;k<samples;k++){
                int x=k%16,y=k/16;
                int ix=W-32-diff(dx,0),iy=H-1-diff(dy,0);
                int u=high(0,-dx)+x*ix/15+(x&&x<15?(13*k+7*y)%43-21:0);
                int v=high(0,-dy)+y*iy/11+(y&&y<11?(11*k+3*x)%35-17:0);
                int p=u*4+v*pitch;
                bool side=(x+y)&1;
#ifdef __hexagon__
                V a=load(j.a+p),b=load(j.b+(p+e));
                V z=side?sad(load(j.a+(p+e)),b):sad(a,load(j.b+p));
                V t=sad(a,b);
                sum=add(sum,Q6_Vw_vmin_VwVw(t,cap));
                still=add(still,Q6_Vw_vmin_VwVw(z,cap));
                wins=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_gt_VwVw(z,add(t,Q6_V_vsplat_R(8))),wins,one);
                exact=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_eq_VwVw(a,b),exact,one);
                auto same=Q6_Q_vcmp_eq_VwVw(z,Q6_V_vzero());
                fixed=Q6_Vw_condacc_QVwVw(same,fixed,one);
                auto mismatch=Q6_Q_vcmp_gt_VwVw(t,Q6_V_vsplat_R(20));
                marks[y/6]=Q6_Vw_condacc_QVwVw(Q6_Q_and_QQ(same,mismatch),marks[y/6],one);
                hard=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_gt_VwVw(t,Q6_V_vsplat_R(63)),hard,one);
#else
                for(int i=p;i<p+128;i+=4){
                    int c=i+(side?e:0);
                    int z=Sheets::error(j.a+c,j.b+c),t=Sheets::error(j.a+i,j.b+(i+e));
                    sum+=low(t,96);still+=low(z,96);
                    wins+=t+8<z;hard+=t>=64;exact+=!t;
                    fixed+=!z;marks[y/6]+=!z && t>20;
                }
#endif
            }
            auto total=[](auto q){
#ifdef __hexagon__
                return Sheets::total(q);
#else
                return q;
#endif
            };
            // A diagonal pan can put both witnesses outside the
            // picture at a corner. An exact stationary match there is
            // compelling if the palette rarely repeats or other fixed
            // pixels on that side contradicted the displacement.
            // A fixed panel must not freeze the opposite corner.
            sparse=total(fixed)*32<n;
            for(int i=0;i<2;i++)edge[i]=j.mode>=61 && (sparse || total(marks[i])>=8);
            return total(wins)>n/30 && total(still)>4*n && total(exact)*100>=n*95 &&
                   total(hard)*25<n && total(sum)*8<total(still);
        }
        // Endpoint motion belongs to the real pair. The display phases
        // do not narrow this search. First locate exact color matches.
        // On small palettes this often returns hundreds of ties, so
        // check the surrounding texture before storing a candidate.
        // One of four neighborhoods may be hidden by a moving object.
        static constexpr int offsets[]={0,11*4+7*pitch,-15*4+13*pitch,
                                         27*4-11*pitch,4*4-14*pitch,17*4+15*pitch};
        static constexpr int parts=8,rows=vertical*2+1;
        struct Found { int n; struct { int x,y; uint32_t bits; } group[8]; };
        int at[4]{};
        Found hits[parts]{};
        bool anchors(){
            // probe() leaves 216 pixels on the left, 248 on the right
            // and 88 rows at either end. Include the last full vector
            // starting at x=184 plus a 27 pixel texture probe.
            static_assert(limit+15<=216 && limit+31+17<=248 && vertical+15<=88);
            int n=0;
            for(int k=0;k<10;k++){
                int p=probe(k);
                if(!memcmp(j.a+p,j.b+p,128))continue;
                at[n++]=p;
                if(n==4)return true;
            }
            return false;
        }
        template<bool texture>
        uint32_t vote(int d)const{
            auto test=[&](int p){
                auto equal=[&](int loc){
                    auto color=Coats::word(j.a+loc);
#ifdef __hexagon__
                    return Coats::eq(load(j.b+(loc+d)),color);
#else
                    return Coats::mask(j.b+(loc+d),color);
#endif
                };
                auto ok=equal(p);
                if constexpr(texture){
                    for(int k=1;k<6;k++){
#ifdef __hexagon__
                        ok=Q6_Q_and_QQ(ok,equal(p+offsets[k]));
#else
                        ok&=equal(p+offsets[k]);
                        if(!ok)break;
#endif
                    }
                }
                return ok;
            };
            auto a=test(at[0]),b=test(at[1]),c=test(at[2]),e=test(at[3]);
#ifdef __hexagon__
            auto first=Q6_Q_and_QQ(Q6_Q_and_QQ(a,b),Q6_Q_or_QQ(c,e));
            auto second=Q6_Q_and_QQ(Q6_Q_and_QQ(c,e),Q6_Q_or_QQ(a,b));
            return Coats::pack(Q6_Q_or_QQ(first,second));
#else
            return (a&b&(c|e))|(c&e&(a|b));
#endif
        }
        static void locate(void* context,int part,int){
            auto& s=*static_cast<Search*>(context);
            auto& out=s.hits[part];
            for(int i=rows*part/parts;i<rows*(part+1)/parts;i++){
                int y=i%2?-(i+1)/2:i/2;
                for(int x=-limit;x<=limit;x+=32){
                    int at=4*x+pitch*y;
                    uint32_t bits=s.vote<false>(at);
                    if(!bits)continue;
                    bits=s.vote<true>(at);
                    if(!bits)continue;
                    out.group[out.n++]={x,y,bits};
                    if(out.n==8)return;
                }
            }
        }
        bool precise=false;
        bool rigid(){
            Move choices[48];
            int n=0,least=1<<28;
            for(auto& part:hits)for(int g=0;g<part.n && n<48;g++){
                auto group=part.group[g];
                for(auto bits=group.bits;bits && n<48;bits&=bits-1){
                    int x=group.x+__builtin_ctz(bits),y=group.y;
                    if(x>limit || (!x && !y))continue;
                    int cost=score(x*4+y*pitch);
                    least=low(least,cost);
                    choices[n++]={x,y,cost};
                }
            }
            int shortest=1<<28;
            // A repeating tile map can have several exact explanations.
            // Prefer the shorter one within the cost of a small occluder.
            for(int i=0;i<n;i++)if(choices[i].cost<=least+2200){
                int len=diff(choices[i].x,0)+diff(choices[i].y,0);
                if(len<shortest){best=choices[i];shortest=len;}
            }
            if(best.cost<30000){
                if(verify(best.x,best.y))return true;
                // A shorter neighbor can look plausible on a few flat
                // samples. Give the strongest other match one check on
                // the independent grid, including exact ties.
                Move other{0,0,1<<28};
                for(int i=0;i<n;i++){
                    auto v=choices[i];
                    if(v.cost>least+2200 || (v.x==best.x && v.y==best.y))continue;
                    if(v.cost<other.cost || (v.cost==other.cost &&
                       diff(v.x,0)+diff(v.y,0)<diff(other.x,0)+diff(other.y,0)))other=v;
                }
                if(other.cost<30000 && verify(other.x,other.y)){best=other;return true;}
            }
            best={0,0,1<<28};
            return false;
        }
        bool clustered=false;
        Move best{0,0,1<<28};
        static void match(void* context){
            auto& s=*static_cast<Search*>(context);
            if(s.precise && s.rigid())return;
            if(!s.clustered){s.best={};return;}
            auto& b=s.best;
            for(auto v:s.seed){
                if(!v.cost || b.cost<7000)break;
                for(int y=v.y-8;y<=v.y+8;y++)if(y%s.factor==0)
                    for(int x=v.x-8;x<=v.x+8;x++)if(x%s.factor==0 && (x||y)){
                        int cost=s.score(4*x+y*pitch)+diff(x,0)+diff(y,0);
                        if(cost<b.cost)b={x,y,cost};
                    }
            }
            if(b.cost>=30000 || !s.verify(b.x,b.y))b={};
        }
        static void task(void* context,int,int){
            auto& s=*static_cast<Search*>(context);
            match(context);
            if(!s.layer || !(s.best.x || s.best.y))return;
            if(s.sparse)s.layer->find(s.j,s.best.x,s.best.y);
            else if(ScrollLayer::lateral(s.best.x,s.best.y))s.layer->fit_pan(s.j,s.best.x);
        }
    };
    template<class Run>
    int find(const Job& j,int count,Run run){
        *this={};
        // Keep the original fallback in agreement with the reference
        // endpoint producer, which historically requests x4.
        Search scan{j,j.mode>=61?4:j.schedule.span(count)};
        if(j.mode>=71 && count==1 && phase(j,1,0)==2)scan.layer=&layer;
        scan.clustered=scan.candidates();
        scan.precise=j.mode>=61 && scan.anchors();
        if(!scan.clustered && !scan.precise)return 0;
        if(scan.precise){
            int rc=run(Search::locate,&scan,Search::parts);
            if(rc)return rc;
            if(!scan.clustered){
                bool any=false;
                for(auto& part:scan.hits)any|=part.n!=0;
                if(!any)return 0;
            }
        }
        int rc=run(Search::task,&scan,1);
        if(rc)return rc;
        dx=scan.best.x;dy=scan.best.y;active=dx||dy;
        for(int i=0;i<2;i++)hold_edge[i]=scan.edge[i];
        return 0;
    }
    void draw(const Job& window,const Job* source,int count,int k)const{
        using Tap=Project::Offset;
        int first=32*(k/(nx/group)),end=low(H,first+32);
        int x0=32*group*(k%(nx/group));
        // A witness can look farther than an interpolated tap. Fall back
        // to the mapped originals for all taps of an incomplete band.
        int reach=diff(dy,0);
        bool outside=(window.first_row && first-reach<window.first_row) ||
                     (window.first_row+Project::window_rows<H &&
                      end+reach>window.first_row+Project::window_rows);
        const Job& j=source && outside?*source:window;
        int last=H-1-j.first_row,span=j.schedule.span(count);
        int tx[outputs],ty[outputs];
        for(int slot=0;slot<count;slot++){
            int step=j.schedule.step(slot);
            tx[slot]=phase_math::nearest(step*dx,span);
            ty[slot]=phase_math::nearest(step*dy,span);
        }
        for(int x=x0;x<x0+32*group;x+=32){
            Tap back{x,-dx*16,-dy*16},ahead{x,dx*16,dy*16};
            for(int y=first-j.first_row;y<end-j.first_row;y++){
                int loc=y*pitch+x*4;
                bool anchored=hold_edge[(y+j.first_row)>=H/2];
#ifdef __hexagon__
                V a=load(j.a+loc),b=load(j.b+loc),z=sad(a,b),zero=Q6_V_vzero();
                V miss=Q6_V_vsplat_R(2048);
                V d1=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(ahead.visible(y,last),zero),
                                   miss,sad(a,ahead.read(j.b,y,last)));
                V d2=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(back.visible(y,last),zero),
                                   miss,sad(b,back.read(j.a,y,last)));
                V gap=Q6_Vw_vmin_VwVw(d1,d2);
                auto absent=Q6_Q_vcmp_eq_VwVw(gap,miss);
                gap=Q6_V_vmux_QVV(absent,zero,gap);
                auto unsupported=Q6_Q_vcmp_gt_VwVw(gap,zero);
                // A single coincident color is weak evidence on a
                // small palette. Either available witness can disprove
                // the shift at an exactly stationary pixel.
                if(j.mode>=61){
                    V l=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(d1,miss),zero,d1);
                    V r=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(d2,miss),zero,d2);
                    unsupported=Q6_Q_vcmp_gt_VwVw(Q6_Vw_vmax_VwVw(l,r),zero);
                    if(anchored)unsupported=Q6_Q_or_QQ(unsupported,absent);
                }
                auto fixed=Q6_Q_vcmp_eq_VwVw(a,b);
                auto close=Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(21),z),
                     Q6_Q_vcmp_gt_VwVw(gap,add(add(z,Q6_Vw_vasl_VwR(z,2)),Q6_V_vsplat_R(24))));
#else
                int e=4*dx+dy*pitch;
#endif
                for(int slot=0;slot<count;slot++){
                    int t=phase(j,count,slot);
                    Tap left{x,-tx[slot]*16,-ty[slot]*16};
                    Tap right{x,(dx-tx[slot])*16,(dy-ty[slot])*16};
                    auto out=j.output(slot)+loc;
#ifdef __hexagon__
                    V p=left.read(j.a,y,last),q=right.read(j.b,y,last);
                    auto noA=Q6_Q_vcmp_eq_VwVw(left.visible(y,last),zero);
                    auto noB=Q6_Q_vcmp_eq_VwVw(right.visible(y,last),zero);
                    V l=Q6_V_vmux_QVV(noA,q,p),r=Q6_V_vmux_QVV(noB,p,q);
                    auto conflict=Q6_Q_not_Q(Q6_Q_vcmp_eq_VwVw(l,r));
                    auto hold=Q6_Q_and_QQ(fixed,Q6_Q_or_QQ(conflict,unsupported));
                    hold=Q6_Q_or_QQ(hold,Q6_Q_or_QQ(close,Q6_Q_and_QQ(noA,noB)));
                    *reinterpret_cast<V*>(out)=lerp(Q6_V_vmux_QVV(hold,a,l),Q6_V_vmux_QVV(hold,b,r),t);
#else
                    for(int i=0;i<32;i++){
                        auto a=j.a+(loc+4*i),b=j.b+(loc+4*i);
                        int d1=ahead.visible(y,last,i)?Sheets::error(a,b+e):2048;
                        int d2=back.visible(y,last,i)?Sheets::error(b,a-e):2048;
                        int gap=low(d1,d2);
                        bool absent=gap==2048;
                        if(absent)gap=0;
                        bool off=gap!=0;
                        if(j.mode>=61)
                            off=(d1!=2048 && d1) || (d2!=2048 && d2) || (absent && anchored);
                        int z=Sheets::error(a,b);
                        int d=4*tx[slot]+pitch*ty[slot];
                        bool p=left.visible(y,last,i),q=right.visible(y,last,i);
                        auto l=p?a-d:a,r=q?b+(e-d):b;
                        bool hold=(!p&&!q) || (!z && (off || (p&&q&&Sheets::error(l,r)))) ||
                                  (z<=20 && gap>5*z+24);
                        for(int c=0;c<4;c++)out[4*i+c]=hold?lerp(a[c],b[c],t):
                                                  p&&q?lerp(l[c],r[c],t):p?l[c]:r[c];
                    }
#endif
                }
            }
            if(layer.active && (layer.mask[first/32]>>(x/32)&1)){
                auto dst=j.output(0)+(first-j.first_row)*pitch+x*4;
                if(layer.parallax)layer.paint_pan(j,dx,x,first,end,dst);
                else layer.patch(source?*source:j,dx,dy,x,first,end,dst);
            }
        }
    }
};
} // namespace zr::adaptive
