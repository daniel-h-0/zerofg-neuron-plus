// Verify a weak pair before resetting interpolation and shared history.
// No output pixels, timestamps or past predictions participate.
#pragma once
#include "transition.h"

namespace zr::adaptive {
struct Scene {
    const State& state;
    const Eighth& a;
    const Eighth& b;
    static constexpr int cells=nx*ny;
    int good=0;
    bool flash=false,blank=false;

    // Texture can be similar on opposite sides of a cut. Check whether
    // the local vectors also predict the direction of brightness changes.
    // Compare both ways and ignore centers that stayed fixed on screen.
    bool compatible()const{
        int agree=0,total=0;
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            int i=4*x+1,j=4*y+1;
            if(i<3 || i>=ew-3 || j<3 || j>=eh-3)continue;
            Move m=state.fine[y][x];
            auto add=[&](const Eighth& src,const Eighth& dst,int dx,int dy){
                int u=i+((dx+4)>>3),v=j+((dy+4)>>3);
                if(u<3 || u>=ew-3 || v<3 || v>=eh-3)return;
                auto p=src.row(j),q=dst.row(v);
                if(diff(p[i],dst.row(j)[i])<=4 || diff(q[u],src.row(v)[u])<=4)return;
                agree+=(p[i+1]-p[i-1])*(q[u+1]-q[u-1])>0;
                agree+=(src.row(j+1)[i]-src.row(j-1)[i])*(dst.row(v+1)[u]-dst.row(v-1)[u])>0;
                total+=2;
            };
            add(a,b,m.x,m.y);
            add(b,a,-m.x,-m.y);
        }
        return total<cells/2 || 2*agree>=total;
    }
    // A fade can leave only a handful of luma levels. Keep it when
    // signed changes between neighboring samples still line up over
    // the image. A black frame has no such evidence.
    bool fading()const{
        int xx=0,xy=0,yy=0,active=0;
        for(int y=5;y<eh;y+=4)for(int x=5;x<ew;x+=4){
            auto add=[&](int u,int v){
                xx+=u*u;xy+=u*v;yy+=v*v;
                active+=u && v;
            };
            int p=a.row(y)[x],q=b.row(y)[x];
            add(p-a.row(y)[x-4],q-b.row(y)[x-4]);
            add(p-a.row(y-4)[x],q-b.row(y-4)[x]);
        }
        return active>=cells/4 && xy>0 && 4LL*xy*xy>=3LL*xx*yy;
    }
    bool suspect(){
        int rough=0,fine=0;
        good=0;
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            rough+=state.coarse[y][x].cost;
            int d=state.fine[y][x].cost;
            fine+=d;good+=d<18*384;
        }
        if(rough<6*64*cells || fine<8*384*cells)return false;
        // A high-error flash can defeat every tile. At lower error,
        // coherent local motion or one large pan is a reason to keep it.
        int supported=0,hits=0,near=0,vx=0,vy=0,matched=0;
        for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
            Move p=state.fine[y][x];
            int votes=0,links=0;
            for(int j=high(0,y-1);j<=low(ny-1,y+1);j++)
                for(int i=high(0,x-1);i<=low(nx-1,x+1);i++){
                    int d=distance(p,state.fine[j][i]);
                    votes+=d<=3;links+=d<=12;
                }
            vx+=p.x;vy+=p.y;
            // Do not count matching black bars as background evidence.
            int left=a.row(4*y+1)[4*x+1],right=b.row(4*y+1)[4*x+1];
            // Require both low absolute error and error below about a
            // quarter of local brightness. A close object can cover
            // the center of the search while the outer tiles agree.
            matched+=p.cost<14*384 && p.cost<48*(left+right+8);
            if(left>=4 || right>=4){
                supported+=votes>=3;
                hits+=votes>=3 && p.cost<14*384;
                near+=links-1;
            }
            if(x==nx-1 && (2*supported>=cells || 5*hits>=cells))return false;
        }
        if(fine<21*384*cells && (2*near>=3*cells ||
           int64_t(vx)*vx+int64_t(vy)*vy>=48LL*48*cells*cells))return false;

        int delta=0,total=0,white_a=0,white_b=0,seen=0;
        int min_a=255,min_b=255,max_a=0,max_b=0;
        for(int y=1;y<eh;y+=4)for(int x=1;x<ew;x+=4){
            int p=a.row(y)[x],q=b.row(y)[x];
            delta+=p-q;total+=diff(p,q);
            white_a+=p>=249;white_b+=q>=249;seen++;
            min_a=low(min_a,p);max_a=high(max_a,p);
            min_b=low(min_b,q);max_b=high(max_b,q);
        }
        blank=low(max_a-min_a,max_b-min_b)<16;
        flash=8*diff(delta,0)>=7*total;
        if(blank)return !fading();
        if(flash && 3*high(white_a,white_b)>seen)return false;
        bool weak=fine<21*384*cells && 25*near>=32*cells;
        bool similar=!flash && good*5>=cells*3 && 3*matched>=cells;
        return !(weak || similar) || !compatible();
    }
    struct Dot {
        int xx=0,yy=0,xy=0;
        float num()const{return xy>0?float(xy)*xy:0;}
        float den(int n)const{return float(xx+n*192)*float(yy+n*192);}
        float score(int n)const{return num()/den(n);}
        bool better(Dot d)const{return num()*d.den(8)>d.num()*den(8);}
        Dot operator+(Dot d)const{return {xx+d.xx,yy+d.yy,xy+d.xy};}
    };
    struct Direction {
        Dot h{},v{};
        Dot value(int k)const{return k?h+v:h;}
    };
    // Compare two signed derivatives. Exclude strong edges fixed on
    // screen at either endpoint. In the final wide check, limit a
    // derivative by how much that edge changed between real frames.
