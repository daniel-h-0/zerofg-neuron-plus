// A fast diagonal turn can move even the center off the ordinary motion
// search grid. Match a single patch over a larger square. Estimate roll
// and perspective from a sparse ring, then check against the original
// quarter resolution data before offering this model to the renderer.
#pragma once
#include "orbit.h"

namespace zr::adaptive {
struct Turn : View {
    const Eighth* levels;
    const Eighth& a;
    const Eighth& b;
    Turn(const Eighth* levels,int parity):levels(levels),a(levels[parity]),b(levels[1-parity]){}

    static constexpr int radius=H==720?20:26;
    static constexpr int half=6;
    static_assert(radius%2==0 && radius<64 && half+radius/2<eh/2);
    static_assert(half*half*4*32<32768);
    // The same two horizontal vectors can cover a wider scan. Extend
    // the vertical limits only when a normal camera fit has failed.
    static constexpr int normal=H==720?34:46;
    static constexpr int extra=H==720?58:84;
    static_assert(extra%2==0 && half+extra/2<eh/2);
    bool beyond=false,off_axis=false;
    bool wide_turn=false,stop_grade=false;
    int extent()const{return !beyond?radius:wide_turn?extra:normal;}
    Move row[2*extra+1]{};
    Move local[jobs]{};
    int still=0,extended=0;
    Move second{};
    // Preserve the ordinary search in the same vector loads. A rejected
    // wider proposal must leave the winning standard seed unchanged.
    Move usual[jobs]{};

