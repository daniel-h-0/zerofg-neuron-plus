// A fast diagonal turn can move even the center off the ordinary motion
// search grid. Match a single patch over a larger square. Estimate roll
// and perspective from a sparse ring, then check against the original
// quarter resolution data before offering this model to the renderer.
#pragma once
#include "view.h"

namespace zr::adaptive {
struct Turn : View {
    const Eighth& a;
    const Eighth& b;
    Turn(const Eighth* levels,int parity):a(levels[parity]),b(levels[1-parity]){}

    static constexpr int radius=H==720?20:26;
    static constexpr int half=6;
    static_assert(radius%2==0 && radius<64 && half+radius/2<eh/2);
    static_assert(half*half*4*32<32768);
    // The same two horizontal vectors can cover a wider scan. Extend
    // the vertical limits only when a normal camera fit has failed.
    static constexpr int extra=H==720?34:46;
    static_assert(extra%2==0 && extra<64 && half+extra/2<eh/2);
    bool beyond=false;
    Move row[2*extra+1]{};
    Move local[jobs]{};
    int still=0,extended=0;

    // In every row, lane l compares the first source at x-l to
    // the second at x+l (even displacement) and x+l+1 (odd).
    // The eightfold reduction already pads each side by >=128 bytes.
    template<int First,int Last,class Sink>
    void scan(int v,int y0,Sink report)const{
        static_assert(!(First&1) && Last-First<128);
        int x0=ew/2-half;
#ifdef __hexagon__
        V even{},odd{};
        V reverse=Q6_V_vsplat_R(0x7f7f7f7f),cap=Q6_V_vsplat_R(0x20202020);
        auto add_abs=[&](V cost,V p,V q){
            V d=Q6_Vub_vmin_VubVub(Q6_Vub_vabsdiff_VubVub(p,q),cap);
            return Q6_Vh_vadd_VhVh(cost,Q6_V_lo_W(Q6_Wuh_vunpack_Vub(d)));
        };
        for(int y=y0;y<y0+2*half;y++){
            auto p=a.row(y)+(x0-First/2-127);
            auto q=b.row(y+v)+(x0+First/2);
#pragma clang loop unroll_count(4)
            for(int i=0;i<2*half;i++){
                V l=Q6_V_vdelta_VV(load(p+i),reverse);
                even=add_abs(even,l,load(q+i));
                odd=add_abs(odd,l,load(q+i+1));
            }
        }
        alignas(128) short e[64],o[64];
        *reinterpret_cast<V*>(e)=even;
        *reinterpret_cast<V*>(o)=odd;
#endif
        for(int x=First;x<=Last;x++){
#ifdef __hexagon__
            int sum=(x&1?o:e)[(x-First)/2];
#else
            int sum=0,left=x0-(x>>1);
            for(int y=y0;y<y0+2*half;y++){
                auto p=a.row(y)+left,q=b.row(y+v)+left+x;
                for(int i=0;i<2*half;i++)sum+=low(32,diff(p[i],q[i]));
            }
#endif
            report(x,sum);
        }
    }
    void center(int v,Move& near){
        Move best{0,v,1<<28};
        auto consider=[&](int x,int sum){
            if(sum<best.cost)best={x,v,sum};
            if(!x && !v)still=sum;
            if(beyond && sum<near.cost && diff(x,0)<=radius && diff(v,0)<=radius)
                near={x,v,sum};
        };
        if(beyond)scan<-60,60>(v,eh/2-half-(v>>1),consider);
        else scan<-radius,radius>(v,eh/2-half-(v>>1),consider);
        row[extra+v]=best;
    }
    static void match(void* ptr,int slot,int){
        auto& t=*static_cast<Turn*>(ptr);
        int n=t.beyond?extra:radius;
        Move best{0,0,1<<28};
        for(int y=slot-n;y<=n;y+=jobs)t.center(y,best);
        t.local[slot]=best;
    }
    bool seed(){
        Move best{0,0,still};
        int n=beyond?extra:radius;
        for(int i=extra-n;i<=extra+n;i++)if(row[i].cost<best.cost)best=row[i];
        return valid_seed(best);
    }
    bool valid_seed(Move best){
        if(still<400 || best.cost*10>=still*8 || diff(best.x,0)+diff(best.y,0)<6)return false;
        model.p[0]=8*best.x;model.p[1]=8*best.y;
        return true;
    }

    struct Pick { float r=0,t=0; int cost=1<<28; };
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
    static void test(void* ptr,int k,int){
        auto& turn=*static_cast<Turn*>(ptr);
        auto& best=turn.options[k];
        float r=(k-5)*(W/80.f);
        for(float t=0;t<=5.f;t+=.5f){
            int cost=turn.grade(r,t);
            if(cost<best.cost)best={r,t,cost};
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
    static bool needed(const Job& j,const View& target){
        if(target.valid && target.ratio<(j.mode>=60?.24f:.32f))return false;
        int moving=0,large=0;
        constexpr int n=(nx/2)*((ny+1)/2);
        for(int y=0;y<ny;y+=2)for(int x=y/2%2;x<nx;x+=2){
            auto v=j.s->coarse[y][x];
            moving+=v.x||v.y;
            large+=diff(v.x,0)+diff(v.y,0)>=32;
        }
        return 3*moving>2*n && 2*large>=n;
    }
    template<class Run>
    int find(const Job& j,View& target,Run run){
        beyond=j.mode>=60 && !target.valid;
        int rc=run(match,this,jobs);
        if(!rc && j.mode>=58 && !target.valid){
            bool solved=false;
            rc=longer(j,target,run,solved);
            if(rc || solved)return rc;
        }
        if(rc)return rc;
        bool ready=seed();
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
        if((rc=run(test,this,11)))return rc;
        curvature();
        // The perpendicular correction assumes the camera turns
        // about a fixed direction. Keep the general fit for large roll.
        model.oblique=beyond && absf(model.p[3])<.02f*W;
        Batch b{j,model};
        for(int k=0;k<18;k++){
            b.k=k<5?1:k<9?2:k;
            if((rc=run(Batch::adjust,&b,jobs)))return rc;
            Model d;
            if(!b.sum().solve(d,1.f))return 0;
            float max=0;
            for(float c:d.p)if(absf(c)>max)max=absf(c);
            float cap=k>5?10.f:25.f;
            float gain=max>cap?cap/max:1;
            for(int i=0;i<8;i++)model.p[i]+=gain*d.p[i]*(k>8?.80f:1.f);
            if(model.variation()>540 || absf(model.p[0])>(beyond?520:260) || absf(model.p[1])>(beyond?400:210))return 0;
            if(k>=10 && max<.16f)break;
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