#ifdef __hexagon__
    struct Sums {
        V xx{},yy{},xy{};
        void add_sample(V u,V v){
            xx=Q6_Vw_vrmpyacc_VwVbVb(xx,u,u);
            yy=Q6_Vw_vrmpyacc_VwVbVb(yy,v,v);
            xy=Q6_Vw_vrmpyacc_VwVbVb(xy,u,v);
        }
        static int reduce(V x){
            for(int d=64;d>=4;d/=2)x=add(x,Q6_V_vror_VR(x,d));
            return Q6_R_vextract_VR(x,0);
        }
        Dot total()const{return {reduce(xx),reduce(yy),reduce(xy)};}
    };
    struct Edge {
        V magnitude,change;
        HVX_VectorPred sign,valid;
        Edge(V p,V q,V u,V v){
            magnitude=Q6_Vub_vabsdiff_VubVub(p,q);
            V other=Q6_Vub_vabsdiff_VubVub(u,v);
            sign=Q6_Q_vcmp_gt_VubVub(p,q);
            HVX_VectorPred opposite=Q6_Q_xor_QQ(sign,Q6_Q_vcmp_gt_VubVub(u,v));
            change=Q6_V_vmux_QVV(opposite,Q6_Vub_vadd_VubVub_sat(magnitude,other),
                                         Q6_Vub_vabsdiff_VubVub(magnitude,other));
            V peak=Q6_Vub_vmax_VubVub(magnitude,other);
            V triple=Q6_Vub_vadd_VubVub_sat(change,Q6_Vub_vadd_VubVub_sat(change,change));
            valid=Q6_Q_not_Q(Q6_Q_vcmp_gt_VubVub(peak,Q6_Vub_vmax_VubVub(triple,Q6_V_vsplat_R(0x08080808))));
        }
        V clamp(V limit)const{
            V r=Q6_Vub_vmin_VubVub(magnitude,limit);
            return Q6_V_vmux_QVV(sign,r,Q6_Vb_vsub_VbVb(Q6_V_vzero(),r));
        }
    };