    // In every row, lane l compares the first source at x-l to
    // the second at x+l (even displacement) and x+l+1 (odd).
    // The eightfold reduction already pads each side by >=128 bytes.
    template<int First,int Last,bool Alt=false,int Sign=0,bool Winners=false,class Sink>
    void scan(int v,int y0,Sink report)const{
        static_assert(!(First&1) && Last-First<256);
        constexpr int displacement=Last>-First?Last:-First;
        static_assert(ew/2>=half+(displacement+1)/2+(Alt?reach():0));
        int x0=ew/2-half;
        // A coarse tangential shift on opposite sides of each patch
        // recovers center matches that a strong roll can otherwise hide.
        auto tilt=[](int i){return Sign*((i>=half+3)-(i<half-3));};
        auto offset=[&](int i){
            if(!Alt)return i;
            int spread=reach();
            return i+(i<half?-spread:spread);
        };
#ifdef __hexagon__
        // Unpack into both halves for turns spanning more than 64
        // displacements of each parity. Read each source vector once.
        static constexpr bool wide=Last-First>=128;
        V even{},odd{},even_hi{},odd_hi{};
        V reverse=Q6_V_vsplat_R(0x7f7f7f7f),cap=Q6_V_vsplat_R(0x20202020);
        // Reuse each pair of rows for all consecutive samples.
        // Rotations cannot wrap into a consumed lane. The longest
        // half-row sweep needs at most 97 lanes plus 12 columns.
        static_assert(half==6 && (Last-First)/2+2*half<128);
        static_assert(half*32<256);
        auto add_clip=[&](V sum,V l,V r){
            V d=Q6_Vub_vmin_VubVub(Q6_Vub_vabsdiff_VubVub(l,r),cap);
            return Q6_Vb_vadd_VbVb(sum,d);
        };
        constexpr bool Packed=Winners && Sign==0 && Last-First<=120;
        HVX_VectorPair es={},os={};
        for(int y=y0;y<y0+2*half;y++){
            V e[2]={},o[2]={};
            const int sx=tilt(y-y0);
            auto stripe=[&](int first,int count,int target){
                int sy=tilt(first),k=offset(first);
                auto p=a.row(y-sy)+(x0-First/2-127+sx);
                auto q=b.row(y+v+sy)+(x0+First/2-sx);
                V lv=Q6_V_vdelta_VV(load(p+k+count-1),reverse);
                V rv=load(q+k),same=rv;
                if constexpr(Packed){
                    // Each six-column stripe fits as two adjacent triples,
                    // one per 64-byte half. Up to 61 displacement lanes
                    // consume one to three additional lanes of input.
                    static_assert(half==6);
                    V first_left=Q6_V_vror_VR(lv,3);
                    V last_left=Q6_V_vror_VR(lv,64);
                    V last_right=Q6_V_vror_VR(rv,67);
                    auto low_half=Q6_Q_vsetq_R(64);
                    lv=Q6_V_vmux_QVV(low_half,first_left,last_left);
                    rv=Q6_V_vmux_QVV(low_half,rv,last_right);
                    same=rv;
#pragma clang loop unroll(full)
                    for(int i=0;i<3;i++){
                        V l=Q6_V_vror_VR(lv,2-i);
                        V next=Q6_V_vror_VR(rv,i+1);
                        e[target]=add_clip(e[target],l,same);
                        o[target]=add_clip(o[target],l,next);
                        same=next;
                    }
                    return;
                }
#pragma clang loop unroll(full)
                for(int i=0;i<count;i++){
                    V l=Q6_V_vror_VR(lv,count-1-i);
                    V next=Q6_V_vror_VR(rv,i+1);
                    e[target]=add_clip(e[target],l,same);
                    o[target]=add_clip(o[target],l,next);
                    same=next;
                }
            };
            if constexpr(Sign!=0){
                // Rolling patches shift the two outer triples in
                // opposite directions. Keep each row pair separate.
                stripe(0,3,0);
                if constexpr(Alt){stripe(3,3,1);stripe(6,3,1);}
                else stripe(3,6,1);
                stripe(9,3,0);
            }else{
                stripe(0,6,0);
                stripe(6,6,1);
            }
            // Six capped differences fit a byte. Widen before
            // combining the two halves and adding the previous rows.
            es=Q6_Wh_vaddacc_WhVubVub(es,e[0],e[1]);
            os=Q6_Wh_vaddacc_WhVubVub(os,o[0],o[1]);
        }
        auto merge=[](HVX_VectorPair v,V& lo,V& hi){
            auto a=Q6_W_vshuff_VVR(Q6_V_hi_W(v),Q6_V_lo_W(v),-2);
            lo=Q6_V_lo_W(a); hi=Q6_V_hi_W(a);
        };
        merge(es,even,even_hi);merge(os,odd,odd_hi);
        if constexpr(Packed){
            even=Q6_Vh_vadd_VhVh(even,even_hi);
            odd=Q6_Vh_vadd_VhVh(odd,odd_hi);
        }
        if constexpr(Winners){
            // Compare (cost, displacement from First) as non-negative
            // 32-bit keys. The first x wins ties, like the scalar scan.
            static_assert(First<=0 && Last>=0 && First==-Last);
            struct Columns {
                alignas(128) short lane[64]{};
                constexpr Columns(){for(int i=0;i<64;i++)lane[i]=i;}
            };
            static constexpr Columns indices{};
            const V ids=*reinterpret_cast<const V*>(indices.lane);
            auto pair=Q6_W_vshuff_VVR(odd,even,-2);
            auto high=Q6_W_vshuff_VVR(odd_hi,even_hi,-2);
            V groups[4]={Q6_V_lo_W(pair),Q6_V_hi_W(pair),Q6_V_lo_W(high),Q6_V_hi_W(high)};
            auto select=[&](int radius){
                const int lo=-First-radius,hi=-First+radius;
                const V inf=Q6_V_vsplat_R(0x7fff7fff);
                V best=inf;
#pragma clang loop unroll(full)
                for(int b=0;b<=(Last-First)/64;++b){
                    const int at=64*b;
                    if(lo>at+63 || hi<at)continue;
                    V c=groups[b];
                    if(lo>at)c=Q6_V_vmux_QVV(Q6_Q_vsetq_R(2*(lo-at)),inf,c);
                    if(hi<at+63)c=Q6_V_vmux_QVV(Q6_Q_vsetq_R(2*(hi+1-at)),c,inf);
                    V x=Q6_Vh_vadd_VhVh(ids,Q6_V_vsplat_R(at*0x10001));
                    auto keys=Q6_W_vshuff_VVR(c,x,-2);
                    V m=Q6_Vw_vmin_VwVw(Q6_V_lo_W(keys),Q6_V_hi_W(keys));
                    best=Q6_Vw_vmin_VwVw(best,m);
                }
#pragma clang loop unroll(full)
                for(int shift=64;shift>=4;shift>>=1)
                    best=Q6_Vw_vmin_VwVw(best,Q6_V_vror_VR(best,shift));
                const int k=Q6_R_vextract_VR(best,0);
                report(First+(k&65535),k>>16);
            };
            // Offer nested intervals widest first so the current best
            // within each interval preserves its original first-x tie.
            select(Last);
            if constexpr(Sign!=0)return;
            if constexpr(Last>60)
                if(wide_turn && !off_axis && diff(v,0)<=normal)select(60);
            if constexpr(Last>radius)
                if(beyond && diff(v,0)<=radius)select(radius);
            if(!v){
                constexpr int zero=(-First)/2;
                int word=Q6_R_vextract_VR(even,2*(zero&~1));
                report(0,(word>>(16*(zero&1)))&65535);
            }
            return;
        }
        alignas(128) short e[wide?128:64],o[wide?128:64];
        *reinterpret_cast<V*>(e)=even;
        *reinterpret_cast<V*>(o)=odd;
        if(wide){
            *reinterpret_cast<V*>(e+64)=even_hi;
            *reinterpret_cast<V*>(o+64)=odd_hi;
        }
#endif
        for(int x=First;x<=Last;x++){
#ifdef __hexagon__
            int sum=(x&1?o:e)[(x-First)/2];
#else
            int sum=0,left=x0-(x>>1);
            for(int y=y0;y<y0+2*half;y++){
                int sx=tilt(y-y0);
                for(int i=0;i<2*half;i++){
                    int k=left+offset(i),sy=tilt(i);
                    sum+=low(32,diff(a.row(y-sy)[k+sx],b.row(y+v+sy)[k+x-sx]));
                }
            }
#endif
            report(x,sum);
        }
    }
    void center(int v,Move& near,Move& original){
        Move best{0,v,1<<28};
        auto consider=[&](int x,int sum){
            if(sum<best.cost)best={x,v,sum};
            if(!x && !v)still=sum;
            if(wide_turn && !off_axis && diff(v,0)<=normal && diff(x,0)<=60 && sum<original.cost)original={x,v,sum};
            if(beyond && sum<near.cost && diff(x,0)<=radius && diff(v,0)<=radius)
                near={x,v,sum};
        };
        if(off_axis)scan<-60,60,true,0,true>(v,eh/2-half-(v>>1),consider);
        else if(beyond && wide_turn && H>720)scan<-96,96,false,0,true>(v,eh/2-half-(v>>1),consider);
        else if(beyond)scan<-60,60,false,0,true>(v,eh/2-half-(v>>1),consider);
        else scan<-radius,radius,false,0,true>(v,eh/2-half-(v>>1),consider);
        row[extra+v]=best;
    }
    static void match(void* ptr,int slot,int){
        auto& t=*static_cast<Turn*>(ptr);
        int n=t.extent();
        Move best{0,0,1<<28};
        Move original{0,0,1<<28};
        for(int y=slot-n;y<=n;y+=jobs)t.center(y,best,original);
        t.usual[slot]=original;
        t.local[slot]=best;
    }
    bool seed(){
        Move best{0,0,still};
        int n=extent();
        for(int i=extra-n;i<=extra+n;i++)if(row[i].cost<best.cost)best=row[i];
        if(wide_turn && beyond && !off_axis && best.cost>950){
            second.cost=1<<28;
            for(int i=extra-n;i<=extra+n;i++){
                auto v=row[i];
                if(distance(best,v)>4 && v.cost<second.cost)second=v;
            }
            if(second.cost>best.cost+best.cost/5)second={};
        }
        return valid_seed(best);
    }
    bool valid_seed(Move best){
        if(still<400 || best.cost*10>=still*8 || diff(best.x,0)+diff(best.y,0)<6)return false;
        model.p[0]=8*best.x;model.p[1]=8*best.y;
        return true;
    }

