// Match at the midpoint of a trajectory. A displaced corner sits between
// the centers of four regular tiles and must keep both real footprints
// inside the original frame, even at its right and bottom edges.
#pragma once
#include "consensus.h"
#include "fixed.h"
#include "view.h"

namespace zr::adaptive {
inline bool staggered(int mode){return (mode>=33 && mode<=35) || retained_mode(mode);}
inline bool recenter(int mode){return mode>=35;}

// Offsets are relative to the resident job, including a rebased window.
// Clamp the pair as one footprint to keep the displacement intact.
struct Footprint {int left,right;};
inline Footprint middle_origin(const Job& j,int x,int y,Move v){
    int ax=bound(x-rnd(v.x,2),W-32),ay=bound(y-rnd(v.y,2),H-32);
    int bx=bound(ax+v.x,W-32),by=bound(ay+v.y,H-32);
    ax=bx-v.x;ay=by-v.y;
    return {(ay-j.first_row+4)*pitch+4*ax,(by-j.first_row+4)*pitch+4*bx};
}

#ifdef __hexagon__
template<bool Masked>
inline V middle_line(const Job& j,Footprint f,int row){
    int a=f.left+row*pitch,b=f.right+row*pitch;
    V u=load(j.a+a),v=load(j.b+b);
    V d=sad(u,v);
    if constexpr(Masked){
        // A candidate touches a stationary object at either endpoint.
        // Bound the contribution from that pixel to one match row.
        auto stillA=Q6_Q_vcmp_eq_VwVw(u,load(j.b+a));
        auto stillB=Q6_Q_vcmp_eq_VwVw(v,load(j.a+b));
        V limited=Q6_Vw_vmin_VwVw(d,Q6_V_vsplat_R(12));
        d=Q6_V_vmux_QVV(Q6_Q_or_QQ(stillA,stillB),limited,d);
    }
    return d;
}
#endif

template<bool Masked=false>
inline Partial middle_taps(const Job& j,int x,int y,Move v){
    auto f=middle_origin(j,x,y,v);
#ifdef __hexagon__
    auto line=[&](int row){return middle_line<Masked>(j,f,row);};
    return add(add(line(0),line(8)),add(line(16),line(24)));
#else
    auto l=j.a+f.left;
    auto r=j.b+f.right;
    int score=0;
    for(int k=0;k<4;k++)for(int i=0;i<128;i+=4){
        int at=k*8*pitch+i,cost=0;
        for(int c=0;c<4;c++)cost+=diff(l[at+c],r[at+c]);
        if constexpr(Masked){
            if(!memcmp(l+at,j.b+(l-j.a)+at,4) || !memcmp(r+at,j.a+(r-j.b)+at,4))
                cost=low(cost,12);
        }
        score+=cost;
    }
    return score;
#endif
}

template<int N,bool Bias,bool Masked=false>
inline Move middle_best(const Job& j,int x,int y,const Move* moves,Move best,Move origin={}){
    static_assert(N==5 || N==7 || N==6 || N==8);
    alignas(128) int scores[32];
#ifdef __hexagon__
    // Keep all candidates at the same row of their footprints.
    // This bounds the live vectors to one sum and the current taps
    // per candidate. Reusing each origin four times also avoids
    // repeating clamp work at the picture edges.
    Footprint windows[N];
    V score[8]{};
#pragma clang loop unroll(disable)
    for(int i=0;i<N;i++)windows[i]=middle_origin(j,x,y,moves[i]);
#pragma clang loop unroll(disable)
    for(int r=0;r<32;r+=8){
#pragma clang loop unroll(full)
        for(int i=0;i<N;i++)score[i]=add(score[i],middle_line<Masked>(j,windows[i],r));
    }
    reduce(score[0],score[1],score[2],score[3],score[4],score[5],score[6],score[7],scores);
#else
    for(int i=0;i<N;i++)scores[i*4]=middle_taps<Masked>(j,x,y,moves[i]);
#endif
    for(int k=0;k<N;k++){
        Move c=moves[k];
        c.cost=scores[k*4]+regularizer(c.x,c.y);
        if constexpr(Bias)c.cost+=4*low(32,distance(c,origin));
        if(c.cost<best.cost)best=c;
    }
    return best;
}
// Adjacent tiles often offer the same motion. The first occurrence
// wins every tie. Drop later copies before touching either full-size
// source and preserve the order of all distinct candidates.
template<int N,bool Masked,int Size>
inline Move distinct_choice(const Job& j,int x,int y,const Move (&moves)[Size]){
    static_assert(N<=Size && (N==5 || N==6 || N==8));
    Move best{0,0,0x7fffffff};
#ifdef __hexagon__
    alignas(128) int scores[32];
    Move pick[8];
    int n=0;
    for(int i=0;i<N;i++){
        Move v=moves[i];
        bool seen=false;
        for(int k=0;k<i;k++)seen|=v.x==moves[k].x && v.y==moves[k].y;
        if(!seen)pick[n++]=v;
    }
    auto tap=[&](int k)->V{
        if(k>=n)return Q6_V_vzero();
        const auto v=pick[k];
        // At zero motion the stationary test can only cap a cost of
        // zero, so skip the two extra loads on that path.
        if(!Masked || (!v.x && !v.y))return middle_taps<false>(j,x,y,v);
        return middle_taps<true>(j,x,y,v);
    };
    // One fold per level leaves either four or eight words per
    // displacement. Reduce each remaining group to its first lane.
    V left=fold(fold(tap(0),tap(1)),fold(tap(2),tap(3)));
    int step=8;
    if(n>4){
        V right=fold(fold(tap(4),tap(5)),fold(tap(6),tap(7)));
        left=fold(left,right);
        step=4;
    }else left=add(left,Q6_V_vror_VR(left,16));
    left=add(left,Q6_V_vror_VR(left,8));
    left=add(left,Q6_V_vror_VR(left,4));
    *reinterpret_cast<V*>(scores)=left;
    for(int k=0;k<n;k++){
        Move c=pick[k];
        c.cost=scores[k*step]+regularizer(c.x,c.y);
        if(c.cost<best.cost)best=c;
    }
    return best;
#else
    return middle_best<N,false,Masked>(j,x,y,moves,best);
#endif
}

// The eight adjacent displacements share their middle footprints.
// A unit change at nonzero displacement moves just one endpoint.
// Select the matching side separately for each axis. At zero, the
// round-away tie rule moves A for both neighbors and leaves B fixed.
struct Adjacent {
    int sx,sy;
    Footprint origin;

