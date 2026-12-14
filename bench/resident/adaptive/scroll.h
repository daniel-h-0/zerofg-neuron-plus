// A screen-wide, integer translation hypothesis for crisp scrolling.
// Repeated colors can match both in place and after a shift. Resolve
// that tie using the motion of the two unshifted endpoints.
#pragma once
#include "sheets.h"
#include "project.h"

namespace zr::adaptive {
struct Scroll {
    int dx=0,dy=0;
    bool active=false;

    // Refine the strongest coarse cluster, keeping an alternate for
    // periodic tile maps. Every output must land on an integer pixel.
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
        bool verify(int dx,int dy)const{
            constexpr int samples=192,n=32*samples;
            int e=dx*4+dy*pitch;
#ifdef __hexagon__
            V sum{},still{},wins{},hard{},exact{};
            V one=Q6_V_vsplat_R(1),cap=Q6_V_vsplat_R(96);
#else
            int sum=0,still=0,wins=0,hard=0,exact=0;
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
                hard=Q6_Vw_condacc_QVwVw(Q6_Q_vcmp_gt_VwVw(t,Q6_V_vsplat_R(63)),hard,one);
#else
                for(int i=p;i<p+128;i+=4){
                    int c=i+(side?e:0);
                    int z=Sheets::error(j.a+c,j.b+c),t=Sheets::error(j.a+i,j.b+(i+e));
                    sum+=low(t,96);still+=low(z,96);
                    wins+=t+8<z;hard+=t>=64;exact+=!t;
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
            return total(wins)>n/30 && total(still)>4*n && total(exact)*100>=n*95 &&
                   total(hard)*25<n && total(sum)*8<total(still);
        }
        Move best{0,0,1<<28};
        static void task(void* context,int,int){
            auto& s=*static_cast<Search*>(context);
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
    };
    template<class Run>
    int find(const Job& j,int count,Run run){
        *this={};
        Search scan{j,j.schedule.span(count)};
        if(!scan.candidates())return 0;
        int rc=run(Search::task,&scan,1);
        if(rc)return rc;
        dx=scan.best.x;dy=scan.best.y;active=dx||dy;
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
        int last=H-1-j.first_row,span=j.schedule.span(count),ux=dx/span,uy=dy/span;
        for(int x=x0;x<x0+32*group;x+=32){
            Tap back{x,-dx*16,-dy*16},ahead{x,dx*16,dy*16};
            for(int y=first-j.first_row;y<end-j.first_row;y++){
                int loc=y*pitch+x*4;
#ifdef __hexagon__
                V a=load(j.a+loc),b=load(j.b+loc),z=sad(a,b),zero=Q6_V_vzero();
                V miss=Q6_V_vsplat_R(2048);
                V d1=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(ahead.visible(y,last),zero),
                                   miss,sad(a,ahead.read(j.b,y,last)));
                V d2=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(back.visible(y,last),zero),
                                   miss,sad(b,back.read(j.a,y,last)));
                V gap=Q6_Vw_vmin_VwVw(d1,d2);
                // At a diagonal corner both witnesses may be outside.
                // Missing evidence alone must not freeze a visible tap.
                gap=Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(gap,miss),zero,gap);
                auto unsupported=Q6_Q_vcmp_gt_VwVw(gap,zero);
                auto fixed=Q6_Q_vcmp_eq_VwVw(a,b);
                auto close=Q6_Q_and_QQ(Q6_Q_vcmp_gt_VwVw(Q6_V_vsplat_R(21),z),
                     Q6_Q_vcmp_gt_VwVw(gap,add(add(z,Q6_Vw_vasl_VwR(z,2)),Q6_V_vsplat_R(24))));
#else
                int e=4*dx+dy*pitch;
#endif
                for(int slot=0;slot<count;slot++){
                    int t=phase(j,count,slot);
                    int step=j.schedule.step(slot);
                    Tap left{x,-ux*16*step,-uy*16*step};
                    Tap right{x,ux*16*(span-step),uy*16*(span-step)};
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
                        int gap=low(ahead.visible(y,last,i)?Sheets::error(a,b+e):2048,
                                    back.visible(y,last,i)?Sheets::error(b,a-e):2048);
                        if(gap==2048)gap=0;
                        int z=Sheets::error(a,b);
                        int d=step*(4*ux+pitch*uy);
                        bool p=left.visible(y,last,i),q=right.visible(y,last,i);
                        auto l=p?a-d:a,r=q?b+(e-d):b;
                        // One matching endpoint trajectory is sufficient
                        // to break a perfect tie in favor of scrolling.
                        bool hold=(!p&&!q) || (!z && (gap || (p&&q&&Sheets::error(l,r)))) ||
                                  (z<=20 && gap>5*z+24);
                        for(int c=0;c<4;c++)out[4*i+c]=hold?lerp(a[c],b[c],t):
                                                  p&&q?lerp(l[c],r[c],t):p?l[c]:r[c];
                    }
#endif
                }
            }
        }
    }
};
} // namespace zr::adaptive