    // A displacement measured through the screen center is the
    // separation of projections at opposite half angles. It is
    // shorter than the image of the rotated forward ray.
    float half2(float t)const{
        float x=model.p[0],y=model.p[1];
        return (x*x+y*y)*(t/(W*W));
    }
    static constexpr int reach(){return ew/5;}
    float chord(float t)const{
        if(!off_axis)return model.p[0];
        float x=(reach()+half*.5f)*(2.f/ew);
        return model.p[0]/(1+x*x*t);
    }
    int centered(float t)const{
        int cx=ew/2,cy=eh/2,dx=ew/20,dy=eh/12;
        int sum=0;
        float sx=chord(t);
        float k=(sx*sx+model.p[1]*model.p[1])*(t/(W*W)),inv=1/(1+k);
        for(int j=-4;j<=4;j++)for(int i=-5;i<=5;i++){
            int x=cx+i*dx,y=cy+j*dy;
            float u=coord(x*8+4-W/2),v=coord(y*8+4-H/2);
            float tx=sx,ty=model.p[1];
            float q=t*(u*tx+v*ty);
            float h=q*q*(1.f/(W*W))*inv*inv;
            float s=q*inv*(1-h*(1-2*h));
            int mx=nearest(.125f*(tx+u*s)),my=nearest(.125f*(ty+v*s));
            int aa=x-(mx>>1),bb=y-(my>>1);
            if(unsigned(aa)>=ew || unsigned(bb)>=eh ||
               unsigned(aa+mx)>=ew || unsigned(bb+my)>=eh)sum+=24;
            else sum+=low(32,diff(a.row(bb)[aa],b.row(bb+my)[aa+mx]));
        }
        return sum;
    }
    struct Pick { float r=0,t=0; int cost=1<<28; bool centered=false; };
    Pick options[11]{};
    int grade(float r,float t)const{
        int sum=0;
        int cx=ew/2,cy=eh/2;
        int dx=ew/20,dy=eh/12;
        for(int j=-4;j<=4;j++)for(int i=-5;i<=5;i++){
            int x=cx+i*dx,y=cy+j*dy;
            float u=coord(x*8+4-W/2),v=coord(y*8+4-H/2);
            float tx=model.p[0],ty=model.p[1];
            float s=t*(u*tx+v*ty);
            int mx=nearest(.125f*(tx+u*s-v*r)),my=nearest(.125f*(ty+v*s+u*r));
            int aa=x-(mx>>1),bb=y-(my>>1);
            if(unsigned(aa)>=ew || unsigned(bb)>=eh ||
               unsigned(aa+mx)>=ew || unsigned(bb+my)>=eh){
                sum+=24;
                continue;
            }
            sum+=low(32,diff(a.row(bb)[aa],b.row(bb+my)[aa+mx]));
        }
        return sum;
    }
    // Each full score is an integer sum with 99 nonnegative
    // terms. A tie leaves the earlier curvature in place. Score
    // outside rows first and abandon a loser at a row boundary.
    int bounded_grade(float r,float t,int bound)const{
        struct Site {int x,y;float u,v;};
        struct Grid {
            Site points[9][11]{};
            constexpr Grid(){
                for(int row=0;row<9;row++){
                    int j=(row&1)?4-row/2:row/2-4;
                    for(int i=-5;i<=5;i++){
                        int x=ew/2+i*(ew/20),y=eh/2+j*(eh/12);
                        points[row][i+5]={x,y,coord(x*8+4-W/2),coord(y*8+4-H/2)};
                    }
                }
            }
        };
        static constexpr Grid grid{};
        int sum=0;
        float tx=model.p[0],ty=model.p[1];
        for(auto& row:grid.points){
            for(auto p:row){
                float u=p.u,v=p.v,s=t*(u*tx+v*ty);
                int mx=nearest(.125f*(tx+u*s-v*r)),my=nearest(.125f*(ty+v*s+u*r));
                int aa=p.x-(mx>>1),bb=p.y-(my>>1);
                if(unsigned(aa)>=ew || unsigned(bb)>=eh ||
                   unsigned(aa+mx)>=ew || unsigned(bb+my)>=eh)sum+=24;
                else sum+=low(32,diff(a.row(bb)[aa],b.row(bb+my)[aa+mx]));
            }
            if(sum>=bound)break;
        }
        return sum;
    }
    static void test(void* ptr,int k,int){
        auto& turn=*static_cast<Turn*>(ptr);
        auto& best=turn.options[k];
        float r=(k-5)*(W/80.f);
        for(float t=0;t<=5.f;t+=.5f){
            int cost=turn.stop_grade?turn.bounded_grade(r,t,best.cost):turn.grade(r,t);
            if(cost<best.cost)best={r,t,cost};
        }
    }
    static void curves(void* ptr,int k,int){
        auto& turn=*static_cast<Turn*>(ptr);
        auto& best=turn.options[k];
        for(int i=k+1;i<=22;i+=11){
            float t=i*.125f;
            if(turn.half2(t)>.14f)continue;
            int cost=turn.centered(t);
            if(cost<best.cost)best={0,t,cost,true};
        }
    }
    void curvature(){
        Pick best;
        for(auto v:options)if(v.cost<best.cost)best=v;
        model.p[3]=best.r;
        model.p[4]=best.t*model.p[0];
        model.p[5]=best.t*model.p[1];
    }
    // A narrow lens can move more than a third of the screen in
    // a horizontal turn. Use three central patches on independent
    // rows. A textureless patch cannot displace the other two.
    struct Long {
        const Turn& turn;
        static constexpr int span=ew/2;
        static_assert(span%2==0 && span<128);
        unsigned short cost[6][span+1]{};
        static void match(void* ptr,int k,int){
            auto& a=*static_cast<Long*>(ptr);
            int y=eh/2-half+(k/2-1)*(eh/4);
            if(k&1)a.turn.scan<0,span>(0,y,[&](int x,int sum){a.cost[k][x]=sum;});
            else a.turn.scan<-span,-1>(0,y,[&](int x,int sum){a.cost[k][x+span]=sum;});
        }
        int sum(int x)const{
            int i=x<0?0:1,k=x<0?x+span:x;
            return cost[i][k]+cost[2+i][k]+cost[4+i][k];
        }
        int pick()const{
            int start=sum(0);
            Move best{0,0,start};
            for(int x=-span;x<=span;x++){
                int v=sum(x);
                if(v<best.cost)best={x,0,v};
            }
            if(start<900 || diff(best.x,0)<radius-2 || 2*best.cost>=start)return 0;
            // The minimum can span many shifts on smooth surfaces.
            // Center the first contiguous run. Separate repeated
            // matches must remain separate hypotheses.
            int last=best.x;
            while(last<span && sum(last+1)==best.cost)++last;
            return (last+best.x)*4;
        }
    };
    // On narrow fields of view the vertical motion can be smaller
    // than one quarter-grid sample. Two interpolated endpoints can
    // obscure it. Anchor first on an actual sample from A and then
    // one from B. A purely horizontal layer should still favor zero
    // vertical displacement at the predicted horizontal coordinate.
    static bool transverse(const Job& j,const Model& m){
        float bent=0,level=0;
        for(int d=0;d<2;d++){
            const Grid& a=j.s->g[(j.src+d)&1];
            const Grid& b=j.s->g[(j.src+d+1)&1];
            float t=d?-m.p[0]:m.p[0],q=d?-m.p[4]:m.p[4];
            for(int r=0;r<12;r++)for(int i=0;i<20;i++){
                int u=(2*i+1)*qw/40,v=(2*r+1)*qh/24;
                float x=coord(4*u+2-W/2),y=coord(4*v+2-H/2);
                float scale=1.f/(1-(2.f/W)*q*x);
                float dx=scale*(t+q*x*x),dy=scale*(q*x*y);
                float xx=u+.25f*dx,yy=v+.25f*dy;
                if(xx<1 || xx>=qw-2 || yy<1 || yy>=qh-2 || absf(dy)<=.7f)continue;
                float p=a.row(v)[u];
                bent+=cap(absf(sample(b,xx,yy).value-p));
                level+=cap(absf(sample(b,xx,v).value-p));
            }
        }
        return level>32 && bent<.85f*level;
    }
    template<class Run>
    int longer(const Job& j,View& target,Run run,bool& solved){
        Long scan{*this};
        int rc=run(Long::match,&scan,6);
        if(rc)return rc;
        int shift=extended=scan.pick();
        if(!shift)return 0;

        // A center match alone can be a cut or repeating scenery.
        // Resolve the curvature from the whole image. Require it to
        // explain both components better than a pure translation.
        View trial;
        auto& m=trial.model;
        m.p[0]=shift;m.p[4]=shift*.10f;
        m.shape=Model::Perspective;
        Batch b{j,m};b.sparse=true;
        for(int k=0;k<10;k++){
            b.k=k;
            if((rc=run(Batch::adjust,&b,jobs)))return rc;
            Model d;
            if(!b.sum().axial(d,false))return 0;
            float mag=absf(d.p[4]);
            if(mag<absf(d.p[0]))mag=absf(d.p[0]);
            float gain=(mag>35?35/mag:1)*(k>2?.8f:1.f);
            m.p[0]+=gain*d.p[0];m.p[4]+=gain*d.p[4];
            if(absf(m.p[0]-shift)>64 || absf(m.p[4])>W/3)return 0;
            if(k>=5 && mag<.16f)break;
        }
        for(auto& x:m.p)x=nearest(x*128.f)*(1.f/128);
        float t=m.p[0],q=m.p[4];
        if(t*q<=0 || t*q>.05f*W*W || absf(q)<4 || absf(q)>.5f*absf(t) ||
           absf(t)>.5f*W)return 0;
        b.u=t;
        if((rc=run(Batch::validate,&b,jobs)))return rc;
        bool good=trial.accept(b);
        if(!good && trial.ratio<.06f && trial.relative<.40f &&
           trial.accept(b,true) && trial.continuity)
            good=transverse(j,m);
        if(good && trial.continuity && trial.ratio<.24f && trial.relative<.46f){
            trial.valid=true;
            target=trial;
            solved=true;
        }
        return 0;
    }
    template<class Run>
    int lens(const Job& j,View& target,Run run,bool vertical,bool circular,int speed,bool& changed)const{
        View v;
        auto& m=v.model;
        int d=vertical;
        m.shape=circular?Model::Equidistant:vertical?Model::Pitch:Model::Perspective;
        m.p[d]=speed;m.p[4+d]=speed*(circular?.62f:.77f);
        m.calibrate();
        Batch b{j,m};b.sparse=true;
        for(int k=0;k<10;k++){
            b.k=k;
            int rc=run(Batch::adjust,&b,jobs);if(rc)return rc;
            Model u;
            if(!b.sum().axial(u,vertical))return 0;
            float mag=absf(u.p[d]);
            if(absf(u.p[4+d])>mag)mag=absf(u.p[4+d]);
            float gain=(mag>24?24/mag:1)*(k>2?.72f:1.f);
            m.p[d]+=gain*u.p[d];m.p[4+d]+=gain*u.p[4+d];
            if(absf(m.p[d]-speed)>24 || absf(m.p[4+d])>W/3)return 0;
            m.calibrate();
            if(k>4 && mag<.18f)break;
        }
        for(auto& x:m.p)x=nearest(128*x)*(1.f/128);
        m.calibrate();
        float t=m.p[d],q=m.p[4+d];
        if(t*q<=0 || t*q>.07f*W*W || absf(q)<6 || absf(q)>2.f*absf(t) ||
           absf(t)>.5f*(vertical?H:W) || (circular && !m.radius))return 0;
        b.u=m.p[0];b.v=m.p[1];
        int rc=run(Batch::validate,&b,jobs);if(rc)return rc;
        if(v.accept(b) && v.continuity && v.ratio<.48f && v.relative<.62f &&
            (!target.valid || v.ratio+.03f<target.ratio)){
            v.valid=true;target=v;changed=true;
        }
        return 0;
    }
    static bool needed(const Job& j,const View& target,bool allow=true){
        if(target.valid && target.ratio<(j.mode>=60?.24f:.32f))return false;
        int moving=0,large=0,loss=0;
        constexpr int n=(nx/2)*((ny+1)/2);
        for(int y=0;y<ny;y+=2)for(int x=y/2%2;x<nx;x+=2){
            auto v=j.s->coarse[y][x];
            moving+=v.x||v.y;
            loss+=v.cost;
            large+=diff(v.x,0)+diff(v.y,0)>=32;
        }
        if(allow && j.mode>=61 && moving*5>4*n && 5*large>=2*n && loss>n*64*12)return true;
        return 3*moving>2*n && 2*large>=n;
    }
    // A narrow lens can move the center by hundreds of pixels. Recover
    // a finer four-pixel seed here, before trying curvature. Never change
    // the ordinary candidate in response to a rejected physical model.
    template<class Run>
    int physical(const Job& j,View& target,Run run,bool recenter,bool& solved){
        if(recenter){
            float sx=model.p[0],sy=model.p[1];
            if(absf(sx)+absf(sy)>W/12){
                auto& a=j.s->g[j.src&1];auto& b=j.s->g[1-(j.src&1)];
                float ux=0,uy=0;
                int best=1<<29;
                for(int r=-1;r<=1;r++)for(int i=-1;i<=1;i++){
                    int x0=qw/2-int(sx*.125f)-12, y0=qh/2-int(sy*.125f)-12;
                    int cost=0;
                    if(x0<1 || y0<1 || x0+23>=qw-1 || y0+23>=qh-1)continue;
                    for(int y=y0;y<y0+24;y+=2)for(int x=x0;x<x0+24;x+=2){
                        int dx=x+int(sx*.25f)+i,dy=y+int(sy*.25f)+r;
                        if(unsigned(dx)>=qw || unsigned(dy)>=qh)cost+=32;
                        else cost+=low(32,diff(a.row(y)[x],b.row(dy)[dx]));
                    }
                    if(cost<best){best=cost;ux=4*i;uy=4*r;}
                }
                model.p[0]+=ux;model.p[1]+=uy;
            }
        }

        if(absf(model.p[0])+absf(model.p[1])<=W/12)return 0;
        for(auto& o:options)o=Pick{};
        int rc=run(curves,this,11);
        if(rc)return rc;
        Pick best;
        for(auto u:options)if(u.cost<best.cost)best=u;
        if(!best.centered)return 0;
        Orbit orbit{chord(best.t),model.p[1],best.t};
        View v;
        if((rc=orbit.fit(j,run,v)))return rc;
        if(v.valid && (!target.valid || v.ratio+.03f<target.ratio)){
            solved=true;target=v;
        }
        return 0;
    }
    template<class Run>
    int find(const Job& j,View& target,Run run){
        bool ordinary=needed(j,target,false);
        wide_turn=j.mode>=61 && (!target.valid || (!target.continuity && target.ratio>.50f));
        if(!wide_turn && !ordinary)return 0;
        beyond=j.mode>=60 && (!target.valid || wide_turn);
        int rc=run(match,this,jobs);
        if(rc)return rc;
        bool ready=false;
        if(wide_turn){
            bool solved=false;
            const Move* old=target.valid?local:usual;
            Move winner{0,0,still};
            for(int i=0;i<jobs;i++)if(old[i].cost<winner.cost ||
                (old[i].cost==winner.cost && old[i].y<winner.y))winner=old[i];
            if(seed()){
                rc=physical(j,target,run,true,solved);
                if(rc || solved)return rc;
            }
            if(second.cost>0 && valid_seed(second)){
                rc=physical(j,target,run,false,solved);
                if(rc || solved)return rc;
            }
            if(!target.valid){
                // A reticle can dominate the center. Probe two patches
                // either side of it without disturbing the ordinary seed.
                Turn edge(levels,j.src&1);
                edge.beyond=true;edge.wide_turn=true;edge.off_axis=true;
                if((rc=run(match,&edge,jobs)))return rc;
                if(edge.seed()){
                    rc=edge.physical(j,target,run,false,solved);
                    if(rc || solved)return rc;
                }
            }
            if(!ordinary)return 0;
            static_cast<View&>(*this)=View{};
            for(auto& o:options)o=Pick{};
            wide_turn=false;
            beyond=!target.valid;
            ready=valid_seed(winner);
        }else ready=seed();
        if(j.mode>=58 && !target.valid){
            bool solved=false;
            rc=longer(j,target,run,solved);
            if(rc || solved)return rc;
        }
        if(j.mode>=60 && (!target.valid || target.ratio>.29f)){
            bool improved=false;
            if(extended){
                rc=lens(j,target,run,false,false,extended,improved);
                if(rc || improved)return rc;
            }
            if(ready && (model.p[0]==0 || model.p[1]==0)){
                bool up=model.p[0]==0;
                int speed=int(model.p[up]);
                rc=lens(j,target,run,up,true,speed,improved);
                if(rc || improved)return rc;
            }
        }
        // An unrelated patch can be the cheapest center match
        // in the extended region. Check the winner on the full grid.
        // If it fails, the ordinary candidate is still available
        // from those same loads. Resolve ties in scanline order.
        bool distant=ready && (absf(model.p[0])>8*radius || absf(model.p[1])>8*radius);
        if(ready && (rc=refine(j,target,run)))return rc;
        if(!beyond || (ready && !distant) || (target.valid && target.ratio<.32f))return 0;
        Move best{0,0,still};
        for(const auto& m:local)if(m.cost<best.cost || (m.cost==best.cost && m.y<best.y))best=m;
        static_cast<View&>(*this)=View{};
        beyond=false;
        for(auto& option:options)option=Pick{};
        if(!valid_seed(best))return 0;
        return refine(j,target,run);
    }
    template<class Run>
    int refine(const Job& j,View& target,Run run){
        int rc=0;
        stop_grade=j.mode==70 && !j.schedule.partial;
        if((rc=run(test,this,11)))return rc;
        curvature();
        // The perpendicular correction assumes the camera turns
        // about a fixed direction. Keep the general fit for large roll.
        model.oblique=beyond && absf(model.p[3])<.02f*W;
        Batch b{j,model};
        Settled<8> track;
        for(int k=0;k<18;k++){
            b.k=k<5?1:k<9?2:k;
            // The broad turn uses two successive lattices five steps
            // apart. Test their boundary after four unrestricted updates.
            bool verify=j.mode>=70 && !j.schedule.partial && !target.valid && (k==4 || k==5);
            if((rc=run(verify?Batch::improve<true>:Batch::adjust,&b,jobs)))return rc;
            if(verify && k==5 && b.stalled())return 0;
            Model d;
            if(!b.sum().solve(d,1.f))return 0;
            float max=0;
            for(float c:d.p)if(absf(c)>max)max=absf(c);
            float cap=k>5?10.f:25.f;
            float gain=max>cap?cap/max:1;
            for(int i=0;i<8;i++)model.p[i]+=gain*d.p[i]*(k>8?.80f:1.f);
            if(model.variation()>540 || absf(model.p[0])>(beyond?520:260) || absf(model.p[1])>(beyond?400:210))return 0;
            if(k>=10 && max<.16f)break;
            if(k>=8 && track.add(model.p)){track.mean(model.p);break;}
        }
        if(model.variation()<=2.f || model.flat())return 0;
        for(auto& v:model.p)v=nearest(v*128.f)*(1.f/128);
        b.u=model.p[0];b.v=model.p[1];
        if((rc=run(Batch::validate,&b,jobs)))return rc;
        valid=accept(b);
        if(valid && (!target.valid || ratio+.03f<target.ratio))target=*this;
        return 0;
    }
};
} // namespace zr::adaptive