    static int toward(int v){
        return (v<0)==((v&1)!=0) ? 1 : -1;
    }
    bool prepare(const Job& j,int x,int y,Move v){
        if(!v.x && !v.y)return false;
        if(diff(v.x,0)>=199 || diff(v.y,0)>=71)return false;
        int ax=x-rnd(v.x,2),ay=y-rnd(v.y,2);
        int bx=ax+v.x,by=ay+v.y;
        if(low(ax,bx)<=0 || high(ax,bx)>=W-32 ||
           low(ay,by)<=0 || high(ay,by)>=H-32)return false;
        sx=toward(v.x);
        sy=toward(v.y);
        origin={(ay-j.first_row+4)*pitch+4*ax,(by-j.first_row+4)*pitch+4*bx};
        return true;
    }
    template<bool zero_x,bool zero_y>
    void scores(const Job& j,int* dst)const{
        const int dx=-sx*4,dy=-sy*pitch;
        Partial parts[8]{};
#ifdef __hexagon__
#pragma clang loop unroll(disable)
#endif
        for(int y=0;y<32;y+=8){
            const auto* a=j.a+origin.left+y*pitch;
            const auto* b=j.b+origin.right+y*pitch;
#ifdef __hexagon__
#pragma clang loop unroll(full)
#endif
            for(int i=0;i<8;i++){
                int n=i+(i>=4),u=n%3-1,v=n/3-1;
                int f=(zero_x?u:u>0)*dx+(zero_y?v:v>0)*dy;
                int g=(!zero_x && u<0)*dx+(!zero_y && v<0)*dy;
#ifdef __hexagon__
                parts[i]=add(parts[i],sad(load(a+f),load(b+g)));
#else
                for(int k=0;k<128;k++)parts[i]+=diff(a[f+k],b[g+k]);
#endif
            }
        }
#ifdef __hexagon__
        reduce(parts[0],parts[1],parts[2],parts[3],parts[4],parts[5],parts[6],parts[7],dst);
#else
        for(int i=0;i<8;i++)dst[4*i]=parts[i];
#endif
    }
    Move choose(const Job& j,Move best,Move prior)const{
        alignas(128) int cost[32];
        if(!best.x)scores<true,false>(j,cost);
        else if(!best.y)scores<false,true>(j,cost);
        else scores<false,false>(j,cost);
        // Map the scores back to the original row-major order. Retain
        // both the center's tie advantage and all later tie breaks.
        int x=best.x,y=best.y;
        for(int v=-1;v<=1;v++)for(int u=-1;u<=1;u++){
            if(!u&&!v)continue;
            int n=4+u*sx+3*v*sy;
            Move q{x+u,y+v,cost[4*(n-(n>4))]};
            q.cost+=regularizer(q.x,q.y)+4*low(32,distance(q,prior));
            if(q.cost<best.cost)best=q;
        }
        return best;
    }
};

inline Move local_correction(const Job& j,int x,int y,Move best,Move origin){
    Adjacent local{};
    if(j.mode>=70 && local.prepare(j,x,y,best))
        return local.choose(j,best,origin);
    // Clamp the added search to the existing vote-key and band limits.
    // Duplicates cannot beat an equal earlier candidate.
    int l=high(-199,best.x-1),r=low(199,best.x+1);
    int t=high(-71,best.y-1),u=low(71,best.y+1);
    Move trial[8]={{l,t,0},{best.x,t,0},{r,t,0},{l,best.y,0},{r,best.y,0},
                   {l,u,0},{best.x,u,0},{r,u,0}};
    return middle_best<8,true>(j,x,y,trial,best,origin);
}
// A three-by-three support fits the same one-row halo used by the
// ordinary midpoint search. Trust a very good unmasked match anywhere
// in this support. Require repeated evidence before revisiting a tile.
inline bool obstructed(const Job& j,int x,int y){
    int votes=0,lowest=0x7fffffff;
    for(int v=high(0,y-1);v<=low(ny-1,y+1);v++)
        for(int u=high(0,x-1);u<=low(nx-1,x+1);u++){
            votes+=j.s->stroke[v][u];
            lowest=low(lowest,j.s->fine[v][u].cost);
        }
    return votes>=5 && lowest>640;
}

#ifdef __hexagon__
// The mask only caps a row's contribution. All four rows and the motion
// penalty stay nonnegative. An incumbent wins ties, so two rows suffice to
// discard an entire candidate when their partial sum already meets its cost.
inline Move screen_step(const Job& j,int x,int y,const Move (&trial)[8],Move best){
    Footprint f[8];
    int cost[8];
    alignas(128) int partial[32],rest[32];
    for(int k=0;k<8;k++){
        f[k]=middle_origin(j,x,y,trial[k]);
        cost[k]=regularizer(trial[k].x,trial[k].y);
    }
    auto half=[&](int i,int r){
        return add(middle_line<true>(j,f[i],r),middle_line<true>(j,f[i],r+16));
    };
    auto probe=[&](int k){return half(k,0);};
    reduce(probe(0),probe(1),probe(2),probe(3),probe(4),probe(5),probe(6),probe(7),partial);
    int mask=0;
    for(int k=0;k<8;k++){
        cost[k]+=partial[k*4];
        mask|=(cost[k]<best.cost)<<k;
    }
    if(!mask)return best;
    auto finish=[&](int k){return (mask&(1<<k))?half(k,8):Q6_V_vzero();};
    reduce(finish(0),finish(1),finish(2),finish(3),finish(4),finish(5),finish(6),finish(7),rest);
    // A rejected candidate gets zero for its remaining rows. Its lower
    // bound still cannot beat the incoming best or any later improvement.
    for(int k=0;k<8;k++){
        int sum=cost[k]+rest[k*4];
        if(sum<best.cost)best={trial[k].x,trial[k].y,sum};
    }
    return best;
}
#endif

inline Move screen_match(const Job& j,int x,int y,Move adjusted){
    const auto& f=j.s->fine;
    Move initial[8]={f[y][x],adjusted,{},f[y][high(0,x-1)],f[y][low(nx-1,x+1)],
                     f[high(0,y-1)][x],f[low(ny-1,y+1)][x],j.s->coarse[y][x]};
    Move best=distinct_choice<8,true>(j,x*32,y*32,initial);
    // Try the immediate coarse neighborhood independent of its winner.
    // The original luma search can have followed the stationary stroke.
    for(int step=8;step;step/=2){
        Move m=step==8?Move{}:best;
        int l=high(-199,m.x-step),r=low(199,m.x+step);
        int t=high(-71,m.y-step),b=low(71,m.y+step);
        Move trial[8]={{l,t,0},{m.x,t,0},{r,t,0},{l,m.y,0},{r,m.y,0},
                       {l,b,0},{m.x,b,0},{r,b,0}};
#ifdef __hexagon__
        best=screen_step(j,x*32,y*32,trial,best);
#else
        best=middle_best<8,false,true>(j,x*32,y*32,trial,best);
#endif
    }
    return best;
}
constexpr int split=4;
static_assert(nx%split==0);
struct Midpoints {
    static constexpr int width=nx/split;
    fixed::Map<width> panels[ny][split];
    Field adjusted;
    Move corner[ny+1][nx+1];
    bool screened[ny][nx];
    // Keep the original field intact. Scene classification always sees
    // the original costs and can veto a partially rendered image.
    void polish(const Job& j,int task,const View& camera={},const Move* centers=nullptr){
        const auto& f=j.s->fine;
        int y=task/split,i0=(task%split)*(nx/split);
        if(j.mode>=46)panels[y][task%split].make(*j.s,i0,y);
        for(int x=i0;x<i0+nx/split;x++){
            Move m=f[y][x];
            if(m.cost>=1600){
                Move trial[8]={m,f[y][high(0,x-1)],f[y][low(nx-1,x+1)],
                               f[high(0,y-1)][x],f[low(ny-1,y+1)][x],{}};
                Move best{0,0,0x7fffffff};
                if(camera.valid){
                    trial[6]=centers?View::bounded(centers[x]):camera.motion(32*x+16,32*y+16);
                    best=middle_best<7,true>(j,32*x,32*y,trial,best,m);
                }else best=middle_best<6,true>(j,32*x,32*y,trial,best,m);
                best=local_correction(j,32*x,32*y,best,m);
                if(distance(m,best))m=best;
            }
            if(j.mode>=40){
                screened[y][x]=obstructed(j,x,y);
                if(screened[y][x])m=screen_match(j,x,y,m);
            }
            adjusted[y][x]=m;
        }
    }
    const Field& motion(const Job& j) const {return recenter(j.mode)?adjusted:j.s->fine;}
    void connect(const Job& j,int task,const View& camera={}){
        const auto& f=motion(j);
        const int y=task/split,i0=(task%split)*(nx/split);
        const int end=i0+nx/split+(task%split==split-1);
        const View::Rays rays(camera.model);
        int a=high(y-1,0),b=low(y,ny-1);
        for(int x=i0;x<end;x++){
            int l=high(0,x-1),r=low(x,nx-1);
            Move trial[6]={f[a][l],f[a][r],f[b][l],f[b][r],{}};
            bool occluded=(j.mode>=40 || camera.valid) &&
                (screened[a][l] || screened[a][r] || screened[b][l] || screened[b][r]);
            int u=x*32-16,v=y*32-16;
            if(camera.valid){
                trial[5]=View::bounded(camera.rounded(rays,x*32,y*32));
                corner[y][x]=occluded?distinct_choice<6,true>(j,u,v,trial):
                                      distinct_choice<6,false>(j,u,v,trial);
            }else{
                corner[y][x]=occluded?distinct_choice<5,true>(j,u,v,trial):
                                      distinct_choice<5,false>(j,u,v,trial);
            }
        }
    }
};
} // namespace zr::adaptive