#endif
    template<int rows,int phase,int r,bool relative=false>
    Direction match(int dx,int dy)const{
        constexpr int border=eh/6;
        static_assert(border>=9+r && 2*rows*128*16*16<0x7fffffff);
        int x0=ew/2-64-(dx>>1),x1=x0+dx;
        int first=high(0,r-low(x0,x1)),last=low(128,ew-r-high(x0,x1));
#ifdef __hexagon__
        Sums h{},v{};
        auto range=Q6_Q_and_QQ(last<128?Q6_Q_vsetq_R(last):Q6_Q_vcmp_eq_VwVw(h.xx,h.xx),
                               Q6_Q_not_Q(Q6_Q_vsetq_R(first)));
#else
        Direction s;
#endif
        for(int i=0;i<rows;i++){
            int j=border+((4*i+phase)*(eh-2*border))/(4*rows);
            int y0=j-(dy>>1),y1=y0+dy;
            auto p=a.row(y0)+x0,q=b.row(y1)+x1;
            auto c=b.row(y0)+x0,d=a.row(y1)+x1;
            auto pp=a.row(y0+r)+x0,pn=a.row(y0-r)+x0;
            auto qp=b.row(y1+r)+x1,qn=b.row(y1-r)+x1;
            auto pc=b.row(y0+r)+x0,nc=b.row(y0-r)+x0;
            auto pd=a.row(y1+r)+x1,nd=a.row(y1-r)+x1;
#ifdef __hexagon__
            V m=Q6_Vub_vmin_VubVub(Q6_Vub_vabsdiff_VubVub(load(p),load(c)),
                                    Q6_Vub_vabsdiff_VubVub(load(q),load(d)));
            auto ok=Q6_Q_and_QQ(range,Q6_Q_vcmp_gt_VubVub(m,Q6_V_vsplat_R(0x02020202)));
            auto pair=[&](Sums& z,const Edge& l,const Edge& t){
                auto keep=Q6_Q_and_QQ(ok,Q6_Q_and_QQ(l.valid,t.valid));
                V limit=Q6_V_vsplat_R(0x10101010);
                if constexpr(relative)limit=Q6_Vub_vmin_VubVub(limit,Q6_Vub_vmin_VubVub(l.change,t.change));
                limit=Q6_V_vmux_QVV(keep,limit,Q6_V_vzero());
                z.add_sample(l.clamp(limit),t.clamp(limit));
            };
            pair(h,Edge(load(p+r),load(p-r),load(c+r),load(c-r)),
                   Edge(load(q+r),load(q-r),load(d+r),load(d-r)));
            pair(v,Edge(load(pp),load(pn),load(pc),load(nc)),
                   Edge(load(qp),load(qn),load(pd),load(nd)));
#else
            for(int k=first;k<last;k++){
                if(low(diff(p[k],c[k]),diff(q[k],d[k]))<=2)continue;
                auto pair=[](Dot& z,int u,int v,int uc,int vc){
                    auto stable=[](int x,int y){
                        int peak=high(diff(x,0),diff(y,0));
                        return peak>8 && 3*diff(x,y)<peak;
                    };
                    if(stable(u,uc)||stable(v,vc))return;
                    int limit=relative?low(16,low(diff(u,uc),diff(v,vc))):16;
                    int x=low(limit,high(-limit,u)),y=low(limit,high(-limit,v));
                    z.xx+=x*x;z.yy+=y*y;z.xy+=x*y;
                };
                pair(s.h,p[k+r]-p[k-r],q[k+r]-q[k-r],c[k+r]-c[k-r],d[k+r]-d[k-r]);
                pair(s.v,pp[k]-pn[k],qp[k]-qn[k],pc[k]-nc[k],pd[k]-nd[k]);
            }
#endif
        }
#ifdef __hexagon__
        return {h.total(),v.total()};
#else
        return s;
#endif
    }
    // A fixed translucent overlay can create a strong local peak even
    // when every surface behind it changed. During an exposure jump,
    // also check the ordering of brightness at larger separations.
    // Saturate each derivative at four luma levels so a few sharp edges
    // cannot dominate an otherwise unrelated scene.
    float across(int dx,int dy)const{
        constexpr int r=12;
        int x0=high(r,r-dx),x1=low(ew-r,ew-r-dx);
        int y0=high(4,4-dy),y1=low(eh-4,eh-4-dy);
#ifdef __hexagon__
        Sums sums{};
        V limit=Q6_V_vsplat_R(0x04040404);
        auto derivative=[&](V p,V q){
            V pos=Q6_Vub_vmin_VubVub(limit,Q6_Vub_vsub_VubVub_sat(p,q));
            V neg=Q6_Vub_vmin_VubVub(limit,Q6_Vub_vsub_VubVub_sat(q,p));
            return Q6_Vb_vsub_VbVb(pos,neg);
        };
#else
        Dot z{};
#endif
        for(int y=y0+1;y<y1;y+=3){
            bool vertical=y>=r && y+dy>=r && y+r<eh && y+dy+r<eh;
            auto p=a.row(y),q=b.row(y+dy)+dx;
            auto u=b.row(y),v=a.row(y+dy)+dx;
#ifdef __hexagon__
            for(int x=x0;x<x1;x+=128){
                V change=Q6_Vub_vmin_VubVub(Q6_Vub_vabsdiff_VubVub(load(p+x),load(u+x)),
                                               Q6_Vub_vabsdiff_VubVub(load(q+x),load(v+x)));
                auto use=Q6_Q_vcmp_gt_VubVub(change,Q6_V_vsplat_R(0x02020202));
                if(x1-x<128)use=Q6_Q_and_QQ(use,Q6_Q_vsetq_R(x1-x));
                auto put=[&](V l,V h){
                    sums.add_sample(Q6_V_vmux_QVV(use,l,Q6_V_vzero()),Q6_V_vmux_QVV(use,h,Q6_V_vzero()));
                };
                put(derivative(load(p+x+r),load(p+x-r)),derivative(load(q+x+r),load(q+x-r)));
                if(vertical)put(derivative(load(a.row(y+r)+x),load(a.row(y-r)+x)),
                                derivative(load(b.row(y+dy+r)+x+dx),load(b.row(y+dy-r)+x+dx)));
            }
#else
            for(int x=x0;x<x1;x++){
                if(low(diff(p[x],u[x]),diff(q[x],v[x]))<=2)continue;
                auto put=[&](int i,int j){
                    i=high(-4,low(4,i));j=high(-4,low(4,j));
                    z.xx+=i*i;z.yy+=j*j;z.xy+=i*j;
                };
                put(p[x+r]-p[x-r],q[x+r]-q[x-r]);
                if(vertical)put(a.row(y+r)[x]-a.row(y-r)[x],
                                b.row(y+dy+r)[x+dx]-b.row(y+dy-r)[x+dx]);
            }
#endif
        }
#ifdef __hexagon__
        Dot z=sums.total();
#endif
        return z.xy>0?z.num()/(float(z.xx)*z.yy):0;
    }
    struct Peak {
        Dot best{};
        int x=0,y=0;
        void offer(Peak q){if(q.best.better(best))*this=q;}
    };
    struct Row {
        Peak vote[2]{};
        void offer(Row q){
            for(int k=0;k<2;k++)vote[k].offer(q.vote[k]);
        }
    };
    struct Search {
        const Scene& s;
        Row coarse{},rows[11]{};
        struct Evidence {float fine=0,broad=0,spread=0;};
        Evidence confirmation[3]{};
        // Keep a horizontal candidate as well as the combined one.
        // A full-width horizontal display element can dominate Y.
        template<bool refine>
        static void scan(void* ctx,int i,int){
            auto& g=*static_cast<Search*>(ctx);
            Row row{};
            if constexpr(refine){
                int k=i/5;
                auto src=g.coarse.vote[k];
                int y=src.y+i%5-2;
                for(int x=src.x-2;x<=src.x+2;x++){
                    auto d=g.s.match<8,2,4>(x,y);
                    row.vote[k].offer({d.value(k),x,y});
                }
            }else{
                constexpr int extent=ew*3/8;
                int y=3*i-15;
                for(int x=-extent;x<=extent;x+=3){
                    auto d=g.s.match<8,2,4>(x,y);
                    for(int k=0;k<2;k++)row.vote[k].offer({d.value(k),x,y});
                }
            }
            g.rows[i]=row;
        }
        template<int r,bool limit>
        float test(int x,int y,int k)const{
            auto a=s.match<16,1,r,limit>(x,y);
            auto b=s.match<15,3,r,limit>(x,y);
            auto strength=[&](int axis){
                return .5f*(a.value(axis).score(16)+b.value(axis).score(15));
            };
            if(k>=0)return strength(k);
            float h=strength(0),v=strength(1);
            return h>v?h:v;
        }
        void check(int i,int k,int x,int y){
            confirmation[i]={test<1,false>(x,y,k),test<4,true>(x,y,k),
                             s.across(x,y)};
        }
        static void aligned(void* ctx,int,int){
            static_cast<Search*>(ctx)->check(0,-1,0,0);
        }
        static void verify(void* ctx,int k,int){
            auto& g=*static_cast<Search*>(ctx);
            auto pos=g.coarse.vote[k];
            if(pos.x || pos.y)g.check(k+1,k,pos.x,pos.y);
        }
        bool correlated()const{
            float u=0,v=0;
            float support=0;
            for(auto c:confirmation){
                if(c.spread>support)support=c.spread;
                if(c.fine>u)u=c.fine;
                if(c.broad>v)v=c.broad;
            }
            // An exposure change can weaken local derivatives, while
            // preserving the order of brighter and darker areas. Accept
            // either strong local matches or evidence at both scales.
            float t=s.flash?.30f:.25f;
            if(support>=.40f*.40f)t=.15f;
            else if(support>=.25f*.25f)t=.20f;
            float d=4*t*t-u-v;
            return d<=0 || 4*u*v>=d*d;
        }
        template<class Run>
        int execute(Run run){
            int rc=run(aligned,this,1);
            if(rc || correlated())return rc;
            if((rc=run(scan<false>,this,11)))return rc;
            for(auto& row:rows)coarse.offer(row);
            if((rc=run(scan<true>,this,10)))return rc;
            for(int i=0;i<10;i++)coarse.offer(rows[i]);
            return run(verify,this,2);
        }
    };
    // A fast pan may have no single good shift. Look for independent
    // support on adjacent 16x8 regions of the eighth-resolution level.
    // There are 29 sliding windows per vector. Compare windows four
    // steps apart horizontally, so agreeing taps do not overlap.
    struct Regions {
        const Scene& s;
        static constexpr int rows=8,cols=29;
        static constexpr int xr=ew/8,yr=eh/10;
        static constexpr int across=2*xr+1;
        static_assert((2*yr+1)*across<2048 && 3*xr<=127);
        struct Shift {int8_t x,y;};
        Shift best[2][rows][cols];
        static void row(void* ctx,int task,int){
            auto& g=*static_cast<Regions*>(ctx);
            int flip=task/rows,i=task%rows;
            const auto& a=flip?g.s.b:g.s.a;
            const auto& b=flip?g.s.a:g.s.b;
            int h=eh/8+(2*i+1)*(eh*6/8)/(2*rows);
            constexpr int start=ew/2-64;
            alignas(128) int result[32];
#ifdef __hexagon__
            V best=Q6_V_vsplat_R(0x7fffffff),ref[8];
            for(int j=0;j<8;j++)ref[j]=load(a.row(h+j-4)+start);
#else
            for(auto& v:result)v=0x7fffffff;
#endif
            for(int y=-yr;y<=yr;y++){
                int t=h+3*y;
                if(t<4 || t>eh-4)continue;
                for(int x=-xr;x<=xr;x++){
                    int offset=start+3*x;
                    int first=high(0,(-offset+3)/4),end=low(cols,1+(ew-offset-16)/4);
                    int key=(x||y)?(20<<11)+1+(y+yr)*across+x+xr:0;
#ifdef __hexagon__
                    V c=Q6_V_vzero();
                    for(int j=0;j<8;j++)c=add(c,sad(ref[j],load(b.row(t+j-4)+offset)));
                    c=add(c,Q6_V_vror_VR(c,4));
                    c=add(c,Q6_V_vror_VR(c,8));
                    auto valid=Q6_Q_xor_QQ(Q6_Q_vsetq_R(4*end),Q6_Q_vsetq_R(4*first));
                    V v=add(Q6_Vw_vasl_VwR(c,11),Q6_V_vsplat_R(key));
                    best=Q6_V_vmux_QVV(valid,Q6_Vw_vmin_VwVw(best,v),best);
#else
                    int cost[128]{};
                    for(int j=0;j<8;j++){
                        auto p=a.row(h+j-4)+start,q=b.row(t+j-4)+offset;
                        for(int k=0;k<128;k++)cost[k]+=diff(p[k],q[k]);
                    }
                    for(int j=first;j<end;j++){
                        int c=0;
                        for(int k=4*j;k<4*j+16;k++)c+=cost[k];
                        result[j]=low(result[j],(c<<11)+key);
                    }
#endif
                }
            }
#ifdef __hexagon__
            *reinterpret_cast<V*>(result)=best;
#endif
            for(int j=0;j<cols;j++){
                int id=(result[j]&2047)-1;
                g.best[flip][i][j]=id<0?Shift{}:Shift{int8_t(id%across-xr),int8_t(id/across-yr)};
            }
        }
        int tally(int dir)const{
            int n=0;
            for(int i=0;i<rows;i++)for(int j=0;j<cols;j++){
                Shift p=best[dir][i][j];
                if(!p.x&&!p.y)continue;
                int hits=0;
                for(int y=high(i-1,0);y<=low(rows-1,i+1);y++)
                    for(int x=j-4;x<=j+4;x+=4){
                        if(x<0||x>=cols||(x==j&&y==i))continue;
                        Shift q=best[dir][y][x];
                        hits+=diff(p.x,q.x)+diff(p.y,q.y)<=1;
                    }
                n+=hits>=2;
            }
            return n;
        }
    };
    // A fast textured pan can defeat most fine searches. Only
    // reconsider it if at least one tile in 64 still matches closely
    // away from zero. Ignore close matches at fixed screen positions.
    bool moving_matches()const{
        if(64*good<cells)return false;
        int matches=0;
        for(auto& row:state.fine)for(auto p:row){
            if(p.cost<4*384 && diff(p.x,0)+diff(p.y,0)>=20){
                matches++;
                if(64*matches>=cells)return true;
            }
        }
        return false;
    }
    template<class Run>
    int evaluate(bool& cut,Run run){
        cut=false;
        if(!suspect())return 0;
        if(!blank){
            Search search{*this};
            int rc=search.execute(run);
            if(rc || search.correlated())return rc;
            if(!flash && (4*good>=cells || moving_matches())){
                Regions patches{*this,{}};
                if((rc=run(Regions::row,&patches,2*Regions::rows)))return rc;
                if(4*good>=cells){
                    int threshold=5*good>=3*cells?12:40;
                    if(patches.tally(0)>=threshold || patches.tally(1)>=threshold)return 0;
                }else{
                    // When individual matches are sparse, require at
                    // least two fifths of the regions in both directions.
                    constexpr int needed=(2*Regions::cols*Regions::rows+4)/5;
                    if(patches.tally(0)>=needed && patches.tally(1)>=needed)return 0;
                }
            }
        }
        cut=true;
        return 0;
    }
};
} // namespace zr::adaptive
